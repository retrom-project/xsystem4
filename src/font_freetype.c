/* Copyright (C) 2019 Nunuhara Cabbage <nunuhara@haniwa.technology>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <http://gnu.org/licenses/>.
 */

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_BITMAP_H
#include FT_ADVANCES_H
#include FT_MULTIPLE_MASTERS_H
#include <SDL.h>

#include "system4.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"

#include "gfx/gfx.h"
#include "gfx/font.h"
#include "retrom_text_hook.h"
#include "xsystem4.h"

#define MAX_FONT_SIZES 64

struct font_ft {
	struct font super;
	FT_Face font;
	FT_Face fallback;
	unsigned current_size;
	unsigned fallback_current_size;
	bool using_fallback_as_primary;
	unsigned nr_sizes;
	struct font_size sizes[MAX_FONT_SIZES];
};

static FT_Library ft_lib;

static bool is_half_width(uint32_t code)
{
	return retrom_codepoint_is_half_width(code);
}

static bool ft_pin_variable_font_weight(FT_Face face, double target_wght)
{
	if (!face || !FT_HAS_MULTIPLE_MASTERS(face))
		return false;
	FT_MM_Var *mm = NULL;
	if (FT_Get_MM_Var(face, &mm) != 0 || !mm || mm->num_axis == 0)
		return false;

	FT_Fixed *coords = xcalloc(mm->num_axis, sizeof(FT_Fixed));
	bool has_wght = false;
	const FT_Tag wght_tag = FT_MAKE_TAG('w', 'g', 'h', 't');
	for (FT_UInt i = 0; i < mm->num_axis; i++) {
		coords[i] = mm->axis[i].def;
		if (mm->axis[i].tag == wght_tag) {
			FT_Fixed desired = (FT_Fixed)llround(target_wght * 65536.0);
			if (desired < mm->axis[i].minimum)
				desired = mm->axis[i].minimum;
			if (desired > mm->axis[i].maximum)
				desired = mm->axis[i].maximum;
			coords[i] = desired;
			has_wght = true;
		}
	}
	if (has_wght) {
		if (FT_Set_Var_Design_Coordinates(face, mm->num_axis, coords) != 0)
			has_wght = false;
	}
	free(coords);
	FT_Done_MM_Var(ft_lib, mm);
	return has_wght;
}

static bool ft_face_has_glyph_cb(void *ctx, uint32_t codepoint)
{
	FT_Face face = (FT_Face)ctx;
	return face && FT_Get_Char_Index(face, codepoint) != 0;
}

static bool ft_face_covers_simplified_chinese(FT_Face face)
{
	if (!face)
		return false;
	return retrom_sc_coverage_probe_check(ft_face_has_glyph_cb, face);
}

void ft_font_init(void)
{
	if (ft_lib)
		return;
	if (FT_Init_FreeType(&ft_lib)) {
		ERROR("Failed to initialize FreeType");
	}
}

static struct font_size *ft_font_get_size(struct font *_font, float size)
{
	struct font_ft *font = (struct font_ft*)_font;
	size = roundf(size);
	for (int i = 0; i < font->nr_sizes; i++) {
		if (fabsf(font->sizes[i].size - size) < 0.01) {
			return &font->sizes[i];
		}
	}

	if (font->nr_sizes + 1 >= MAX_FONT_SIZES)
		ERROR("Exceeded maximum number of font sizes");
	struct font_size *fs = &font->sizes[font->nr_sizes++];
	fs->size = size;
	fs->y_offset = -roundf(size * 0.15f);
	fs->font = _font;
	fs->glyph_table = ht_create(4096);
	return fs;
}

static float ft_font_get_actual_size(struct font *_, float size)
{
	return roundf(size);
}

// NOTE: we create glyph textures slightly larger than necessary so that outlines
//       aren't cut off at the texture boundary.
// FIXME: the outline rendering code should be fixed so this isn't necessary.
#define GLYPH_BORDER_SIZE 4

static int ft_bold_embolden_strength(enum font_weight weight)
{
	if (weight == FONT_WEIGHT_HEAVY)
		return 128;
	if (weight == FONT_WEIGHT_BOLD)
		return 64;
	return 0;
}

static double ft_target_variable_weight(enum font_weight weight)
{
	if (weight == FONT_WEIGHT_HEAVY)
		return 800.0;
	if (weight == FONT_WEIGHT_BOLD)
		return 700.0;
	return 400.0;
}

static int ft_half_width_max_ink_width(int cell_w)
{
	/* Leave at least 1px breathing room inside fixed half-width cells for
	 * standard sizes so adjacent glyphs and 1px outlines do not collide. */
	return cell_w >= 8 ? (cell_w - 1) : cell_w;
}

static int ft_compute_glyph_off_x(int bitmap_left, int bitmap_width, int size, bool half_width)
{
	if (config.proportional_text)
		return max(0, bitmap_left);

	int cell_w = max(1, half_width ? (size / 2) : size);
	if (half_width) {
		if (bitmap_width <= 0)
			return 0;
		return cell_w > bitmap_width ? (cell_w - bitmap_width) / 2 : 0;
	}

	int off_x = max(0, bitmap_left);
	if (off_x + bitmap_width > cell_w)
		off_x = max(0, cell_w - bitmap_width);
	return off_x;
}

static bool ft_load_and_embolden_glyph(FT_Face face, uint32_t code, enum font_weight weight,
		float scale_x, int *out_emb_px)
{
	bool used_var_wght = false;
	if (weight != FONT_WEIGHT_NORMAL) {
		/* Prefer native OpenType variable wght outlines over raster smearing
		 * so bold/heavy glyphs stay crisp and remain within their em cell. */
		used_var_wght = ft_pin_variable_font_weight(face, ft_target_variable_weight(weight));
	}

	FT_Int32 load_flags = FT_LOAD_RENDER;
	if (scale_x < 0.999f) {
		FT_Matrix matrix = {
			.xx = (FT_Fixed)llround((double)scale_x * 65536.0),
			.xy = 0,
			.yx = 0,
			.yy = 65536,
		};
		FT_Set_Transform(face, &matrix, NULL);
		load_flags |= FT_LOAD_NO_BITMAP;
	} else {
		FT_Set_Transform(face, NULL, NULL);
	}

	FT_Error err = FT_Load_Char(face, code, load_flags);
	FT_Set_Transform(face, NULL, NULL);
	if (err && (load_flags & FT_LOAD_NO_BITMAP))
		err = FT_Load_Char(face, code, FT_LOAD_RENDER);
	if (used_var_wght)
		ft_pin_variable_font_weight(face, 400.0);
	if (err) {
		WARNING("Failed to load glyph for codepoint 0x%x", code);
		return false;
	}

	int bold_weight = used_var_wght ? 0 : ft_bold_embolden_strength(weight);
	if (bold_weight > 0) {
		FT_GlyphSlot_Own_Bitmap(face->glyph);
		FT_Bitmap_Embolden(ft_lib, &face->glyph->bitmap, bold_weight, 0);
	}
	if (out_emb_px)
		*out_emb_px = bold_weight / 64;
	return true;
}

static void ft_fit_half_width_glyph(FT_Face face, uint32_t code, enum font_weight weight,
		int cell_w, int emb_px)
{
	int max_ink_w = ft_half_width_max_ink_width(cell_w);
	int bw = (int)face->glyph->bitmap.width;
	if (bw <= max_ink_w)
		return;

	/* On static fonts FT_Bitmap_Embolden widens the rasterized bitmap by a
	 * constant emb_px after scaling, so solve for the pre-embolden scale. */
	int target_pre = max(1, max_ink_w - emb_px);
	int pre_emb_w = bw - emb_px;
	float scale_x = pre_emb_w > 0
		? ((float)target_pre / (float)pre_emb_w)
		: ((float)max_ink_w / (float)bw);
	if (scale_x < 0.25f)
		scale_x = 0.25f;
	if (scale_x > 1.0f)
		scale_x = 1.0f;

	for (int iter = 0; iter < 3; iter++) {
		if (!ft_load_and_embolden_glyph(face, code, weight, scale_x, &emb_px))
			return;
		bw = (int)face->glyph->bitmap.width;
		if (bw <= max_ink_w || scale_x <= 0.25f)
			break;
		target_pre = max(1, max_ink_w - emb_px);
		int cur_pre = bw - emb_px;
		float ratio = (cur_pre > 0 && target_pre > 0)
			? ((float)target_pre / (float)cur_pre) * 0.95f
			: ((float)max_ink_w / (float)bw) * 0.95f;
		scale_x *= ratio;
		if (scale_x < 0.25f)
			scale_x = 0.25f;
	}
}

// Convert a glyph rendered by FreeType to a block-sized texture.
// Block size is size x 1.5*size (full-width) or size/2 x 1.5*size (half-width)
static Rectangle init_glyph_texture(Texture *dst, FT_Bitmap *glyph, int bitmap_left, int bitmap_top, int size, bool half_width)
{
	// calculate block size and offsets
	int cell_w = max(1, half_width ? size/2 : size);
	int glyph_off_x = ft_compute_glyph_off_x(bitmap_left, (int)glyph->width, size, half_width);
	int block_width = max(cell_w, glyph_off_x + (int)glyph->width);
	int block_height = size + size/2;
	int width = block_width + GLYPH_BORDER_SIZE*2;
	int height = block_height + GLYPH_BORDER_SIZE*2;
	int off_x = glyph_off_x + GLYPH_BORDER_SIZE;
	int off_y = max(0, size - bitmap_top) + GLYPH_BORDER_SIZE;
	uint8_t *bitmap = xcalloc(1, width * height);
	int src_pitch = glyph->pitch >= 0 ? glyph->pitch : -glyph->pitch;

	// Expand the glyph bitmap to block size
	for (int row = 0; row < (int)glyph->rows && row + off_y < height; row++) {
		const uint8_t *src_row = glyph->pitch >= 0
			? glyph->buffer + row * src_pitch
			: glyph->buffer + ((int)glyph->rows - 1 - row) * src_pitch;
		for (int col = 0; col < (int)glyph->width && col + off_x < width; col++) {
			bitmap[(row+off_y)*width + (col+off_x)] = src_row[col];
		}
	}

	// create texture from block-size bitmap
	gfx_init_texture_rmap(dst, width, height, bitmap);
	free(bitmap);

	return (Rectangle) {
		.x = GLYPH_BORDER_SIZE,
		.y = GLYPH_BORDER_SIZE,
		.w = block_width,
		.h = block_height
	};
}

static void ft_font_set_size(struct font_ft *font, unsigned size)
{
	if (font->current_size != size && FT_Set_Pixel_Sizes(font->font, 0, size)) {
		WARNING("Failed setting font size to %u", size);
	}
	font->current_size = size;
}

static void ft_font_set_fallback_size(struct font_ft *font, unsigned size)
{
	if (font->fallback && font->fallback_current_size != size &&
	    FT_Set_Pixel_Sizes(font->fallback, 0, size)) {
		WARNING("Failed setting fallback font size to %u", size);
	}
	font->fallback_current_size = size;
}

static FT_Face ft_select_face_for_codepoint(struct font_ft *font, unsigned size, uint32_t code)
{
	if (FT_Get_Char_Index(font->font, code) != 0 || !font->fallback) {
		ft_font_set_size(font, size);
		return font->font;
	}
	if (FT_Get_Char_Index(font->fallback, code) != 0) {
		ft_font_set_fallback_size(font, size);
		return font->fallback;
	}
	ft_font_set_size(font, size);
	return font->font;
}

static bool ft_font_get_glyph(struct font_size *size, struct glyph *glyph, uint32_t code, enum font_weight weight)
{
	Texture *t = &glyph->t[weight];

	// render bitmap
	bool half_width = is_half_width(code);
	struct font_ft *font = (struct font_ft*)size->font;
	int px_size = max(1, (int)size->size);
	FT_Face face = ft_select_face_for_codepoint(font, (unsigned)px_size, code);
	int emb_px = 0;
	if (!ft_load_and_embolden_glyph(face, code, weight, 1.0f, &emb_px))
		return false;

	// In default fixed-width mode, System 4 games assume half-width glyphs fit
	// inside size/2 cells (like MS Gothic). Condense oversized proportional
	// half-width glyphs horizontally so they never overlap adjacent characters.
	if (!config.proportional_text && half_width) {
		int cell_w = max(1, px_size / 2);
		ft_fit_half_width_glyph(face, code, weight, cell_w, emb_px);
	}

	// create texture from bitmap
	FT_Bitmap *bitmap = &face->glyph->bitmap;
	if (bitmap->pixel_mode == FT_PIXEL_MODE_GRAY) {
		glyph->rect = init_glyph_texture(t, bitmap, face->glyph->bitmap_left,
				face->glyph->bitmap_top, px_size, half_width);
	} else if (bitmap->pixel_mode == FT_PIXEL_MODE_MONO) {
		FT_Bitmap tmp;
		FT_Bitmap_New(&tmp);
		if (FT_Bitmap_Convert(ft_lib, &face->glyph->bitmap, &tmp, 1)) {
			WARNING("Failed to convert monochrome glyph to grayscale");
			FT_Bitmap_Done(ft_lib, &tmp);
			return false;
		}
		// round non-zero values up to 255 because FreeType doesn't
		for (int i = 0; i < (int)(tmp.rows * tmp.width); i++) {
			if (tmp.buffer[i])
				tmp.buffer[i] = 255;
		}
		glyph->rect = init_glyph_texture(t, &tmp, face->glyph->bitmap_left,
				face->glyph->bitmap_top, px_size, half_width);
		FT_Bitmap_Done(ft_lib, &tmp);
	} else {
		WARNING("Font returned glyph with unsupported pixel mode");
		return false;
	}

	// Text is fixed-width by default (see 6addc80). With font-proportional
	// enabled, use the font's own advance so proportional fonts don't overlap.
	if (config.proportional_text)
		glyph->advance = face->glyph->advance.x / 64.f;
	else
		glyph->advance = half_width ? size->size / 2 : size->size;
	return true;
}

static float ft_font_size_char(struct font_size *size, uint32_t code)
{
	return is_half_width(code) ? size->size / 2 : size->size;
}

static float ft_font_size_char_kerning(struct font_size *size, uint32_t code,
		uint32_t code_next)
{
	struct font_ft *font = (struct font_ft*)size->font;
	FT_Face face = ft_select_face_for_codepoint(font, size->size, code);

	FT_UInt index = FT_Get_Char_Index(face, code);
	FT_UInt next_index = FT_Get_Char_Index(face, code_next);

	FT_Fixed advance;
	FT_Get_Advance(face, index, FT_LOAD_DEFAULT, &advance);

	if (!FT_HAS_KERNING(face)) {
		return advance / 65536.f;
	}

	FT_Vector delta;
	FT_Get_Kerning(face, index, next_index, FT_KERNING_DEFAULT, &delta);

	return (advance / 65536.f) + (delta.x / 64.f);
}

static char *parse_font_spec(const char *spec, FT_Long *index)
{
	char *path = xstrdup(spec);
	*index = 0;

	char *colon = strrchr(path, ':');
	if (!colon || colon == path || !isdigit((unsigned char)colon[1]))
		return path;
	char *end;
	unsigned long n = strtoul(colon + 1, &end, 10);
	if (*end)
		return path;
	*index = (FT_Long)n;
	*colon = '\0';
	return path;
}

static FT_Face ft_open_face_from_spec(const char *spec)
{
	if (!spec || !*spec)
		return NULL;
	FT_Long index;
	char *path = parse_font_spec(spec, &index);
	FT_Face face = NULL;

#ifdef __ANDROID__
	size_t size;
	void *buf = SDL_LoadFile(path, &size);
	if (!buf) {
		free(path);
		return NULL;
	}
	if (FT_New_Memory_Face(ft_lib, buf, size, index, &face)) {
		free(buf);
		free(path);
		return NULL;
	}
#else
	if (FT_New_Face(ft_lib, path, index, &face)) {
		free(path);
		return NULL;
	}
#endif

	if (!face->charmap) {
		WARNING("Font '%s' doesn't contain unicode charmap", spec);
		FT_Done_Face(face);
#ifdef __ANDROID__
		free(buf);
#endif
		free(path);
		return NULL;
	}
	ft_pin_variable_font_weight(face, 400.0);
	free(path);
	return face;
}

bool ft_font_file_covers_simplified_chinese(const char *spec)
{
	if (!ft_lib)
		ft_font_init();
	FT_Face face = ft_open_face_from_spec(spec);
	if (!face)
		return false;
	bool covered = ft_face_covers_simplified_chinese(face);
	FT_Done_Face(face);
	return covered;
}

bool ft_font_get_weight_coord(struct font *_font, double *out_wght)
{
	if (!_font || !out_wght || _font->get_glyph != ft_font_get_glyph)
		return false;
	struct font_ft *font = (struct font_ft *)_font;
	if (!font->font || !FT_HAS_MULTIPLE_MASTERS(font->font))
		return false;
	FT_MM_Var *mm = NULL;
	if (FT_Get_MM_Var(font->font, &mm) != 0 || !mm || mm->num_axis == 0)
		return false;
	FT_Fixed *coords = xcalloc(mm->num_axis, sizeof(FT_Fixed));
	bool ok = false;
	if (FT_Get_Var_Design_Coordinates(font->font, mm->num_axis, coords) == 0) {
		const FT_Tag wght_tag = FT_MAKE_TAG('w', 'g', 'h', 't');
		for (FT_UInt i = 0; i < mm->num_axis; i++) {
			if (mm->axis[i].tag == wght_tag) {
				*out_wght = (double)coords[i] / 65536.0;
				ok = true;
				break;
			}
		}
	}
	free(coords);
	FT_Done_MM_Var(ft_lib, mm);
	return ok;
}

bool ft_font_is_using_fallback_as_primary(struct font *_font)
{
	if (!_font || _font->get_glyph != ft_font_get_glyph)
		return false;
	return ((struct font_ft *)_font)->using_fallback_as_primary;
}

bool ft_font_has_fallback(struct font *_font)
{
	if (!_font || _font->get_glyph != ft_font_get_glyph)
		return false;
	return ((struct font_ft *)_font)->fallback != NULL;
}

struct font *ft_font_load_with_fallback(const char *primary_spec, const char *fallback_spec, bool font_priority)
{
	if (!ft_lib)
		ft_font_init();

	bool same_spec = primary_spec && fallback_spec && strcmp(primary_spec, fallback_spec) == 0;
	FT_Face primary_face = ft_open_face_from_spec(primary_spec);
	FT_Face fallback_face = (!same_spec && fallback_spec) ? ft_open_face_from_spec(fallback_spec) : NULL;

	if (!primary_face && !fallback_face)
		return NULL;

	struct font_ft *font = xcalloc(1, sizeof(struct font_ft));
	if (!primary_face) {
		font->font = fallback_face;
		font->using_fallback_as_primary = true;
	} else if (font_priority && fallback_face) {
		if (ft_face_covers_simplified_chinese(primary_face)) {
			/* Game font covers all 24 SC probe characters: preserve it as primary
			 * and attach host CJK font as per-glyph fallback. */
			font->font = primary_face;
			font->fallback = fallback_face;
			font->using_fallback_as_primary = false;
		} else {
			/* Game font lacks Simplified Chinese coverage: promote host CJK fallback
			 * to primary and keep game font as secondary per-glyph fallback. */
			font->font = fallback_face;
			font->fallback = primary_face;
			font->using_fallback_as_primary = true;
		}
	} else {
		font->font = primary_face;
		font->fallback = fallback_face;
		font->using_fallback_as_primary = false;
	}

	font->super.charmap = CHARMAP_UNICODE;
	font->super.get_size = ft_font_get_size;
	font->super.get_actual_size = ft_font_get_actual_size;
	font->super.get_actual_size_round_down = ft_font_get_actual_size;
	font->super.get_glyph = ft_font_get_glyph;
	font->super.size_char = ft_font_size_char;
	font->super.size_char_kerning = ft_font_size_char_kerning;
	return &font->super;
}

struct font *ft_font_load(const char *spec)
{
	return ft_font_load_with_fallback(spec, NULL, false);
}
