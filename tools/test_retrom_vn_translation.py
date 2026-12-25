"""Unit tests for xsystem4 unified VN translation (RTXTTHK1, UTF-8 framing, SC font coverage probe, wght pinning)."""
from __future__ import annotations

import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

SC_COVERAGE_PROBE = [
    0x8FD9,  # 这
    0x4EEC,  # 们
    0x8BF4,  # 说
    0x6CA1,  # 没
    0x5BF9,  # 对
    0x8BA9,  # 让
    0x8FD8,  # 还
    0x8FDB,  # 进
    0x7ED9,  # 给
    0x8FC7,  # 过
    0x4F1A,  # 会
    0x6765,  # 来
    0x7740,  # 着
    0x91CC,  # 里
    0x4E48,  # 么
    0x4E3A,  # 为
    0x79CD,  # 种
    0x6837,  # 样
    0x70B9,  # 点
    0x5934,  # 头
    0x9CB7,  # 鲷
    0x908B,  # 邋
    0x9062,  # 遢
    0x9AA4,  # 骤
]

ANOMALY_TEXT = "【Retrom实测】鲷鱼烧·邋遢·骤"


def _sfnt_checksum(data: bytes) -> int:
    padded = data + b"\x00" * ((4 - (len(data) % 4)) % 4)
    total = 0
    for (word,) in struct.iter_unpack(">I", padded):
        total = (total + word) & 0xFFFFFFFF
    return total


def build_synthetic_ttf(codepoints: list[int], *, variable_wght: bool = False) -> bytes:
    """Build a minimal valid TrueType font readable by FreeType with exact cmap coverage and optional fvar wght axis."""
    cps = sorted(set(cp for cp in codepoints if 1 <= cp <= 0xFFFF))
    num_glyphs = 1 + len(cps)
    units_per_em = 1000

    # Simple square glyph outline (4 points, 1 contour) so FreeType renders non-empty bitmaps.
    # numberOfContours=1, xMin=100, yMin=0, xMax=800, yMax=700
    # endPtsOfContours=[3], instructionLength=0
    # flags=[0x01, 0x01, 0x01, 0x01] (on-curve, 16-bit deltas)
    # xDeltas=[100, 700, 0, -700], yDeltas=[0, 0, 700, 0]
    box_glyph = struct.pack(
        ">hhhhhHH4B4h4h",
        1, 100, 0, 800, 700,
        3, 0,
        1, 1, 1, 1,
        100, 700, 0, -700,
        0, 0, 700, 0,
    )
    if len(box_glyph) % 4:
        box_glyph += b"\x00" * (4 - (len(box_glyph) % 4))

    glyf = bytearray()
    loca_offsets: list[int] = []
    # Glyph 0 (.notdef) + all mapped glyphs share the same simple square outline
    for _ in range(num_glyphs):
        loca_offsets.append(len(glyf))
        glyf.extend(box_glyph)
    loca_offsets.append(len(glyf))
    loca = b"".join(struct.pack(">I", off) for off in loca_offsets)

    # cmap format 4 (platform 3, encoding 1 - Unicode BMP)
    segments: list[tuple[int, int, int]] = []  # (start, end, gid_start)
    gid = 1
    for cp in cps:
        if segments and segments[-1][1] + 1 == cp and (segments[-1][2] + (cp - segments[-1][0])) == gid:
            s, _, g0 = segments[-1]
            segments[-1] = (s, cp, g0)
        else:
            segments.append((cp, cp, gid))
        gid += 1
    segments.append((0xFFFF, 0xFFFF, 0))
    seg_count = len(segments)
    seg_count_x2 = seg_count * 2
    search_range = 2 * (1 << (seg_count.bit_length() - 1))
    entry_selector = seg_count.bit_length() - 1
    range_shift = seg_count_x2 - search_range

    end_codes = b"".join(struct.pack(">H", e) for _, e, _ in segments)
    start_codes = b"".join(struct.pack(">H", s) for s, _, _ in segments)
    id_deltas = b"".join(
        struct.pack(">H", ((g0 - s) & 0xFFFF) if s != 0xFFFF else 1)
        for s, _, g0 in segments
    )
    id_range_offsets = b"\x00\x00" * seg_count
    subtable_body = (
        struct.pack(">HHHH", seg_count_x2, search_range, entry_selector, range_shift)
        + end_codes
        + b"\x00\x00"
        + start_codes
        + id_deltas
        + id_range_offsets
    )
    subtable = struct.pack(">HHH", 4, 6 + len(subtable_body), 0) + subtable_body
    # Header + 1 encoding record (Unicode BMP)
    cmap = struct.pack(">HH", 0, 1) + struct.pack(">HHI", 3, 1, 12) + subtable

    # hmtx: advanceWidth=1000, lsb=100
    hmtx = b"".join(struct.pack(">Hh", 1000, 100) for _ in range(num_glyphs))

    # head (54 bytes, indexToLocFormat=1 -> 32-bit loca)
    head = bytearray(struct.pack(
        ">HHIIIHHqqhhhhHHhhh",
        1, 0, 0x00010000, 0, 0x5F0F3CF5,
        0x000B, units_per_em,
        0, 0,
        100, 0, 800, 700,
        0, 8, 2, 1, 0,
    ))

    # hhea
    hhea = struct.pack(
        ">IhhhHhhhhhhhhhhhH",
        0x00010000, 800, -200, 0,
        1000, 100, 100, 800,
        1, 0, 0,
        0, 0, 0, 0, 0,
        num_glyphs,
    )

    # maxp v1.0
    maxp = struct.pack(
        ">IH" + "H" * 13,
        0x00010000, num_glyphs,
        4, 1, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0,
    )

    # name (minimal empty English family name)
    fam = "SynthFont".encode("utf-16-be")
    name = (
        struct.pack(">HHH", 0, 2, 6 + 24)
        + struct.pack(">HHHHHH", 3, 1, 0x0409, 1, len(fam), 0)
        + struct.pack(">HHHHHH", 3, 1, 0x0409, 256, len(fam), 0)
        + fam
    )

    # post v3.0
    post = struct.pack(">IihhIIIII", 0x00030000, 0, -100, 50, 0, 0, 0, 0, 0)

    # OS/2 v1 (86 bytes)
    os2 = struct.pack(
        ">HhHHHhhhhhhhhhhh10sIIII4sHHHhhhHHII",
        1, 500, 400, 5, 0,
        650, 600, 0, 75,
        650, 600, 0, 350,
        50, 250, 0,
        b"\x00" * 10,
        0, 0, 0, 0,
        b"RTRM",
        0x0040, 0x0020, 0xFFFF,
        800, -200, 0,
        800, 200,
        0, 0,
    )

    tables: dict[bytes, bytes] = {
        b"OS/2": os2,
        b"cmap": cmap,
        b"glyf": bytes(glyf),
        b"head": bytes(head),
        b"hhea": hhea,
        b"hmtx": hmtx,
        b"loca": loca,
        b"maxp": maxp,
        b"name": name,
        b"post": post,
    }

    if variable_wght:
        # fvar table with 1 axis: 'wght' min=100.0, default=100.0 (Thin, like NotoSansSC), max=900.0
        fvar_header = struct.pack(">HHHHHHHH", 1, 0, 16, 2, 1, 20, 0, 8)
        axis_record = struct.pack(
            ">4siiiHH",
            b"wght",
            100 << 16,
            100 << 16,
            900 << 16,
            0,
            256,
        )
        tables[b"fvar"] = fvar_header + axis_record

    sorted_tags = sorted(tables.keys())
    num_tables = len(sorted_tags)
    entry_selector = num_tables.bit_length() - 1
    search_range = (1 << entry_selector) * 16
    range_shift = num_tables * 16 - search_range

    offset = 12 + num_tables * 16
    records = bytearray()
    body = bytearray()
    head_offset = 0
    for tag in sorted_tags:
        tdata = tables[tag]
        if tag == b"head":
            head_offset = offset
        records.extend(struct.pack(">4sIII", tag, _sfnt_checksum(tdata), offset, len(tdata)))
        body.extend(tdata)
        pad = (4 - (len(tdata) % 4)) % 4
        body.extend(b"\x00" * pad)
        offset += len(tdata) + pad

    font = bytearray(
        struct.pack(">IHHHH", 0x00010000, num_tables, search_range, entry_selector, range_shift)
        + records
        + body
    )
    csum_adj = (0xB1B0AFBA - _sfnt_checksum(bytes(font))) & 0xFFFFFFFF
    struct.pack_into(">I", font, head_offset + 8, csum_adj)
    return bytes(font)


def encode_rtxtthk1(
    *,
    speakers: dict[str, str] | None = None,
    by_id: dict[str, str] | None = None,
    by_text: dict[str, str] | None = None,
    font_priority: bool = True,
) -> bytes:
    def enc_section(d: dict[str, str]) -> bytes:
        out = bytearray(struct.pack("<I", len(d)))
        for k in sorted(d.keys()):
            kb = k.encode("utf-8")
            vb = d[k].encode("utf-8")
            out.extend(struct.pack("<I", len(kb)))
            out.extend(kb)
            out.extend(struct.pack("<I", len(vb)))
            out.extend(vb)
        return bytes(out)

    flags = 1 if font_priority else 0
    return (
        b"RTXTTHK1"
        + struct.pack("<II", 1, flags)
        + enc_section(speakers or {})
        + enc_section(by_id or {})
        + enc_section(by_text or {})
    )


class RetromVnTranslationContractTest(unittest.TestCase):
    def test_cmake_and_bridge_wire_text_hook_and_cjk_font(self):
        cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("src/retrom_text_hook.c", cmake)
        self.assertIn("_retrom_set_text_hook_bytes", cmake)
        self.assertIn("_retrom_text_hook_abi", cmake)

        bridge = (ROOT / "platform/retrom/bridge.mjs").read_text(encoding="utf-8")
        self.assertIn('abi = "xsystem4-host-v1"', bridge)
        self.assertIn("normalizeTextHook", bridge)
        self.assertIn("_retrom_set_text_hook_bytes", bridge)
        self.assertIn("XSYSTEM4_TEXT_HOOK_INVALID", bridge)

        sys4 = (ROOT / "src/system4.c").read_text(encoding="utf-8")
        self.assertIn('"cjk-font"', sys4)
        self.assertIn('"text-hook"', sys4)


class RetromVnTranslationNativeTest(unittest.TestCase):
    def test_text_hook_utf8_framing_sc_probe_and_wght_pinning(self):
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        if not cc:
            self.skipTest("No host C compiler available")
        pkg = subprocess.run(
            ["pkg-config", "--cflags", "--libs", "freetype2"],
            capture_output=True,
            text=True,
        )
        if pkg.returncode != 0:
            self.skipTest("Host freetype2 development package not available")

        # Prepare synthetic fonts & RTXTTHK1 fixtures in temp dir
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)

            ascii_cps = list(range(0x20, 0x7F))
            extra_anomaly = [ord(ch) for ch in ANOMALY_TEXT]
            jp_kana_kanji = [0x3042, 0x3044, 0x3046, 0x30A2, 0x30A4, 0x56FD, 0x4EBA, 0x671D, 0x3010, 0x3011]

            # 1. Full SC game font (covers all 24 SC_COVERAGE_PROBE + anomaly chars, but NOT 0x2605 ★)
            full_sc_ttf = tmp_path / "game_full_sc.ttf"
            full_sc_ttf.write_bytes(build_synthetic_ttf(ascii_cps + SC_COVERAGE_PROBE + extra_anomaly))

            # 2. JP-only game font (missing SC chars)
            jp_only_ttf = tmp_path / "game_jp_only.ttf"
            jp_only_ttf.write_bytes(build_synthetic_ttf(ascii_cps + jp_kana_kanji))

            # 3. Subset SC game font (covers first 20 SC chars 这..头, missing 鲷/邋/遢/骤)
            subset_sc_ttf = tmp_path / "game_subset_missing_rare.ttf"
            subset_sc_ttf.write_bytes(build_synthetic_ttf(ascii_cps + SC_COVERAGE_PROBE[:20]))

            # 4. Host CJK fallback font (variable wght=100..900 default 100 Thin, covers all SC + anomaly + ★)
            host_cjk_ttf = tmp_path / "host_cjk_var.ttf"
            host_cjk_ttf.write_bytes(
                build_synthetic_ttf(
                    ascii_cps + SC_COVERAGE_PROBE + extra_anomaly + jp_kana_kanji + [0x2605],
                    variable_wght=True,
                )
            )

            # 5. RTXTTHK1 binary fixture (fontPriority=true)
            hook_bin = tmp_path / "hook_fp1.bin"
            hook_bin.write_bytes(
                encode_rtxtthk1(
                    speakers={
                        "ランス": "兰斯",
                        "教師": "老师",
                    },
                    by_id={
                        "msg:825": ANOMALY_TEXT,
                        "str:5": "开始新游戏",
                        "scene_a.ain\x00msg:10": "多文件唯一条目",
                        "scene_a.ain\x00dup:1": "冲突A",
                        "scene_b.ain\x00dup:1": "冲突B",
                    },
                    by_text={
                        "朝の5時": "清晨5点",
                        "濃霧の中に大軍勢。": ANOMALY_TEXT,
                        "BISYA！": "轰隆！",
                        "おはようございます": "早上好",
                        "選択肢A": "【Retrom实测】选项一",
                    },
                    font_priority=True,
                )
            )

            # 6. RTXTTHK1 binary fixture (fontPriority=false)
            hook_fp0_bin = tmp_path / "hook_fp0.bin"
            hook_fp0_bin.write_bytes(
                encode_rtxtthk1(
                    by_text={"おはようございます": "早上好"},
                    font_priority=False,
                )
            )

            # Real NotoSansSC[wght].ttf variable font verification
            real_noto_path = ""
            expected_var_sha = "a3041811a78c361b1de50f953c805e0244951c21c5bd412f7232ef0d899af0da"
            import hashlib
            candidates = [ROOT / "dist/retrom-inputs/font/NotoSansSC.ttf"]
            for parent in ROOT.parents:
                candidates.extend(sorted(parent.glob("project/retrom-core/*/dist/retrom-inputs/font/NotoSansSC.ttf")))
                candidates.extend(sorted(parent.glob("project/retrom/.pfb/workspace/providers/installed/*/assets/xsystem4/font.ttf")))
            for cand in candidates:
                if cand.is_file() and hashlib.sha256(cand.read_bytes()).hexdigest() == expected_var_sha:
                    real_noto_path = str(cand)
                    break

            harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H

#include "system4.h"
#include "system4/ain.h"
#include "system4/fnl.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/gfx.h"
#include "gfx/font.h"
#include "retrom_text_hook.h"
#include "xsystem4.h"

/* Minimal stubs for gfx & globals needed by src/font_freetype.c and src/text.c */
struct config config = {
	.text_x_scale = 1.0f,
	.proportional_text = false,
};
bool game_rance02_mg = false;
bool game_rance6_mg = false;
bool game_rance7_mg = false;

static int g_rendered_glyph_count = 0;
static int g_nonempty_rmap_textures = 0;
static unsigned g_next_tex_handle = 1;

#define MAX_RECORDED_TEX 16384
struct recorded_tex_meta {
	int w;
	int h;
	bool has_ink;
	int min_x;
	int max_x;
};
static struct recorded_tex_meta g_tex_meta[MAX_RECORDED_TEX];

#define MAX_DRAW_EVENTS 256
struct recorded_draw_event {
	int draw_x;
	unsigned handle;
	int tex_w;
	bool has_ink;
	int ink_min_x;
	int ink_max_x;
};
static struct recorded_draw_event g_draw_events[MAX_DRAW_EVENTS];
static int g_draw_event_count = 0;

const char *display_sjis0(const char *s) { return s ? s : ""; }

void gfx_init_texture_rmap(Texture *dst, int w, int h, uint8_t *bitmap)
{
	dst->handle = g_next_tex_handle++;
	dst->w = w;
	dst->h = h;
	int min_x = w;
	int max_x = -1;
	for (int row = 0; row < h; row++) {
		for (int col = 0; col < w; col++) {
			if (bitmap[row * w + col] != 0) {
				if (col < min_x) min_x = col;
				if (col > max_x) max_x = col;
			}
		}
	}
	bool has_ink = (max_x >= min_x);
	if (dst->handle < MAX_RECORDED_TEX) {
		g_tex_meta[dst->handle].w = w;
		g_tex_meta[dst->handle].h = h;
		g_tex_meta[dst->handle].has_ink = has_ink;
		g_tex_meta[dst->handle].min_x = has_ink ? min_x : 0;
		g_tex_meta[dst->handle].max_x = has_ink ? max_x : -1;
	}
	if (has_ink)
		g_nonempty_rmap_textures++;
}

void gfx_init_texture_rgba(Texture *dst, int w, int h, SDL_Color color)
{
	(void)color;
	dst->handle = g_next_tex_handle++;
	dst->w = w;
	dst->h = h;
}

void gfx_delete_texture(Texture *t) { t->handle = 0; }
void gfx_fill(Texture *dst, int x, int y, int w, int h, int r, int g, int b)
{
	(void)dst; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b;
}
void gfx_draw_glyph(Texture *dst, float x, int y, Texture *t, SDL_Color c, float scale_x, float edge, bool blend)
{
	(void)dst; (void)y; (void)c; (void)scale_x; (void)edge; (void)blend;
	assert(t && t->handle != 0);
	g_rendered_glyph_count++;
	if (g_draw_event_count < MAX_DRAW_EVENTS && t->handle < MAX_RECORDED_TEX) {
		struct recorded_tex_meta *m = &g_tex_meta[t->handle];
		int dx = (int)lroundf(x);
		struct recorded_draw_event *ev = &g_draw_events[g_draw_event_count++];
		ev->draw_x = dx;
		ev->handle = t->handle;
		ev->tex_w = t->w;
		ev->has_ink = m->has_ink;
		ev->ink_min_x = dx + m->min_x;
		ev->ink_max_x = dx + m->max_x;
	}
}
void gfx_draw_glyph_to_pmap(Texture *dst, float x, int y, Texture *t, Rectangle r, SDL_Color c, float scale_x)
{
	(void)dst; (void)x; (void)y; (void)r; (void)c; (void)scale_x;
	assert(t && t->handle != 0);
	g_rendered_glyph_count++;
}
void gfx_draw_glyph_to_amap(Texture *dst, float x, int y, Texture *t, Rectangle r, float scale_x)
{
	(void)dst; (void)x; (void)y; (void)r; (void)scale_x;
	assert(t && t->handle != 0);
	g_rendered_glyph_count++;
}
struct fnl *fnl_open(const char *path) { (void)path; return NULL; }
struct font *fnl_font_load(struct fnl *lib, unsigned index) { (void)lib; (void)index; return NULL; }

static void test_rtxtthk1_validation_and_lookup(const char *hook_fp1_path, const char *hook_fp0_path)
{
	/* Invalid payloads rejected cleanly */
	const uint8_t bad_magic[28] = "NOTMAGIC\x01\x00\x00\x00\x01\x00\x00\x00";
	assert(!retrom_text_hook_load(bad_magic, sizeof(bad_magic)));
	assert(!retrom_text_hook_is_active());

	const uint8_t bad_ver[28] = {
		'R','T','X','T','T','H','K','1',
		2,0,0,0, 1,0,0,0,
		0,0,0,0, 0,0,0,0, 0,0,0,0
	};
	assert(!retrom_text_hook_load(bad_ver, sizeof(bad_ver)));

	const uint8_t trailing[29] = {
		'R','T','X','T','T','H','K','1',
		1,0,0,0, 1,0,0,0,
		0,0,0,0, 0,0,0,0, 0,0,0,0, 0xFF
	};
	assert(!retrom_text_hook_load(trailing, sizeof(trailing)));

	/* Invalid UTF-8 inside key rejected */
	const uint8_t bad_utf8[] = {
		'R','T','X','T','T','H','K','1',
		1,0,0,0, 1,0,0,0,
		0,0,0,0,
		0,0,0,0,
		1,0,0,0,
		2,0,0,0, 0xFF, 0xFE,
		1,0,0,0, 'a'
	};
	assert(!retrom_text_hook_load(bad_utf8, sizeof(bad_utf8)));

	/* Load valid fontPriority=false table */
	assert(retrom_text_hook_load_file(hook_fp0_path));
	assert(retrom_text_hook_is_active());
	assert(!retrom_text_hook_font_priority());
	assert(retrom_text_hook_by_text_count() == 1);

	/* Load valid fontPriority=true table */
	assert(retrom_text_hook_load_file(hook_fp1_path));
	assert(retrom_text_hook_is_active());
	assert(retrom_text_hook_font_priority());
	assert(retrom_text_hook_speaker_count() == 2);
	assert(retrom_text_hook_by_id_count() == 5);
	assert(retrom_text_hook_by_text_count() == 5);

	char *out = NULL;
	size_t out_len = 0;

	/* by_id exact, unambiguous multi-file suffix, and ambiguous conflict rejection */
	assert(retrom_text_hook_resolve_by_id("msg:825", 7, &out, &out_len));
	assert(strcmp(out, "【Retrom实测】鲷鱼烧·邋遢·骤") == 0);
	free(out);

	assert(retrom_text_hook_resolve_by_id("msg:10", 6, &out, &out_len));
	assert(strcmp(out, "多文件唯一条目") == 0);
	free(out);

	assert(!retrom_text_hook_resolve_by_id("dup:1", 5, &out, &out_len));

	/* Normalized exact lookup preserves outer ASCII and fullwidth spaces */
	const char *padded = "　おはようございます  ";
	assert(retrom_text_hook_translate_utf8(padded, strlen(padded), -1, true, &out, &out_len));
	assert(strcmp(out, "　早上好  ") == 0);
	free(out);

	/* Double-translation guard prevents re-translating already emitted output */
	assert(!retrom_text_hook_translate_utf8("早上好", strlen("早上好"), -1, true, &out, &out_len));

	/* Bracketed speaker resolution and 【speaker】body composite */
	assert(retrom_text_hook_translate_utf8("【ランス】", strlen("【ランス】"), -1, true, &out, &out_len));
	assert(strcmp(out, "【兰斯】") == 0);
	free(out);

	const char *composite = "【ランス】濃霧の中に大軍勢。";
	assert(retrom_text_hook_translate_utf8(composite, strlen(composite), -1, true, &out, &out_len));
	assert(strcmp(out, "【兰斯】【Retrom实测】鲷鱼烧·邋遢·骤") == 0);
	free(out);

	/* Outer <F0>...</F> tag wrapper preservation (Gpx2Plus / Daibanchou style) */
	const char *tagged = "<F0>　　BISYA！</F>";
	assert(retrom_text_hook_translate_utf8(tagged, strlen(tagged), -1, true, &out, &out_len));
	assert(strcmp(out, "<F0>　　轰隆！</F>") == 0);
	free(out);

	/* Multi-line fallback */
	const char *multi = "朝の5時\nおはようございます";
	assert(retrom_text_hook_translate_utf8(multi, strlen(multi), -1, true, &out, &out_len));
	assert(strcmp(out, "清晨5点\n早上好") == 0);
	free(out);
}

static void test_utf8_vm_framing_and_string_ops(void)
{
	const char *anomaly = "【Retrom实测】鲷鱼烧·邋遢·骤";
	size_t framed_len = 0;
	char *framed = retrom_frame_utf8_for_vm(anomaly, strlen(anomaly), &framed_len);
	assert(framed != NULL);
	/* ASCII "Retrom" stays raw outside \x0E...\x0F for tag/format compatibility */
	assert(strstr(framed, "Retrom") != NULL);
	assert(strchr(framed, RETROM_UTF8_SO) != NULL);
	assert(strchr(framed, RETROM_UTF8_SI) != NULL);

	/* Logical char count (18) and SJIS/GBK-equivalent display byte width (30) */
	assert(retrom_str_count_char(framed) == 18);
	assert(retrom_cstr_display_bytes(framed) == 30);

	struct string *s = make_string(framed, framed_len);
	assert(retrom_str_display_bytes(s) == 30);

	/* Round-trip decode back to exact UTF-8 */
	char *decoded = retrom_decode_vm_string_to_utf8(s->text, s->size, NULL);
	assert(strcmp(decoded, anomaly) == 0);
	free(decoded);

	/* Simulate Rance 7 typewriter S_GETPART(s, i, 1) across all 18 characters */
	struct string *reassembled = make_string("", 0);
	for (int i = 0; i < 18; i++) {
		struct string *ch = retrom_string_copy(s, i, 1);
		assert(retrom_str_count_char(ch->text) == 1);
		string_append(&reassembled, ch);
		free_string(ch);
	}
	decoded = retrom_decode_vm_string_to_utf8(reassembled->text, reassembled->size, NULL);
	assert(strcmp(decoded, anomaly) == 0);
	free(decoded);
	free_string(reassembled);

	/* Simulate Rance 7 sp_text_draw_bar_clip_shadow: C_REF + code_to_string (C_ASSIGN) */
	struct string *via_cref = make_string("", 0);
	for (int i = 0; i < 18; i++) {
		int c = retrom_string_get_char(s, i);
		assert(c != 0);
		struct string *one = make_string(" ", 1);
		retrom_string_set_char(&one, 0, (unsigned int)c);
		assert(retrom_str_count_char(one->text) == 1);
		string_append(&via_cref, one);
		free_string(one);
	}
	decoded = retrom_decode_vm_string_to_utf8(via_cref->text, via_cref->size, NULL);
	assert(strcmp(decoded, anomaly) == 0);
	free(decoded);
	free_string(via_cref);

	/* S_PUSHBACK2, S_POPBACK2, S_ERASE2, S_FIND */
	struct string *built = make_string("", 0);
	for (int i = 0; i < 18; i++) {
		retrom_string_push_back(&built, retrom_string_get_char(s, i));
	}
	decoded = retrom_decode_vm_string_to_utf8(built->text, built->size, NULL);
	assert(strcmp(decoded, anomaly) == 0);
	free(decoded);

	struct string *needle_ascii = make_string("Retrom", 6);
	assert(retrom_string_find(built, needle_ascii) == 1);
	free_string(needle_ascii);

	/* SJIS needle "【" (0x81 0x79) finds UTF-8 "【" at index 0 */
	use_gbk = false;
	struct string *needle_sjis = make_string("\x81\x79", 2);
	assert(retrom_string_find(built, needle_sjis) == 0);
	free_string(needle_sjis);

	retrom_string_pop_back(&built);
	assert(retrom_str_count_char(built->text) == 17);
	retrom_string_erase(&built, 0);
	assert(retrom_str_count_char(built->text) == 16);
	decoded = retrom_decode_vm_string_to_utf8(built->text, built->size, NULL);
	assert(strcmp(decoded, "Retrom实测】鲷鱼烧·邋遢·") == 0);
	free(decoded);
	free_string(built);

	/* retrom_extract_char walks all 18 chars cleanly into 8-byte buffer */
	bool in_utf8 = false;
	const char *p = s->text;
	int extracted_count = 0;
	while (*p) {
		char chbuf[8];
		const char *next = retrom_extract_char(p, &in_utf8, chbuf, sizeof(chbuf));
		assert(next != p);
		assert(chbuf[0] != '\0');
		extracted_count++;
		p = next;
	}
	assert(extracted_count == 18);

	free_string(s);
	free(framed);
}

static void test_ain_interception_and_safety_guards(void)
{
	/* Build minimal mock AIN with SJIS messages and strings (including protected entries) */
	use_gbk = false;
	struct ain mock_ain = {0};
	struct string *msgs[2];
	msgs[0] = make_string("", 0);
	char *sjis_825 = utf2sjis("朝の5時", 0);
	msgs[1] = make_string(sjis_825, strlen(sjis_825));
	free(sjis_825);
	mock_ain.messages = msgs;
	mock_ain.nr_messages = 2;

	struct string *strs[6];
	strs[0] = make_string("", 0);
	char *sjis_choice = utf2sjis("選択肢A", 0);
	strs[1] = make_string(sjis_choice, strlen(sjis_choice));
	free(sjis_choice);
	char *sjis_font = utf2sjis("ＭＳ ゴシック", 0);
	strs[2] = make_string(sjis_font, strlen(sjis_font));
	free(sjis_font);
	strs[3] = make_string("cg001.qnt", 9);
	strs[4] = make_string("dir/file", 8);
	char *sjis_speaker = utf2sjis("ランス", 0);
	strs[5] = make_string(sjis_speaker, strlen(sjis_speaker));
	free(sjis_speaker);
	mock_ain.strings = strs;
	mock_ain.nr_strings = 6;

	/* Message lookup translates SJIS input -> UTF-8 Chinese framed string */
	struct string *m1 = retrom_text_hook_get_message(&mock_ain, 1);
	char *u1 = retrom_decode_vm_string_to_utf8(m1->text, m1->size, NULL);
	assert(strcmp(u1, "清晨5点") == 0);
	free(u1);
	free_string(m1);

	/* Choice & speaker strings translate; protected font/file/path strings are untouched */
	struct string *s1 = retrom_text_hook_get_string(&mock_ain, 1);
	char *us1 = retrom_decode_vm_string_to_utf8(s1->text, s1->size, NULL);
	assert(strcmp(us1, "【Retrom实测】选项一") == 0);
	free(us1);
	free_string(s1);

	struct string *s5 = retrom_text_hook_get_string(&mock_ain, 5);
	char *us5 = retrom_decode_vm_string_to_utf8(s5->text, s5->size, NULL);
	assert(strcmp(us5, "开始新游戏") == 0); /* str:5 in by_id takes precedence */
	free(us5);
	free_string(s5);

	struct string *s2 = retrom_text_hook_get_string(&mock_ain, 2);
	assert(strcmp(s2->text, strs[2]->text) == 0);
	free_string(s2);

	struct string *s3 = retrom_text_hook_get_string(&mock_ain, 3);
	assert(strcmp(s3->text, "cg001.qnt") == 0);
	free_string(s3);

	/* Render-time fallback translates dynamically constructed SJIS strings and guards double translation */
	char *sjis_dyn = utf2sjis("濃霧の中に大軍勢。", 0);
	char *owned = NULL;
	const char *r1 = retrom_text_hook_translate_render_cstr(sjis_dyn, &owned);
	assert(owned != NULL);
	char *ur1 = retrom_decode_vm_string_to_utf8(r1, strlen(r1), NULL);
	assert(strcmp(ur1, "【Retrom实测】鲷鱼烧·邋遢·骤") == 0);
	free(ur1);
	/* Second pass on already-framed string must NOT re-translate */
	char *owned2 = NULL;
	const char *r2 = retrom_text_hook_translate_render_cstr(r1, &owned2);
	assert(owned2 == NULL && r2 == r1);
	free(owned);
	free(sjis_dyn);

	retrom_text_hook_clear();
	for (int i = 0; i < 2; i++) free_string(msgs[i]);
	for (int i = 0; i < 6; i++) free_string(strs[i]);
}

static void test_freetype_sc_probe_fallback_and_wght_pinning(
    const char *full_sc_path,
    const char *jp_only_path,
    const char *subset_sc_path,
    const char *host_cjk_path,
    const char *hook_fp1_path,
    const char *real_noto_path)
{
	ft_font_init();

	/* Direct 24-char SC_COVERAGE_PROBE verification */
	assert(ft_font_file_covers_simplified_chinese(full_sc_path));
	assert(!ft_font_file_covers_simplified_chinese(jp_only_path));
	assert(!ft_font_file_covers_simplified_chinese(subset_sc_path));
	assert(ft_font_file_covers_simplified_chinese(host_cjk_path));

	/* Case A: Full SC game font + host CJK under font_priority=true -> PRESERVE game font + per-glyph fallback */
	struct font *f_full = ft_font_load_with_fallback(full_sc_path, host_cjk_path, true);
	assert(f_full != NULL);
	assert(!ft_font_is_using_fallback_as_primary(f_full));
	assert(ft_font_has_fallback(f_full));
	/* Verify per-glyph fallback renders ★ (0x2605, present ONLY in host_cjk) */
	struct font_size *fs_full = f_full->get_size(f_full, 24.0f);
	struct glyph g_star = {0};
	int before_nonempty = g_nonempty_rmap_textures;
	assert(f_full->get_glyph(fs_full, &g_star, 0x2605u, FONT_WEIGHT_NORMAL));
	assert(g_nonempty_rmap_textures == before_nonempty + 1);

	/* Case B: JP-only game font + host CJK under font_priority=true -> SWITCH to host CJK */
	struct font *f_jp_fp1 = ft_font_load_with_fallback(jp_only_path, host_cjk_path, true);
	assert(f_jp_fp1 != NULL);
	assert(ft_font_is_using_fallback_as_primary(f_jp_fp1));
	double wght = 0.0;
	assert(ft_font_get_weight_coord(f_jp_fp1, &wght));
	assert(fabs(wght - 400.0) < 0.01);

	/* Case C: JP-only game font + host CJK under font_priority=false -> PRESERVE game font */
	struct font *f_jp_fp0 = ft_font_load_with_fallback(jp_only_path, host_cjk_path, false);
	assert(f_jp_fp0 != NULL);
	assert(!ft_font_is_using_fallback_as_primary(f_jp_fp0));
	assert(ft_font_has_fallback(f_jp_fp0));

	/* Case D: Subset SC missing 鲷/邋/遢/骤 under font_priority=true -> SWITCH to host CJK */
	struct font *f_subset = ft_font_load_with_fallback(subset_sc_path, host_cjk_path, true);
	assert(f_subset != NULL);
	assert(ft_font_is_using_fallback_as_primary(f_subset));
	wght = 0.0;
	assert(ft_font_get_weight_coord(f_subset, &wght));
	assert(fabs(wght - 400.0) < 0.01);

	/* Case E: End-to-end gfx_font_init + gfx_size_text + gfx_render_text on anomaly string + FNL bypass */
	assert(retrom_text_hook_load_file(hook_fp1_path));
	config.font_paths[FONT_GOTHIC] = (char *)subset_sc_path;
	config.font_paths[FONT_MINCHO] = (char *)jp_only_path;
	config.cjk_font_path = (char *)host_cjk_path;
	gfx_font_init();

	/* Face 256 (FNL slot) must bypass to FreeType Gothic under font_priority=true */
	struct font_size *fnl_redirect = gfx_font_get_size(256, 24.0f);
	assert(fnl_redirect != NULL);
	assert(fnl_redirect->font->charmap == CHARMAP_UNICODE);

	char *framed_anomaly = retrom_frame_utf8_for_vm("【Retrom实测】鲷鱼烧·邋遢·骤",
	                                                strlen("【Retrom实测】鲷鱼烧·邋遢·骤"), NULL);
	struct text_style ts = {
		.face = FONT_GOTHIC,
		.size = 24.0f,
		.weight = FW_NORMAL,
		.scale_x = 1.0f,
		.space_scale_x = 1.0f,
		.color = {255, 255, 255, 255},
	};
	float measured_w = gfx_size_text(&ts, framed_anomaly);
	/* 30 half-width columns * (24 / 2) = 360.0px */
	assert(fabsf(measured_w - 360.0f) < 0.01f);

	Texture dst = { .handle = 999, .w = 800, .h = 600 };
	g_rendered_glyph_count = 0;
	int rendered_w = gfx_render_text(&dst, 0.0f, 0, framed_anomaly, &ts, false);
	assert(g_rendered_glyph_count == 18);
	assert(rendered_w == 360);
	free(framed_anomaly);

	/* Optional real NotoSansSC variable font verification */
	if (real_noto_path && *real_noto_path) {
		assert(ft_font_file_covers_simplified_chinese(real_noto_path));
		struct font *f_real = ft_font_load_with_fallback(real_noto_path, NULL, true);
		assert(f_real != NULL);
		double real_wght = 0.0;
		assert(ft_font_get_weight_coord(f_real, &real_wght));
		assert(fabs(real_wght - 400.0) < 0.01);
	}
}

static void verify_string_zero_overlap(struct font *f, const char *utf8_str, float sz, unsigned weight_val)
{
	size_t framed_len = 0;
	char *framed = retrom_frame_utf8_for_vm(utf8_str, strlen(utf8_str), &framed_len);
	assert(framed != NULL);
	struct string *s = make_string(framed, framed_len);
	int logical_chars = retrom_str_count_char(s->text);
	int display_bytes = retrom_str_display_bytes(s);

	struct text_style ts = {
		.face = FONT_GOTHIC,
		.size = sz,
		.weight = weight_val,
		.scale_x = 1.0f,
		.space_scale_x = 1.0f,
		.color = {255, 255, 255, 255},
		.font_size = f->get_size(f, sz),
	};
	float expected_w = (float)display_bytes * (sz / 2.0f);
	float measured_w = gfx_size_text(&ts, s->text);
	assert(fabsf(measured_w - expected_w) < 0.01f);

	Texture dst = { .handle = 999, .w = 2048, .h = 256 };

	/* Path A: Whole-string draw */
	g_draw_event_count = 0;
	int whole_w = gfx_render_text(&dst, 0.0f, 0, s->text, &ts, false);
	assert(whole_w == lroundf(expected_w));
	assert(g_draw_event_count == logical_chars);

	struct recorded_draw_event whole_events[MAX_DRAW_EVENTS];
	memcpy(whole_events, g_draw_events, (size_t)g_draw_event_count * sizeof(whole_events[0]));
	int whole_count = g_draw_event_count;

	int prev_max_x = -100000;
	for (int i = 0; i < whole_count; i++) {
		if (!whole_events[i].has_ink)
			continue;
		if (prev_max_x > -100000) {
			if (prev_max_x >= whole_events[i].ink_min_x) {
				fprintf(stderr,
					"OVERLAP (whole) str='%s' sz=%.0f weight=%u idx=%d prev_max=%d cur_min=%d\n",
					utf8_str, sz, weight_val, i, prev_max_x, whole_events[i].ink_min_x);
				assert(prev_max_x < whole_events[i].ink_min_x);
			}
		}
		prev_max_x = whole_events[i].ink_max_x;
	}

	/* Path B: Char-by-char draw (Rance 7 sp_text_draw_bar_clip_shadow C_REF + C_ASSIGN + SP_TextDraw) */
	g_draw_event_count = 0;
	int pos_x = 0;
	for (int i = 0; i < logical_chars; i++) {
		int c = retrom_string_get_char(s, i);
		assert(c != 0);
		struct string *one = make_string(" ", 1);
		retrom_string_set_char(&one, 0, (unsigned int)c);
		pos_x += gfx_render_text(&dst, (float)pos_x, 0, one->text, &ts, false);
		free_string(one);
	}
	assert(pos_x == lroundf(expected_w));
	assert(g_draw_event_count == whole_count);

	prev_max_x = -100000;
	for (int i = 0; i < g_draw_event_count; i++) {
		assert(g_draw_events[i].has_ink == whole_events[i].has_ink);
		assert(g_draw_events[i].ink_min_x == whole_events[i].ink_min_x);
		assert(g_draw_events[i].ink_max_x == whole_events[i].ink_max_x);
		if (!g_draw_events[i].has_ink)
			continue;
		if (prev_max_x > -100000) {
			assert(prev_max_x < g_draw_events[i].ink_min_x);
		}
		prev_max_x = g_draw_events[i].ink_max_x;
	}

	free_string(s);
	free(framed);
}

static void test_mixed_cjk_ascii_zero_overlap(const char *real_noto_path)
{
	assert(real_noto_path && *real_noto_path);
	assert(ft_font_file_covers_simplified_chinese(real_noto_path));
	struct font *f_real = ft_font_load_with_fallback(real_noto_path, NULL, true);
	assert(f_real != NULL);
	double real_wght = 0.0;
	assert(ft_font_get_weight_coord(f_real, &real_wght));
	assert(fabs(real_wght - 400.0) < 0.01);

	const char *cases[] = {
		"【Retrom实测】清晨5点·鲷鱼烧·邋遢·骤",
		"彩色显示器（Retrom）",
		"W实m测M点 WWmmMM R5e0o",
	};
	const float sizes[] = { 16.0f, 20.0f, 24.0f, 28.0f };
	const unsigned weights[] = { FW_NORMAL, FW_BOLD, FW_HEAVY };

	for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
		for (size_t w = 0; w < sizeof(weights) / sizeof(weights[0]); w++) {
			for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
				verify_string_zero_overlap(f_real, cases[c], sizes[s], weights[w]);
			}
		}
	}

	/* Verify ALL printable ASCII (0x21..0x7E) fit strictly inside half-width cell size/2 */
	for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
		int px = (int)sizes[s];
		int cell_w = px / 2;
		struct font_size *fs = f_real->get_size(f_real, sizes[s]);
		for (size_t w = 0; w < sizeof(weights) / sizeof(weights[0]); w++) {
			enum font_weight fw = gfx_int_to_font_weight((int)weights[w]);
			for (uint32_t cp = 0x21u; cp <= 0x7Eu; cp++) {
				struct glyph g = {0};
				assert(f_real->get_glyph(fs, &g, cp, fw));
				assert(fabsf(g.advance - (sizes[s] / 2.0f)) < 0.01f);
				assert(g.rect.w == cell_w);
				unsigned h = g.t[fw].handle;
				assert(h > 0 && h < MAX_RECORDED_TEX);
				assert(g_tex_meta[h].has_ink);
				int rel_min = g_tex_meta[h].min_x - g.rect.x;
				int rel_max = g_tex_meta[h].max_x - g.rect.x;
				assert(rel_min >= 0);
				assert(rel_max < cell_w);
			}
		}
	}

	/* Verify gfx_size_char_extent fits inside size/2 for wide ASCII ('W', 'm', 'M', 'R', '5') */
	struct text_style ts24 = {
		.face = FONT_GOTHIC,
		.size = 24.0f,
		.weight = FW_BOLD,
		.scale_x = 1.0f,
		.space_scale_x = 1.0f,
		.font_size = f_real->get_size(f_real, 24.0f),
	};
	const char *wide_ascii[] = { "W", "m", "M", "R", "5" };
	for (size_t i = 0; i < sizeof(wide_ascii) / sizeof(wide_ascii[0]); i++) {
		float ext = gfx_size_char_extent(&ts24, wide_ascii[i]);
		assert(fabsf(ext - 12.0f) < 0.01f);
	}

	/* Verify CJK glyphs are NOT horizontally distorted at FW_NORMAL */
	FT_Library ref_lib = NULL;
	FT_Face ref_face = NULL;
	assert(FT_Init_FreeType(&ref_lib) == 0);
	assert(FT_New_Face(ref_lib, real_noto_path, 0, &ref_face) == 0);
	if (FT_HAS_MULTIPLE_MASTERS(ref_face)) {
		FT_MM_Var *mm = NULL;
		assert(FT_Get_MM_Var(ref_face, &mm) == 0);
		FT_Fixed *coords = xcalloc(mm->num_axis, sizeof(FT_Fixed));
		const FT_Tag wght_tag = FT_MAKE_TAG('w', 'g', 'h', 't');
		for (FT_UInt i = 0; i < mm->num_axis; i++) {
			coords[i] = mm->axis[i].def;
			if (mm->axis[i].tag == wght_tag)
				coords[i] = (FT_Fixed)llround(400.0 * 65536.0);
		}
		assert(FT_Set_Var_Design_Coordinates(ref_face, mm->num_axis, coords) == 0);
		free(coords);
		FT_Done_MM_Var(ref_lib, mm);
	}
	assert(FT_Set_Pixel_Sizes(ref_face, 0, 24) == 0);
	const uint32_t cjk_check[] = { 0x5B9E, 0x6D4B, 0x6E05, 0x6668, 0x70B9, 0x9CB7, 0x908B, 0x9062, 0x9AA4, 0x5F69, 0x8272 };
	struct font_size *fs24 = f_real->get_size(f_real, 24.0f);
	for (size_t i = 0; i < sizeof(cjk_check) / sizeof(cjk_check[0]); i++) {
		assert(FT_Load_Char(ref_face, cjk_check[i], FT_LOAD_RENDER) == 0);
		int rw = (int)ref_face->glyph->bitmap.width;
		int rh = (int)ref_face->glyph->bitmap.rows;
		int rmin = rw, rmax = -1;
		for (int row = 0; row < rh; row++) {
			for (int col = 0; col < rw; col++) {
				if (ref_face->glyph->bitmap.buffer[row * rw + col] != 0) {
					if (col < rmin) rmin = col;
					if (col > rmax) rmax = col;
				}
			}
		}
		int expected_ink_w = rmax - rmin + 1;
		struct glyph g = {0};
		assert(f_real->get_glyph(fs24, &g, cjk_check[i], FONT_WEIGHT_NORMAL));
		unsigned h = g.t[FONT_WEIGHT_NORMAL].handle;
		int actual_ink_w = g_tex_meta[h].max_x - g_tex_meta[h].min_x + 1;
		assert(actual_ink_w == expected_ink_w);
	}
	FT_Done_Face(ref_face);
	FT_Done_FreeType(ref_lib);

	/* Verify resting variable font weight coordinate remains pinned at wght=400.0 */
	real_wght = 0.0;
	assert(ft_font_get_weight_coord(f_real, &real_wght));
	assert(fabs(real_wght - 400.0) < 0.01);

	/* Verify proportional_text=true still preserves natural proportional advance */
	config.proportional_text = true;
	struct font_size *fs_prop = f_real->get_size(f_real, 30.0f);
	struct glyph g_prop_m = {0};
	assert(f_real->get_glyph(fs_prop, &g_prop_m, 'm', FONT_WEIGHT_NORMAL));
	assert(g_prop_m.advance > 20.0f);
	config.proportional_text = false;

	printf("MIXED_CJK_ASCII_OVERLAP_TEST_PASSED\n");
}

static void test_static_font_half_width_embolden_fit(const char *static_ttf_path)
{
	/* Synthetic static font has 0.7*em wide ASCII glyphs and no fvar wght axis,
	 * exercising the FT_Bitmap_Embolden + horizontal fit path for non-variable fonts. */
	struct font *f_static = ft_font_load(static_ttf_path);
	assert(f_static != NULL);
	const unsigned weights[] = { FW_NORMAL, FW_BOLD, FW_HEAVY };
	struct font_size *fs24 = f_static->get_size(f_static, 24.0f);
	for (size_t w = 0; w < sizeof(weights) / sizeof(weights[0]); w++) {
		enum font_weight fw = gfx_int_to_font_weight((int)weights[w]);
		struct glyph g = {0};
		assert(f_static->get_glyph(fs24, &g, 'm', fw));
		assert(g.rect.w == 12);
		unsigned h = g.t[fw].handle;
		assert(g_tex_meta[h].has_ink);
		assert(g_tex_meta[h].min_x - g.rect.x >= 0);
		assert(g_tex_meta[h].max_x - g.rect.x < 12);
	}
}

int main(int argc, char **argv)
{
	assert(argc == 8);
	test_rtxtthk1_validation_and_lookup(argv[5], argv[6]);
	test_utf8_vm_framing_and_string_ops();
	test_ain_interception_and_safety_guards();
	test_freetype_sc_probe_fallback_and_wght_pinning(
		argv[1], argv[2], argv[3], argv[4], argv[5], argv[7]);
	test_static_font_half_width_embolden_fit(argv[1]);
	if (argv[7] && argv[7][0]) {
		test_mixed_cjk_ascii_zero_overlap(argv[7]);
	}
	printf("ALL_XSYSTEM4_VN_TRANSLATION_TESTS_PASSED\n");
	return 0;
}
"""
            harness_c = tmp_path / "vn_translation_test.c"
            harness_c.write_text(harness, encoding="utf-8")
            binary = tmp_path / "vn_translation_test"

            # Provide minimal stub SDL.h so font_freetype.c & text.c compile cleanly without SDL2 dev headers
            stub_inc = tmp_path / "stubs"
            stub_inc.mkdir()
            (stub_inc / "SDL.h").write_text(
                "#ifndef STUB_SDL_H\n"
                "#define STUB_SDL_H\n"
                "#include <math.h>\n"
                "#include <stdint.h>\n"
                "typedef struct { uint8_t r, g, b, a; } SDL_Color;\n"
                "typedef struct { int x, y; } SDL_Point;\n"
                "typedef struct { int x, y, w, h; } SDL_Rect;\n"
                "#endif\n",
                encoding="utf-8",
            )
            (stub_inc / "cglm").mkdir()
            (stub_inc / "cglm/types.h").write_text(
                "#ifndef STUB_CGLM_H\n#define STUB_CGLM_H\ntypedef float mat4[4][4];\n#endif\n",
                encoding="utf-8",
            )
            (stub_inc / "GL").mkdir()
            (stub_inc / "GLES3").mkdir()
            (stub_inc / "GLES3/gl3.h").write_text(
                "#ifndef STUB_GL3_H\n"
                "#define STUB_GL3_H\n"
                "typedef unsigned int GLuint;\n"
                "typedef unsigned int GLenum;\n"
                "typedef float GLfloat;\n"
                "#endif\n",
                encoding="utf-8",
            )

            ft_flags = pkg.stdout.split()
            cmd = [
                cc,
                "-std=c11",
                "-D_DEFAULT_SOURCE",
                "-DUSE_GLES",
                "-Wall",
                "-Wextra",
                "-Wno-unused-parameter",
                f"-I{ROOT / 'include'}",
                f"-I{ROOT / 'subprojects/libsys4/include'}",
                f"-I{stub_inc}",
                str(harness_c),
                str(ROOT / "src/retrom_text_hook.c"),
                str(ROOT / "src/font_freetype.c"),
                str(ROOT / "src/text.c"),
                str(ROOT / "subprojects/libsys4/src/hashtable.c"),
                str(ROOT / "subprojects/libsys4/src/string.c"),
                str(ROOT / "subprojects/libsys4/src/system.c"),
                str(ROOT / "subprojects/libsys4/src/utfsjis.c"),
                *ft_flags,
                "-lm",
                "-o",
                str(binary),
            ]
            comp = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, f"Compile failed:\n{comp.stderr}\n{comp.stdout}")

            run = subprocess.run(
                [
                    str(binary),
                    str(full_sc_ttf),
                    str(jp_only_ttf),
                    str(subset_sc_ttf),
                    str(host_cjk_ttf),
                    str(hook_bin),
                    str(hook_fp0_bin),
                    real_noto_path,
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(run.returncode, 0, f"Test binary failed:\n{run.stderr}\n{run.stdout}")
            if real_noto_path:
                self.assertIn("MIXED_CJK_ASCII_OVERLAP_TEST_PASSED", run.stdout)
            self.assertIn("ALL_XSYSTEM4_VN_TRANSLATION_TESTS_PASSED", run.stdout)


if __name__ == "__main__":
    unittest.main()
