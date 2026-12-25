/* Copyright (C) 2026 Retrom Project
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

#ifndef XSYSTEM4_RETROM_TEXT_HOOK_H
#define XSYSTEM4_RETROM_TEXT_HOOK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ain;
struct string;

/* RTXTTHK1 binary table constants (must match retrom-runtime/src/translation/text-hook.ts) */
#define RETROM_TEXT_HOOK_MAGIC "RTXTTHK1"
#define RETROM_TEXT_HOOK_VERSION 1u
#define RETROM_TEXT_HOOK_FLAG_FONT_PRIORITY (1u << 0)
#define RETROM_TEXT_HOOK_MAX_PAYLOAD_BYTES (64u * 1024u * 1024u)
#define RETROM_TEXT_HOOK_MAX_SECTION_ENTRIES 2000000u
#define RETROM_TEXT_HOOK_MAX_STRING_BYTES 1048576u

/* Inline ISO-2022 Shift-Out / Shift-In markers framing UTF-8 spans inside System 4 strings. */
#define RETROM_UTF8_SO '\x0E'
#define RETROM_UTF8_SI '\x0F'

/* Tagged Unicode scalar value returned by C_REF / accepted by C_ASSIGN, S_PUSHBACK2, NewFont, iarray. */
#define RETROM_UNICODE_CHAR_TAG 0x01000000u
#define RETROM_UNICODE_CHAR_MASK 0x001FFFFFu

/* Canonical 24-character Simplified Chinese coverage probe. */
#define RETROM_SC_COVERAGE_PROBE_LEN 24u
extern const uint32_t retrom_sc_coverage_probe[RETROM_SC_COVERAGE_PROBE_LEN];

bool retrom_sc_coverage_probe_check(bool (*has_glyph)(void *ctx, uint32_t codepoint), void *ctx);

/* Text hook table lifecycle */
bool retrom_text_hook_load(const uint8_t *data, size_t size);
bool retrom_text_hook_load_file(const char *path);
void retrom_text_hook_clear(void);

bool retrom_text_hook_is_active(void);
bool retrom_text_hook_font_priority(void);
bool retrom_text_hook_has_text_mappings(void);
size_t retrom_text_hook_speaker_count(void);
size_t retrom_text_hook_by_id_count(void);
size_t retrom_text_hook_by_text_count(void);

/* Direct UTF-8 lookup API (caller frees *out_utf8 when true is returned) */
bool retrom_text_hook_resolve_text(const char *utf8, size_t len, char **out_utf8, size_t *out_len);
bool retrom_text_hook_resolve_speaker(const char *utf8, size_t len, char **out_utf8, size_t *out_len);
bool retrom_text_hook_resolve_by_id(const char *id, size_t len, char **out_utf8, size_t *out_len);
bool retrom_text_hook_is_translated_output(const char *utf8, size_t len);
bool retrom_text_hook_translate_utf8(const char *utf8, size_t len,
                                     int32_t msg_no, bool allow_speaker,
                                     char **out_utf8, size_t *out_len);

/* Inline UTF-8 framing & System 4 VM string utilities */
bool retrom_codepoint_is_half_width(uint32_t codepoint);
size_t retrom_encode_utf8_codepoint(uint32_t codepoint, char out[4]);
size_t retrom_encode_vm_char(int32_t vm_char, char *dst, size_t dst_cap);

char *retrom_frame_utf8_for_vm(const char *utf8, size_t len, size_t *out_len);
char *retrom_decode_vm_string_to_utf8(const char *src, size_t len, size_t *out_len);

const char *retrom_text_next_char(const char *p, bool *in_utf8,
                                  uint32_t *out_codepoint,
                                  int32_t *out_vm_char,
                                  bool *out_is_utf8);
const char *retrom_extract_char(const char *src, bool *in_utf8, char *dst, size_t dst_cap);

int retrom_str_count_char(const char *s);
int retrom_cstr_display_bytes(const char *s);
int retrom_str_display_bytes(const struct string *s);
struct string *retrom_string_copy(const struct string *s, int index, int len);
int retrom_string_find(const struct string *haystack, const struct string *needle);
int retrom_string_get_char(const struct string *str, int index);
void retrom_string_set_char(struct string **str, int index, unsigned int c);
void retrom_string_push_back(struct string **str, int c);
void retrom_string_pop_back(struct string **str);
void retrom_string_erase(struct string **str, int index);

/* VM / AIN & render-time translation entrypoints */
struct string *retrom_text_hook_get_message(struct ain *ain_obj, int msg_no);
struct string *retrom_text_hook_get_string(struct ain *ain_obj, int str_no);
struct string *retrom_text_hook_get_string_borrowed(struct ain *ain_obj, int str_no);
const char *retrom_text_hook_translate_render_cstr(const char *raw, char **owned_out);
struct string *retrom_text_hook_translate_render_string(struct string *s);

#ifdef __cplusplus
}
#endif

#endif /* XSYSTEM4_RETROM_TEXT_HOOK_H */
