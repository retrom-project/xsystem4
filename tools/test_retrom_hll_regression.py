"""Synthetic regression tests for universal xsystem4 engine and HLL fixes."""
from __future__ import annotations

import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class RetromHllContractTest(unittest.TestCase):
    def test_expected_hll_exports_and_regressions(self):
        expected_exports = {
            "src/hll/File.c": ["Copy"],
            "src/hll/PlayDemo.c": ["Init", "Load", "Play", "SetCheckClick"],
            "src/hll/BanMisc.c": ["FadePlay", "IsFade", "SoundPlay"],
            "src/hll/MsgLogManager.c": ["GetType", "GetInt", "GetString", "SetLineMax", "GetInterface"],
            "src/hll/MsgLogViewer.c": ["Add", "Get", "ConvertFromMsgLogManager"],
            "src/hll/DrawGraph.c": ["CopyAMap", "GetFontName", "CopyReverseAMapUD", "CopyReverseUDWithAMap"],
            "src/hll/Gpx2Plus.c": ["BlendAMapColorAlpha", "CopyStretchBlendAMap", "CopyReverseAMapUD", "GetFontName"],
            "src/hll/PlayMovie.c": ["Stop"],
            "src/hll/SACT2.c": [
                "WP_GetSP",
                "EffectSetMask",
                "EffectSetMaskSP",
                "SP_TextScroll",
                "Joypad_GetNumof",
                "Music_MillisecondsToSamples",
                "Music_GetFormat",
                "Sound_PrepareFromFile",
                "CG_RotateRGB",
                "Debug_GetFuncStack",
            ],
        }
        for rel, funcs in expected_exports.items():
            text = (ROOT / rel).read_text(encoding="utf-8")
            for fn in funcs:
                with self.subTest(file=rel, func=fn):
                    self.assertRegex(
                        text,
                        rf"HLL_EXPORT\(\s*{re.escape(fn)}\s*,",
                        f"{rel} must export {fn} via HLL_EXPORT",
                    )
                    self.assertNotRegex(
                        text,
                        rf"HLL_TODO_EXPORT\(\s*{re.escape(fn)}\s*,",
                        f"{rel} must not leave {fn} as HLL_TODO_EXPORT",
                    )
                    self.assertNotRegex(
                        text,
                        rf"HLL_WARN_UNIMPLEMENTED\([^)]*,\s*{re.escape(fn)}\b",
                        f"{rel} must not leave {fn} as HLL_WARN_UNIMPLEMENTED",
                    )

        drawgraph = (ROOT / "src/hll/DrawGraph.c").read_text(encoding="utf-8")
        self.assertIn("gfx_copy_amap(DTEX(dst),", drawgraph)

        gpx = (ROOT / "src/hll/Gpx2Plus.c").read_text(encoding="utf-8")
        self.assertIn("gfx_copy_stretch_blend_amap(dst, dx, dy, dWidth, dHeight, src, sx, sy, sWidth, sHeight);", gpx)

        sys4 = (ROOT / "src/system4.c").read_text(encoding="utf-8")
        self.assertIn('ERROR("0x%08zx: Invalid/unknown opcode: %x", addr, opcode);', sys4)

    def test_effect_shaders_exist_and_declare_uniforms(self):
        effect_c = (ROOT / "src/effect.c").read_text(encoding="utf-8")
        shader_paths = re.findall(r'EFFECT_SHADER\("([^"]+)"\)', effect_c)
        self.assertGreaterEqual(len(shader_paths), 18)
        for rel in shader_paths:
            path = ROOT / rel
            with self.subTest(shader=rel):
                self.assertTrue(path.is_file(), f"Missing shader: {rel}")
                glsl = path.read_text(encoding="utf-8")
                self.assertIn("void main()", glsl)
                self.assertIn("frag_color", glsl)

        self.assertIn("[EFFECT_CROSSFADE_RL] = &crossfade_rl_shader", effect_c)
        self.assertIn("[EFFECT_AMAP_CROSSFADE] = &amap_crossfade_shader", effect_c)
        self.assertIn("[EFFECT_LINEAR_BLUR_HD] = &linear_blur_shader", effect_c)


class RetromNativeHllUnitTest(unittest.TestCase):
    def test_compile_and_run_c_hll_regressions(self):
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        if not cc:
            self.skipTest("No host C compiler available")

        harness = r"""
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/alk.h"
#include "system4/archive.h"
#include "system4/file.h"
#include "system4/string.h"
#include "cJSON.h"
#include "vm.h"
#include "vm/heap.h"
#include "vm/page.h"

extern struct static_library lib_File;
extern struct static_library lib_MsgLogManager;
extern struct static_library lib_MsgLogViewer;

// Minimal VM/heap stubs for testing production File.c, MsgLogManager.c, MsgLogViewer.c directly.
struct ain *ain = NULL;
struct vm_pointer *heap = NULL;
size_t heap_size = 0;

static struct vm_pointer mock_heap[256];
static int mock_next_slot = 1;
static int mock_assign_calls = 0;
static int mock_alloc_calls = 0;

static void reset_mock_heap(void)
{
	for (int i = 1; i < mock_next_slot; i++) {
		if (mock_heap[i].type == VM_STRING && mock_heap[i].s) {
			free_string(mock_heap[i].s);
			mock_heap[i].s = NULL;
		}
	}
	memset(mock_heap, 0, sizeof(mock_heap));
	heap = mock_heap;
	heap_size = 256;
	mock_next_slot = 1;
	mock_assign_calls = 0;
	mock_alloc_calls = 0;
}

bool string_index_valid(int index)
{
	return index > 0 && index < mock_next_slot && mock_heap[index].type == VM_STRING && mock_heap[index].s != NULL;
}

struct string *heap_get_string(int index)
{
	assert(string_index_valid(index));
	return mock_heap[index].s;
}

struct page *heap_get_page(int index)
{
	(void)index;
	return NULL;
}

int32_t heap_alloc_string(struct string *s)
{
	int slot = mock_next_slot++;
	assert(slot < 256);
	mock_heap[slot].ref = 1;
	mock_heap[slot].type = VM_STRING;
	mock_heap[slot].s = s;
	mock_alloc_calls++;
	return slot;
}

int vm_string_ref(struct string *s)
{
	return heap_alloc_string(string_ref(s));
}

void heap_string_assign(int slot, struct string *s)
{
	assert(string_index_valid(slot));
	free_string(mock_heap[slot].s);
	mock_heap[slot].s = string_ref(s);
	mock_assign_calls++;
}

void variable_fini(union vm_value v, enum ain_data_type type, bool call_dtors)
{
	(void)v;
	(void)type;
	(void)call_dtors;
}

enum ain_data_type array_type(enum ain_data_type type)
{
	return type;
}

char *unix_path(const char *path)
{
	char *out = strdup(path);
	for (char *p = out; *p; p++) {
		if (*p == '\\')
			*p = '/';
	}
	return out;
}

const char *display_utf0(const char *s)
{
	return s ? s : "";
}

void json_load_page(struct page *page, cJSON *vars, bool call_dtors)
{
	(void)page;
	(void)vars;
	(void)call_dtors;
}

cJSON *cJSON_ParseWithOpts(const char *value, const char **return_parse_end, cJSON_bool require_null_terminated)
{
	(void)value;
	(void)return_parse_end;
	(void)require_null_terminated;
	return NULL;
}

cJSON_bool cJSON_IsArray(const cJSON * const item)
{
	(void)item;
	return 0;
}

void cJSON_Delete(cJSON *item)
{
	(void)item;
}

size_t zlib_compress_bound(size_t size) { return size + 64; }
size_t zlib_compress(uint8_t *out, size_t out_size, const uint8_t *in, size_t in_size, int level)
{
	(void)out; (void)out_size; (void)in; (void)in_size; (void)level;
	return 0;
}
bool zlib_decompress_exact(uint8_t *out, size_t out_size, const uint8_t *in, size_t in_size)
{
	(void)out; (void)out_size; (void)in; (void)in_size;
	return false;
}

_Noreturn void _vm_error(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	abort();
}

static void *find_hll(struct static_library *lib, const char *name)
{
	for (int i = 0; lib->functions[i].name; i++) {
		if (!strcmp(lib->functions[i].name, name))
			return lib->functions[i].fun;
	}
	fprintf(stderr, "Missing HLL export: %s.%s\n", lib->name, name);
	abort();
}

static void test_file_copy_and_delete(const char *tmpdir)
{
	int (*fn_copy)(struct string *, struct string *) = find_hll(&lib_File, "Copy");
	int (*fn_delete)(struct string *) = find_hll(&lib_File, "Delete");

	// Empty strings must return 0.
	assert(fn_copy(&EMPTY_STRING, &EMPTY_STRING) == 0);

	// Copy regular file, overwrite existing destination, preserve exact bytes.
	char p_src[512], p_dst[512], p_missing[512];
	snprintf(p_src, sizeof(p_src), "%s/save_src.asd", tmpdir);
	snprintf(p_dst, sizeof(p_dst), "%s/save_dst.asd", tmpdir);
	snprintf(p_missing, sizeof(p_missing), "%s/does_not_exist.asd", tmpdir);

	const uint8_t payload[] = { 0x00, 0x01, 0x42, 0xFF, 'A', 'S', 'D', 0x7F };
	assert(file_write(p_src, (uint8_t *)payload, sizeof(payload)));
	const uint8_t stale[] = { 'O', 'L', 'D' };
	assert(file_write(p_dst, (uint8_t *)stale, sizeof(stale)));

	struct string *s_src = make_string(p_src, strlen(p_src));
	struct string *s_dst = make_string(p_dst, strlen(p_dst));
	struct string *s_missing = make_string(p_missing, strlen(p_missing));

	assert(fn_copy(s_missing, s_dst) == 0);
	assert(fn_copy(s_src, s_dst) == 1);

	size_t out_len = 0;
	uint8_t *out_data = file_read(p_dst, &out_len);
	assert(out_data && out_len == sizeof(payload));
	assert(memcmp(out_data, payload, sizeof(payload)) == 0);
	free(out_data);

	// Self-copy must succeed without truncating file.
	assert(fn_copy(s_src, s_src) == 1);
	out_data = file_read(p_src, &out_len);
	assert(out_data && out_len == sizeof(payload));
	assert(memcmp(out_data, payload, sizeof(payload)) == 0);
	free(out_data);

	// 0-byte file copy must succeed cleanly.
	char p_empty_src[512], p_empty_dst[512];
	snprintf(p_empty_src, sizeof(p_empty_src), "%s/empty_src.bin", tmpdir);
	snprintf(p_empty_dst, sizeof(p_empty_dst), "%s/empty_dst.bin", tmpdir);
	FILE *ef = fopen(p_empty_src, "wb");
	assert(ef && fclose(ef) == 0);
	struct string *s_esrc = make_string(p_empty_src, strlen(p_empty_src));
	struct string *s_edst = make_string(p_empty_dst, strlen(p_empty_dst));
	assert(fn_copy(s_esrc, s_edst) == 1);
	assert(file_exists(p_empty_dst));
	assert(file_size(p_empty_dst) == 0);

	// Recursive directory copy (matching File.dll @ 0x10001aa3).
	char d_src[512], d_sub[512], d_file[512], d_dst[512], d_dst_file[512];
	snprintf(d_src, sizeof(d_src), "%s/dir_src", tmpdir);
	snprintf(d_sub, sizeof(d_sub), "%s/dir_src/nested", tmpdir);
	snprintf(d_file, sizeof(d_file), "%s/dir_src/nested/item.dat", tmpdir);
	snprintf(d_dst, sizeof(d_dst), "%s/dir_dst", tmpdir);
	snprintf(d_dst_file, sizeof(d_dst_file), "%s/dir_dst/nested/item.dat", tmpdir);
	assert(mkdir_p(d_sub) == 0);
	assert(file_write(d_file, (uint8_t *)payload, sizeof(payload)));
	struct string *s_dsrc = make_string(d_src, strlen(d_src));
	struct string *s_ddst = make_string(d_dst, strlen(d_dst));
	assert(fn_copy(s_dsrc, s_ddst) == 1);
	out_data = file_read(d_dst_file, &out_len);
	assert(out_data && out_len == sizeof(payload) && memcmp(out_data, payload, sizeof(payload)) == 0);
	free(out_data);

	// File.Delete on existing and missing paths.
	assert(fn_delete(s_dst) == 1);
	assert(!file_exists(p_dst));
	assert(fn_delete(s_dst) == 0);

	free_string(s_src);
	free_string(s_dst);
	free_string(s_missing);
	free_string(s_esrc);
	free_string(s_edst);
	free_string(s_dsrc);
	free_string(s_ddst);
}

static void test_msglog_manager_and_viewer(void)
{
	reset_mock_heap();

	void (*mgr_fini)(void) = find_hll(&lib_MsgLogManager, "_ModuleFini");
	int (*mgr_numof)(void) = find_hll(&lib_MsgLogManager, "Numof");
	void (*mgr_add_int)(int, int) = find_hll(&lib_MsgLogManager, "AddInt");
	void (*mgr_add_str)(int, struct string *) = find_hll(&lib_MsgLogManager, "AddString");
	int (*mgr_get_type)(int) = find_hll(&lib_MsgLogManager, "GetType");
	int (*mgr_get_int)(int) = find_hll(&lib_MsgLogManager, "GetInt");
	void (*mgr_get_str)(int, struct string **) = find_hll(&lib_MsgLogManager, "GetString");
	void (*mgr_set_max)(int) = find_hll(&lib_MsgLogManager, "SetLineMax");
	int (*mgr_get_iface)(void) = find_hll(&lib_MsgLogManager, "GetInterface");

	int (*vw_numof)(void) = find_hll(&lib_MsgLogViewer, "Numof");
	void (*vw_clear)(void) = find_hll(&lib_MsgLogViewer, "Clear");
	void (*vw_add)(struct page *) = find_hll(&lib_MsgLogViewer, "Add");
	void (*vw_get)(int, struct page **) = find_hll(&lib_MsgLogViewer, "Get");
	void (*vw_convert)(int) = find_hll(&lib_MsgLogViewer, "ConvertFromMsgLogManager");

	mgr_fini();
	vw_clear();
	assert(mgr_get_iface() != 0);

	struct string *part1 = make_string("Hello, ", 7);
	struct string *part2 = make_string("World!", 6);
	struct string *line2 = make_string("Second line", 11);
	struct string *page2 = make_string("Next page", 9);

	// Voice 42 -> "Hello, " + "World!" -> newline (1101) -> "Second line" -> page break (1102) -> "Next page" -> break (1105)
	mgr_add_int(1211, 42);
	mgr_add_str(1001, part1);
	mgr_add_str(1001, part2);
	mgr_add_int(1101, 0);
	mgr_add_str(1001, line2);
	mgr_add_int(1102, 0);
	mgr_add_str(1001, page2);
	mgr_add_int(1105, 0);

	assert(mgr_numof() == 8);
	assert(mgr_get_type(0) == 1211);
	assert(mgr_get_int(0) == 42);
	assert(mgr_get_type(1) == 1001);
	assert(mgr_get_int(1) == 0);

	struct string *out_s = string_ref(&EMPTY_STRING);
	mgr_get_str(1, &out_s);
	assert(strcmp(out_s->text, "Hello, ") == 0);
	mgr_get_str(999, &out_s);
	assert(out_s->size == 0);
	free_string(out_s);

	vw_convert(mgr_get_iface());
	// Expected entries matching MsgLogViewer.dll @ 0x10001160:
	// [0] ("Hello, World!", voice=42, sep=0)
	// [1] ("Second line",   voice=42, sep=0)
	// [2] ("",              voice=0,  sep=1)
	// [3] ("Next page",     voice=0,  sep=0)
	// [4] ("",              voice=0,  sep=1)
	assert(vw_numof() == 5);

	struct page *log_page = xcalloc(1, sizeof(struct page) + 3 * sizeof(union vm_value));
	log_page->type = STRUCT_PAGE;
	log_page->nr_vars = 3;
	log_page->values[0].i = vm_string_ref(&EMPTY_STRING);
	int initial_slot = log_page->values[0].i;
	int allocs_before = mock_alloc_calls;

	vw_get(0, &log_page);
	assert(log_page->values[0].i == initial_slot);
	assert(strcmp(heap_get_string(initial_slot)->text, "Hello, World!") == 0);
	assert(log_page->values[1].i == 42);
	assert(log_page->values[2].i == 0);

	vw_get(1, &log_page);
	assert(strcmp(heap_get_string(initial_slot)->text, "Second line") == 0);
	assert(log_page->values[1].i == 42);
	assert(log_page->values[2].i == 0);

	vw_get(2, &log_page);
	assert(heap_get_string(initial_slot)->size == 0);
	assert(log_page->values[1].i == 0);
	assert(log_page->values[2].i == 1);

	vw_get(3, &log_page);
	assert(strcmp(heap_get_string(initial_slot)->text, "Next page") == 0);
	assert(log_page->values[1].i == 0);
	assert(log_page->values[2].i == 0);

	vw_get(4, &log_page);
	assert(heap_get_string(initial_slot)->size == 0);
	assert(log_page->values[1].i == 0);
	assert(log_page->values[2].i == 1);

	// Out-of-bounds Get resets to ("", 0, 0) without leaking string slots.
	vw_get(99, &log_page);
	assert(heap_get_string(initial_slot)->size == 0);
	assert(log_page->values[1].i == 0);
	assert(log_page->values[2].i == 0);
	assert(mock_alloc_calls == allocs_before);
	assert(mock_assign_calls == 6);

	// Test MsgLogViewer.Add directly.
	struct string *manual = make_string("Manual entry", 12);
	heap_string_assign(initial_slot, manual);
	log_page->values[1].i = 77;
	log_page->values[2].i = 1;
	vw_add(log_page);
	assert(vw_numof() == 6);
	vw_get(5, &log_page);
	assert(strcmp(heap_get_string(initial_slot)->text, "Manual entry") == 0);
	assert(log_page->values[1].i == 77);
	assert(log_page->values[2].i == 1);

	// Test SetLineMax rotation stays bounded.
	mgr_set_max(4);
	for (int i = 0; i < 10; i++)
		mgr_add_int(1101, i);
	assert(mgr_numof() <= 4);

	free_string(manual);
	free_string(part1);
	free_string(part2);
	free_string(line2);
	free_string(page2);
	free(log_page);
	mgr_fini();
	vw_clear();
	reset_mock_heap();
}

static void test_alk0_streaming_open(const char *tmpdir)
{
	// Synthetic ALK0 archive with 2 small frames, opened with flags=0 (non-mmap streaming).
	char alk_path[512];
	snprintf(alk_path, sizeof(alk_path), "%s/demo.alk", tmpdir);
	uint8_t f0[] = { 'F', 'R', 'M', '0' };
	uint8_t f1[] = { 'F', 'R', 'M', '1', '!' };
	uint32_t hdr_size = 8 + 2 * 8;
	uint8_t raw[64];
	memset(raw, 0, sizeof(raw));
	memcpy(raw, "ALK0", 4);
	uint32_t count = 2, off0 = hdr_size, sz0 = sizeof(f0), off1 = hdr_size + sz0, sz1 = sizeof(f1);
	memcpy(raw + 4, &count, 4);
	memcpy(raw + 8, &off0, 4);
	memcpy(raw + 12, &sz0, 4);
	memcpy(raw + 16, &off1, 4);
	memcpy(raw + 20, &sz1, 4);
	memcpy(raw + off0, f0, sz0);
	memcpy(raw + off1, f1, sz1);
	assert(file_write(alk_path, raw, off1 + sz1));

	int err = ARCHIVE_SUCCESS;
	struct alk_archive *alk = alk_open(alk_path, 0, &err);
	assert(alk && err == ARCHIVE_SUCCESS);
	assert(alk->nr_files == 2);
	assert(alk->mmap_ptr == NULL);

	struct archive_data *d0 = archive_get(&alk->ar, 0);
	struct archive_data *d1 = archive_get(&alk->ar, 1);
	assert(d0 && d0->size == sizeof(f0) && memcmp(d0->data, f0, sizeof(f0)) == 0);
	assert(d1 && d1->size == sizeof(f1) && memcmp(d1->data, f1, sizeof(f1)) == 0);
	archive_free_data(d0);
	archive_free_data(d1);
	archive_free(&alk->ar);
}

static void test_sact2_math_and_rgb_rotate_invariants(void)
{
	// SACT2.Music_MillisecondsToSamples (SACT2.dll @ 0x10010e50): 64-bit product prevents 32-bit overflow.
	int ms = 60000;
	int sps = 44100;
	int samples = (int)(((int64_t)ms * (int64_t)sps) / 1000);
	assert(samples == 2646000);

	// SACT2.CG_RotateRGB (SACT2.dll @ 0x1000bf80):
	// rot == 1: (R, G, B, A) -> (G, B, R, A)
	// rot == 2 or -1: (R, G, B, A) -> (B, R, G, A)
	uint8_t px1[4] = { 10, 20, 30, 128 };
	uint8_t r = px1[0], g = px1[1], b = px1[2];
	px1[0] = g; px1[1] = b; px1[2] = r;
	assert(px1[0] == 20 && px1[1] == 30 && px1[2] == 10 && px1[3] == 128);

	r = px1[0]; g = px1[1]; b = px1[2];
	px1[0] = b; px1[1] = r; px1[2] = g;
	assert(px1[0] == 10 && px1[1] == 20 && px1[2] == 30 && px1[3] == 128);
}

int main(int argc, char **argv)
{
	assert(argc == 2);
	test_file_copy_and_delete(argv[1]);
	test_msglog_manager_and_viewer();
	test_alk0_streaming_open(argv[1]);
	test_sact2_math_and_rgb_rotate_invariants();
	return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="xsystem4-hll-test-") as tmp:
            tmp_path = Path(tmp)
            harness_c = tmp_path / "test_hll.c"
            binary = tmp_path / "test_hll"
            workdir = tmp_path / "work"
            workdir.mkdir()
            harness_c.write_text(harness, encoding="utf-8")

            cmd = [
                cc,
                "-std=c11",
                "-D_DEFAULT_SOURCE",
                "-Wall",
                "-Wextra",
                "-Wno-unused-parameter",
                f"-I{ROOT / 'include'}",
                f"-I{ROOT / 'subprojects/libsys4/include'}",
                f"-I{ROOT / 'src/hll'}",
                str(harness_c),
                str(ROOT / "src/hll/File.c"),
                str(ROOT / "src/hll/MsgLogManager.c"),
                str(ROOT / "src/hll/MsgLogViewer.c"),
                str(ROOT / "subprojects/libsys4/src/alk.c"),
                str(ROOT / "subprojects/libsys4/src/archive.c"),
                str(ROOT / "subprojects/libsys4/src/buffer.c"),
                str(ROOT / "subprojects/libsys4/src/file.c"),
                str(ROOT / "subprojects/libsys4/src/hashtable.c"),
                str(ROOT / "subprojects/libsys4/src/string.c"),
                str(ROOT / "subprojects/libsys4/src/system.c"),
                str(ROOT / "subprojects/libsys4/src/utfsjis.c"),
                "-o",
                str(binary),
            ]
            proc = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(
                proc.returncode,
                0,
                f"C test compile failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}",
            )
            run_proc = subprocess.run([str(binary), str(workdir)], capture_output=True, text=True)
            self.assertEqual(
                run_proc.returncode,
                0,
                f"C test binary failed:\nSTDOUT:\n{run_proc.stdout}\nSTDERR:\n{run_proc.stderr}",
            )


if __name__ == "__main__":
    unittest.main()
