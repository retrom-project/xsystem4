/* Copyright (C) 2021 kichikuou <KichikuouChrome@gmail.com>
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

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/alk.h"
#include "system4/archive.h"
#include "system4/cg.h"
#include "system4/string.h"

#include "audio.h"
#include "gfx/gfx.h"
#include "hll.h"
#include "input.h"
#include "vm.h"
#include "xsystem4.h"

#define PLAYDEMO_FPS 30
#define PLAYDEMO_SKIP_GUARD_MS 1000

static struct alk_archive *demo_alk = NULL;
static int demo_bgm_ch = -1;
static bool demo_has_bgm = false;
static bool demo_check_click = true;

static void playdemo_cleanup(void)
{
	if (demo_alk) {
		archive_free(&demo_alk->ar);
		demo_alk = NULL;
	}
	if (demo_has_bgm && demo_bgm_ch >= 0) {
		bgm_stop(demo_bgm_ch);
		bgm_unprepare(demo_bgm_ch);
	}
	demo_bgm_ch = -1;
	demo_has_bgm = false;
}

static bool playdemo_draw_frame(int frame_idx, Texture *frame_tex)
{
	if (!demo_alk || frame_idx < 0 || frame_idx >= demo_alk->nr_files)
		return false;

	struct archive_data *dfile = archive_get(&demo_alk->ar, frame_idx);
	if (!dfile) {
		WARNING("PlayDemo: failed to read frame %d", frame_idx);
		return false;
	}
	struct cg *cg = cg_load_data(dfile);
	archive_free_data(dfile);
	if (!cg) {
		WARNING("PlayDemo: failed to decode frame %d", frame_idx);
		return false;
	}

	if (frame_tex->handle && frame_tex->w == (int)cg->metrics.w && frame_tex->h == (int)cg->metrics.h) {
		gfx_update_texture_with_pixels(frame_tex, cg->pixels);
	} else {
		gfx_delete_texture(frame_tex);
		gfx_init_texture_with_cg(frame_tex, cg);
	}
	cg_free(cg);

	gfx_clear();
	Rectangle r = RECT(0, 0, frame_tex->w, frame_tex->h);
	gfx_render_texture(frame_tex, &r);
	gfx_swap();
	return true;
}

static int PlayDemo_Init(possibly_unused void *imainsystem)
{
	gfx_init();
	audio_init();
	return 1;
}

static int PlayDemo_Load(struct string *filename, int ch, int bgm)
{
	playdemo_cleanup();
	if (!filename || !filename->size)
		return 0;

	char *path = gamedir_path_icase(filename->text);
	if (!path) {
		WARNING("PlayDemo.Load: file not found: %s", display_sjis0(filename->text));
		return 0;
	}

	int error = ARCHIVE_SUCCESS;
	// Use flags=0 so large ALK demo archives stream via stdio instead of mmap.
	demo_alk = alk_open(path, 0, &error);
	if (!demo_alk) {
		if (error == ARCHIVE_FILE_ERROR)
			WARNING("PlayDemo.Load: %s: %s", display_utf0(path), strerror(errno));
		else
			WARNING("PlayDemo.Load: %s: invalid .alk archive", display_utf0(path));
		free(path);
		return 0;
	}
	free(path);

	if (demo_alk->nr_files <= 0) {
		playdemo_cleanup();
		return 0;
	}

	if (!bgm_prepare(ch, bgm)) {
		WARNING("PlayDemo.Load: failed to prepare BGM %d on channel %d", bgm, ch);
		playdemo_cleanup();
		return 0;
	}
	bgm_set_loop_count(ch, 1);
	demo_bgm_ch = ch;
	demo_has_bgm = true;
	return 1;
}

static void PlayDemo_SetCheckClick(int flag)
{
	demo_check_click = (flag != 0);
}

static int PlayDemo_Play(void)
{
	if (!demo_alk || demo_alk->nr_files <= 0)
		return 0;

	if (demo_has_bgm && demo_bgm_ch >= 0) {
		if (!bgm_play(demo_bgm_ch)) {
			playdemo_cleanup();
			return 0;
		}
	}

	static const enum sact_keycode skip_keys[4] = {
		VK_LBUTTON, VK_RBUTTON, VK_RETURN, VK_SPACE
	};
	bool was_down[4] = { false, false, false, false };
	key_clear_flag(false);

	Texture frame_tex = {0};
	int nr_frames = demo_alk->nr_files;
	int last_frame = -1;
	uint32_t start_ms = (uint32_t)vm_time();
	bool ok = true;

	for (;;) {
		uint32_t elapsed = (uint32_t)vm_time() - start_ms;
		int frame_idx = (int)(((uint64_t)elapsed * PLAYDEMO_FPS) / 1000);
		if (frame_idx >= nr_frames)
			break;

		if (frame_idx != last_frame) {
			if (!playdemo_draw_frame(frame_idx, &frame_tex)) {
				ok = false;
				break;
			}
			last_frame = frame_idx;
		}

		handle_events();
		if (demo_check_click && elapsed >= PLAYDEMO_SKIP_GUARD_MS) {
			bool skipped = false;
			for (int i = 0; i < 4; i++) {
				if (key_is_down(skip_keys[i])) {
					was_down[i] = true;
				} else if (was_down[i]) {
					skipped = true;
					break;
				}
			}
			if (skipped)
				break;
		}

		vm_sleep(8);
	}

	if (ok && last_frame != nr_frames - 1) {
		if (!playdemo_draw_frame(nr_frames - 1, &frame_tex))
			ok = false;
	}

	gfx_delete_texture(&frame_tex);
	playdemo_cleanup();
	return ok ? 1 : 0;
}

static void PlayDemo_ModuleFini(void)
{
	playdemo_cleanup();
	demo_check_click = true;
}

HLL_LIBRARY(PlayDemo,
	    HLL_EXPORT(_ModuleFini, PlayDemo_ModuleFini),
	    HLL_EXPORT(Init, PlayDemo_Init),
	    HLL_EXPORT(Load, PlayDemo_Load),
	    HLL_EXPORT(Play, PlayDemo_Play),
	    HLL_EXPORT(SetCheckClick, PlayDemo_SetCheckClick)
	    );
