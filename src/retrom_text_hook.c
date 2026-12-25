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

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"

#include "retrom_text_hook.h"

const uint32_t retrom_sc_coverage_probe[RETROM_SC_COVERAGE_PROBE_LEN] = {
	0x8FD9u, /* 这 */ 0x4EECu, /* 们 */ 0x8BF4u, /* 说 */ 0x6CA1u, /* 没 */
	0x5BF9u, /* 对 */ 0x8BA9u, /* 让 */ 0x8FD8u, /* 还 */ 0x8FDBu, /* 进 */
	0x7ED9u, /* 给 */ 0x8FC7u, /* 过 */ 0x4F1Au, /* 会 */ 0x6765u, /* 来 */
	0x7740u, /* 着 */ 0x91CCu, /* 里 */ 0x4E48u, /* 么 */ 0x4E3Au, /* 为 */
	0x79CDu, /* 种 */ 0x6837u, /* 样 */ 0x70B9u, /* 点 */ 0x5934u, /* 头 */
	0x9CB7u, /* 鲷 */ 0x908Bu, /* 邋 */ 0x9062u, /* 遢 */ 0x9AA4u, /* 骤 */
};

bool retrom_sc_coverage_probe_check(bool (*has_glyph)(void *ctx, uint32_t codepoint), void *ctx)
{
	if (!has_glyph)
		return false;
	for (size_t i = 0; i < RETROM_SC_COVERAGE_PROBE_LEN; i++) {
		if (!has_glyph(ctx, retrom_sc_coverage_probe[i]))
			return false;
	}
	return true;
}

/* -------------------- Compact Byte-Span Hash Map / Set -------------------- */

struct kv_entry {
	uint64_t hash;
	char *key;
	size_t key_len;
	char *val;
	size_t val_len;
	bool occupied;
	bool ambiguous;
};

struct kv_map {
	struct kv_entry *slots;
	size_t cap;
	size_t len;
};

static uint64_t fnv1a_bytes(const void *data, size_t len)
{
	const uint8_t *p = (const uint8_t *)data;
	uint64_t h = 14695981039346656037ULL;
	for (size_t i = 0; i < len; i++) {
		h ^= (uint64_t)p[i];
		h *= 1099511628211ULL;
	}
	return h ? h : 1ULL;
}

static char *dup_bytes(const char *s, size_t len)
{
	char *out = malloc(len + 1);
	if (!out)
		return NULL;
	if (len > 0)
		memcpy(out, s, len);
	out[len] = '\0';
	return out;
}

static void kv_map_free(struct kv_map *m)
{
	if (!m)
		return;
	if (m->slots) {
		for (size_t i = 0; i < m->cap; i++) {
			if (m->slots[i].occupied) {
				free(m->slots[i].key);
				free(m->slots[i].val);
			}
		}
		free(m->slots);
	}
	m->slots = NULL;
	m->cap = 0;
	m->len = 0;
}

static bool kv_map_grow(struct kv_map *m, size_t min_cap)
{
	size_t new_cap = m->cap ? m->cap * 2 : 64;
	while (new_cap < min_cap) {
		if (new_cap > SIZE_MAX / 2)
			return false;
		new_cap *= 2;
	}
	struct kv_entry *next = calloc(new_cap, sizeof(struct kv_entry));
	if (!next)
		return false;
	size_t mask = new_cap - 1;
	for (size_t i = 0; i < m->cap; i++) {
		if (!m->slots[i].occupied)
			continue;
		size_t idx = (size_t)(m->slots[i].hash & mask);
		while (next[idx].occupied)
			idx = (idx + 1) & mask;
		next[idx] = m->slots[i];
	}
	free(m->slots);
	m->slots = next;
	m->cap = new_cap;
	return true;
}

static bool kv_map_put(struct kv_map *m, const char *key, size_t key_len,
                       const char *val, size_t val_len,
                       bool overwrite, bool mark_ambiguous_on_conflict)
{
	if (m->cap == 0 || (m->len + 1) * 10 >= m->cap * 7) {
		if (!kv_map_grow(m, m->cap ? m->cap * 2 : 64))
			return false;
	}
	uint64_t h = fnv1a_bytes(key, key_len);
	size_t mask = m->cap - 1;
	size_t idx = (size_t)(h & mask);
	while (m->slots[idx].occupied) {
		struct kv_entry *e = &m->slots[idx];
		if (e->hash == h && e->key_len == key_len &&
		    (key_len == 0 || memcmp(e->key, key, key_len) == 0)) {
			if (mark_ambiguous_on_conflict) {
				if (e->val_len != val_len || (val_len > 0 && memcmp(e->val, val, val_len) != 0)) {
					e->ambiguous = true;
				}
				return true;
			}
			if (!overwrite)
				return true;
			char *new_val = val ? dup_bytes(val, val_len) : NULL;
			if (val && !new_val)
				return false;
			free(e->val);
			e->val = new_val;
			e->val_len = val ? val_len : 0;
			return true;
		}
		idx = (idx + 1) & mask;
	}
	char *kcopy = dup_bytes(key, key_len);
	if (!kcopy)
		return false;
	char *vcopy = val ? dup_bytes(val, val_len) : NULL;
	if (val && !vcopy) {
		free(kcopy);
		return false;
	}
	m->slots[idx].hash = h;
	m->slots[idx].key = kcopy;
	m->slots[idx].key_len = key_len;
	m->slots[idx].val = vcopy;
	m->slots[idx].val_len = val ? val_len : 0;
	m->slots[idx].occupied = true;
	m->slots[idx].ambiguous = false;
	m->len++;
	return true;
}

static const struct kv_entry *kv_map_get(const struct kv_map *m, const char *key, size_t key_len)
{
	if (!m || m->len == 0 || m->cap == 0)
		return NULL;
	uint64_t h = fnv1a_bytes(key, key_len);
	size_t mask = m->cap - 1;
	size_t idx = (size_t)(h & mask);
	while (m->slots[idx].occupied) {
		const struct kv_entry *e = &m->slots[idx];
		if (e->hash == h && e->key_len == key_len &&
		    (key_len == 0 || memcmp(e->key, key, key_len) == 0)) {
			return e->ambiguous ? NULL : e;
		}
		idx = (idx + 1) & mask;
	}
	return NULL;
}

static bool kv_set_contains(const struct kv_map *m, const char *key, size_t key_len)
{
	return kv_map_get(m, key, key_len) != NULL;
}

static void kv_set_add(struct kv_map *m, const char *key, size_t key_len)
{
	if (!key || key_len == 0)
		return;
	/* Cap dynamic translated_outputs tracking to prevent unbounded growth in long sessions. */
	if (m->len >= 500000)
		return;
	(void)kv_map_put(m, key, key_len, NULL, 0, false, false);
}

/* -------------------- UTF-8 Validation & Normalization -------------------- */

static bool is_valid_utf8(const uint8_t *s, size_t len)
{
	size_t i = 0;
	while (i < len) {
		uint8_t b0 = s[i];
		if (b0 < 0x80) {
			i++;
		} else if ((b0 & 0xE0) == 0xC0) {
			if (i + 1 >= len)
				return false;
			uint8_t b1 = s[i + 1];
			if ((b1 & 0xC0) != 0x80)
				return false;
			uint32_t cp = ((uint32_t)(b0 & 0x1F) << 6) | (uint32_t)(b1 & 0x3F);
			if (cp < 0x80)
				return false;
			i += 2;
		} else if ((b0 & 0xF0) == 0xE0) {
			if (i + 2 >= len)
				return false;
			uint8_t b1 = s[i + 1], b2 = s[i + 2];
			if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80)
				return false;
			uint32_t cp = ((uint32_t)(b0 & 0x0F) << 12) |
			              ((uint32_t)(b1 & 0x3F) << 6) |
			              (uint32_t)(b2 & 0x3F);
			if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))
				return false;
			i += 3;
		} else if ((b0 & 0xF8) == 0xF0) {
			if (i + 3 >= len)
				return false;
			uint8_t b1 = s[i + 1], b2 = s[i + 2], b3 = s[i + 3];
			if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80 || (b3 & 0xC0) != 0x80)
				return false;
			uint32_t cp = ((uint32_t)(b0 & 0x07) << 18) |
			              ((uint32_t)(b1 & 0x3F) << 12) |
			              ((uint32_t)(b2 & 0x3F) << 6) |
			              (uint32_t)(b3 & 0x3F);
			if (cp < 0x10000 || cp > 0x10FFFF)
				return false;
			i += 4;
		} else {
			return false;
		}
	}
	return true;
}

static size_t decode_utf8_one(const char *s, size_t max_len, uint32_t *out_cp)
{
	if (!s || max_len == 0) {
		*out_cp = 0;
		return 0;
	}
	const uint8_t *p = (const uint8_t *)s;
	uint8_t b0 = p[0];
	if (b0 < 0x80) {
		*out_cp = b0;
		return 1;
	}
	if ((b0 & 0xE0) == 0xC0 && max_len >= 2 && (p[1] & 0xC0) == 0x80) {
		uint32_t cp = ((uint32_t)(b0 & 0x1F) << 6) | (uint32_t)(p[1] & 0x3F);
		if (cp >= 0x80) {
			*out_cp = cp;
			return 2;
		}
	} else if ((b0 & 0xF0) == 0xE0 && max_len >= 3 &&
	           (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
		uint32_t cp = ((uint32_t)(b0 & 0x0F) << 12) |
		              ((uint32_t)(p[1] & 0x3F) << 6) |
		              (uint32_t)(p[2] & 0x3F);
		if (cp >= 0x800 && !(cp >= 0xD800 && cp <= 0xDFFF)) {
			*out_cp = cp;
			return 3;
		}
	} else if ((b0 & 0xF8) == 0xF0 && max_len >= 4 &&
	           (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) {
		uint32_t cp = ((uint32_t)(b0 & 0x07) << 18) |
		              ((uint32_t)(p[1] & 0x3F) << 12) |
		              ((uint32_t)(p[2] & 0x3F) << 6) |
		              (uint32_t)(p[3] & 0x3F);
		if (cp >= 0x10000 && cp <= 0x10FFFF) {
			*out_cp = cp;
			return 4;
		}
	}
	*out_cp = 0xFFFDu;
	return 1;
}

size_t retrom_encode_utf8_codepoint(uint32_t cp, char out[4])
{
	if (cp <= 0x7Fu) {
		out[0] = (char)cp;
		return 1;
	}
	if (cp <= 0x7FFu) {
		out[0] = (char)(0xC0u | (cp >> 6));
		out[1] = (char)(0x80u | (cp & 0x3Fu));
		return 2;
	}
	if (cp <= 0xFFFFu) {
		if (cp >= 0xD800u && cp <= 0xDFFFu)
			cp = 0xFFFDu;
		out[0] = (char)(0xE0u | (cp >> 12));
		out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
		out[2] = (char)(0x80u | (cp & 0x3Fu));
		return 3;
	}
	if (cp <= 0x10FFFFu) {
		out[0] = (char)(0xF0u | (cp >> 18));
		out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
		out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
		out[3] = (char)(0x80u | (cp & 0x3Fu));
		return 4;
	}
	out[0] = (char)0xEF;
	out[1] = (char)0xBF;
	out[2] = (char)0xBD;
	return 3;
}

static bool is_trim_ws_at(const char *s, size_t len, size_t pos, size_t *step_out)
{
	unsigned char c = (unsigned char)s[pos];
	if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
		*step_out = 1;
		return true;
	}
	/* Fullwidth ideographic space U+3000 = E3 80 80 */
	if (pos + 3 <= len && c == 0xE3 && (unsigned char)s[pos + 1] == 0x80 &&
	    (unsigned char)s[pos + 2] == 0x80) {
		*step_out = 3;
		return true;
	}
	return false;
}

static char *normalize_utf8_key(const char *s, size_t len, size_t *out_len,
                                size_t *lead_bytes, size_t *trail_bytes)
{
	/* Find leading whitespace span */
	size_t start = 0;
	while (start < len) {
		size_t step = 0;
		if (!is_trim_ws_at(s, len, start, &step))
			break;
		start += step;
	}
	/* Find trailing whitespace span */
	size_t end = len;
	while (end > start) {
		unsigned char c = (unsigned char)s[end - 1];
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
			end--;
			continue;
		}
		if (end >= start + 3 &&
		    (unsigned char)s[end - 3] == 0xE3 &&
		    (unsigned char)s[end - 2] == 0x80 &&
		    (unsigned char)s[end - 1] == 0x80) {
			end -= 3;
			continue;
		}
		break;
	}
	if (lead_bytes)
		*lead_bytes = start;
	if (trail_bytes)
		*trail_bytes = len - end;

	/* Normalize CRLF / CR to LF in [start, end) */
	char *out = malloc((end - start) + 1);
	if (!out)
		return NULL;
	size_t dst = 0;
	for (size_t i = start; i < end; i++) {
		if (s[i] == '\r') {
			if (i + 1 < end && s[i + 1] == '\n')
				i++;
			out[dst++] = '\n';
		} else {
			out[dst++] = s[i];
		}
	}
	out[dst] = '\0';
	if (out_len)
		*out_len = dst;
	return out;
}

/* -------------------- Global Text Hook Table State -------------------- */

struct text_hook_state {
	bool active;
	bool font_priority;
	struct kv_map speakers;
	struct kv_map speakers_norm;
	struct kv_map by_id;
	struct kv_map by_id_suffix;
	struct kv_map by_text;
	struct kv_map by_text_norm;
	struct kv_map translated_outputs;

	/* Per-AIN lazy translation caches (never mutate ain->messages / ain->strings in place) */
	struct ain *cached_ain;
	struct string **msg_cache;
	uint8_t *msg_cache_state; /* 0=unprobed, 1=untranslated, 2=translated */
	int msg_cache_len;
	struct string **str_cache;
	uint8_t *str_cache_state;
	int str_cache_len;
};

static struct text_hook_state g_hook = {0};

static void reset_ain_caches(void)
{
	if (g_hook.msg_cache) {
		for (int i = 0; i < g_hook.msg_cache_len; i++) {
			if (g_hook.msg_cache[i])
				free_string(g_hook.msg_cache[i]);
		}
		free(g_hook.msg_cache);
	}
	free(g_hook.msg_cache_state);
	if (g_hook.str_cache) {
		for (int i = 0; i < g_hook.str_cache_len; i++) {
			if (g_hook.str_cache[i])
				free_string(g_hook.str_cache[i]);
		}
		free(g_hook.str_cache);
	}
	free(g_hook.str_cache_state);
	g_hook.cached_ain = NULL;
	g_hook.msg_cache = NULL;
	g_hook.msg_cache_state = NULL;
	g_hook.msg_cache_len = 0;
	g_hook.str_cache = NULL;
	g_hook.str_cache_state = NULL;
	g_hook.str_cache_len = 0;
}

static void ensure_ain_caches(struct ain *a)
{
	if (g_hook.cached_ain == a)
		return;
	reset_ain_caches();
	if (!a)
		return;
	g_hook.cached_ain = a;
	if (a->nr_messages > 0) {
		g_hook.msg_cache = calloc((size_t)a->nr_messages, sizeof(struct string *));
		g_hook.msg_cache_state = calloc((size_t)a->nr_messages, 1);
		g_hook.msg_cache_len = a->nr_messages;
	}
	if (a->nr_strings > 0) {
		g_hook.str_cache = calloc((size_t)a->nr_strings, sizeof(struct string *));
		g_hook.str_cache_state = calloc((size_t)a->nr_strings, 1);
		g_hook.str_cache_len = a->nr_strings;
	}
}

void retrom_text_hook_clear(void)
{
	reset_ain_caches();
	kv_map_free(&g_hook.speakers);
	kv_map_free(&g_hook.speakers_norm);
	kv_map_free(&g_hook.by_id);
	kv_map_free(&g_hook.by_id_suffix);
	kv_map_free(&g_hook.by_text);
	kv_map_free(&g_hook.by_text_norm);
	kv_map_free(&g_hook.translated_outputs);
	g_hook.active = false;
	g_hook.font_priority = false;
}

static uint32_t read_le32(const uint8_t *p)
{
	return (uint32_t)p[0] |
	       ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) |
	       ((uint32_t)p[3] << 24);
}

static void record_translated_output(struct text_hook_state *st, const char *val, size_t val_len)
{
	if (!val || val_len == 0)
		return;
	kv_set_add(&st->translated_outputs, val, val_len);
	size_t norm_len = 0;
	char *norm = normalize_utf8_key(val, val_len, &norm_len, NULL, NULL);
	if (norm) {
		if (norm_len > 0)
			kv_set_add(&st->translated_outputs, norm, norm_len);
		free(norm);
	}
}

static bool parse_section(const uint8_t *data, size_t size, size_t *pos,
                          struct kv_map *exact_map,
                          struct kv_map *norm_map,
                          struct kv_map *suffix_map,
                          struct text_hook_state *st)
{
	if (*pos > size || size - *pos < 4)
		return false;
	uint32_t count = read_le32(data + *pos);
	*pos += 4;
	if (count > RETROM_TEXT_HOOK_MAX_SECTION_ENTRIES)
		return false;

	for (uint32_t i = 0; i < count; i++) {
		if (size - *pos < 4)
			return false;
		uint32_t key_len = read_le32(data + *pos);
		*pos += 4;
		if (key_len > RETROM_TEXT_HOOK_MAX_STRING_BYTES || size - *pos < (size_t)key_len + 4)
			return false;
		const uint8_t *key_ptr = data + *pos;
		*pos += key_len;

		uint32_t val_len = read_le32(data + *pos);
		*pos += 4;
		if (val_len > RETROM_TEXT_HOOK_MAX_STRING_BYTES || size - *pos < val_len)
			return false;
		const uint8_t *val_ptr = data + *pos;
		*pos += val_len;

		if (!is_valid_utf8(key_ptr, key_len) || !is_valid_utf8(val_ptr, val_len))
			return false;

		if (!kv_map_put(exact_map, (const char *)key_ptr, key_len,
		                (const char *)val_ptr, val_len, true, false)) {
			return false;
		}
		if (norm_map) {
			size_t nlen = 0;
			char *nkey = normalize_utf8_key((const char *)key_ptr, key_len, &nlen, NULL, NULL);
			if (!nkey)
				return false;
			if (nlen > 0) {
				if (!kv_map_put(norm_map, nkey, nlen,
				                (const char *)val_ptr, val_len, false, false)) {
					free(nkey);
					return false;
				}
			}
			free(nkey);
		}
		if (suffix_map) {
			const uint8_t *nul = memchr(key_ptr, 0, key_len);
			if (nul) {
				size_t off = (size_t)(nul - key_ptr) + 1;
				if (off < key_len) {
					if (!kv_map_put(suffix_map,
					                (const char *)(key_ptr + off), key_len - off,
					                (const char *)val_ptr, val_len, false, true)) {
						return false;
					}
				}
			}
		}
		record_translated_output(st, (const char *)val_ptr, val_len);
	}
	return true;
}

bool retrom_text_hook_load(const uint8_t *data, size_t size)
{
	if (!data || size < 28 || size > RETROM_TEXT_HOOK_MAX_PAYLOAD_BYTES)
		return false;
	if (memcmp(data, RETROM_TEXT_HOOK_MAGIC, 8) != 0)
		return false;
	uint32_t version = read_le32(data + 8);
	if (version != RETROM_TEXT_HOOK_VERSION)
		return false;
	uint32_t flags = read_le32(data + 12);

	struct text_hook_state next = {0};
	next.active = true;
	next.font_priority = (flags & RETROM_TEXT_HOOK_FLAG_FONT_PRIORITY) != 0;

	size_t pos = 16;
	if (!parse_section(data, size, &pos, &next.speakers, &next.speakers_norm, NULL, &next) ||
	    !parse_section(data, size, &pos, &next.by_id, NULL, &next.by_id_suffix, &next) ||
	    !parse_section(data, size, &pos, &next.by_text, &next.by_text_norm, NULL, &next) ||
	    pos != size) {
		kv_map_free(&next.speakers);
		kv_map_free(&next.speakers_norm);
		kv_map_free(&next.by_id);
		kv_map_free(&next.by_id_suffix);
		kv_map_free(&next.by_text);
		kv_map_free(&next.by_text_norm);
		kv_map_free(&next.translated_outputs);
		return false;
	}

	retrom_text_hook_clear();
	g_hook = next;
	return true;
}

bool retrom_text_hook_load_file(const char *path)
{
	if (!path || !*path)
		return false;
	FILE *fp = fopen(path, "rb");
	if (!fp)
		return false;
	if (fseek(fp, 0, SEEK_END) != 0) {
		fclose(fp);
		return false;
	}
	long fsize = ftell(fp);
	if (fsize < 28 || (unsigned long)fsize > RETROM_TEXT_HOOK_MAX_PAYLOAD_BYTES) {
		fclose(fp);
		return false;
	}
	if (fseek(fp, 0, SEEK_SET) != 0) {
		fclose(fp);
		return false;
	}
	uint8_t *buf = malloc((size_t)fsize);
	if (!buf) {
		fclose(fp);
		return false;
	}
	size_t nread = fread(buf, 1, (size_t)fsize, fp);
	fclose(fp);
	if (nread != (size_t)fsize) {
		free(buf);
		return false;
	}
	bool ok = retrom_text_hook_load(buf, (size_t)fsize);
	free(buf);
	return ok;
}

bool retrom_text_hook_is_active(void) { return g_hook.active; }
bool retrom_text_hook_font_priority(void) { return g_hook.active && g_hook.font_priority; }
bool retrom_text_hook_has_text_mappings(void)
{
	return g_hook.active && (g_hook.speakers.len > 0 || g_hook.by_id.len > 0 || g_hook.by_text.len > 0);
}
size_t retrom_text_hook_speaker_count(void) { return g_hook.speakers.len; }
size_t retrom_text_hook_by_id_count(void) { return g_hook.by_id.len; }
size_t retrom_text_hook_by_text_count(void) { return g_hook.by_text.len; }

bool retrom_text_hook_is_translated_output(const char *utf8, size_t len)
{
	if (!g_hook.active || !utf8 || len == 0)
		return false;
	if (kv_set_contains(&g_hook.translated_outputs, utf8, len))
		return true;
	size_t nlen = 0;
	char *norm = normalize_utf8_key(utf8, len, &nlen, NULL, NULL);
	if (!norm)
		return false;
	bool found = nlen > 0 && kv_set_contains(&g_hook.translated_outputs, norm, nlen);
	free(norm);
	return found;
}

bool retrom_text_hook_resolve_by_id(const char *id, size_t len, char **out_utf8, size_t *out_len)
{
	if (!g_hook.active || !id || len == 0)
		return false;
	const struct kv_entry *e = kv_map_get(&g_hook.by_id, id, len);
	if (!e)
		e = kv_map_get(&g_hook.by_id_suffix, id, len);
	if (!e || !e->val || e->val_len == 0)
		return false;
	char *copy = dup_bytes(e->val, e->val_len);
	if (!copy)
		return false;
	*out_utf8 = copy;
	if (out_len)
		*out_len = e->val_len;
	return true;
}

static bool copy_with_outer_ws(const char *orig, size_t lead, size_t trail_off, size_t trail,
                               const char *inner, size_t inner_len,
                               char **out_utf8, size_t *out_len)
{
	size_t total = lead + inner_len + trail;
	char *buf = malloc(total + 1);
	if (!buf)
		return false;
	if (lead > 0)
		memcpy(buf, orig, lead);
	if (inner_len > 0)
		memcpy(buf + lead, inner, inner_len);
	if (trail > 0)
		memcpy(buf + lead + inner_len, orig + trail_off, trail);
	buf[total] = '\0';
	*out_utf8 = buf;
	if (out_len)
		*out_len = total;
	return true;
}

bool retrom_text_hook_resolve_text(const char *utf8, size_t len, char **out_utf8, size_t *out_len)
{
	if (!g_hook.active || !utf8 || len == 0 || g_hook.by_text.len == 0)
		return false;
	const struct kv_entry *e = kv_map_get(&g_hook.by_text, utf8, len);
	if (e && e->val && e->val_len > 0) {
		char *copy = dup_bytes(e->val, e->val_len);
		if (!copy)
			return false;
		*out_utf8 = copy;
		if (out_len)
			*out_len = e->val_len;
		return true;
	}
	size_t nlen = 0, lead = 0, trail = 0;
	char *norm = normalize_utf8_key(utf8, len, &nlen, &lead, &trail);
	if (!norm)
		return false;
	if (nlen == 0) {
		free(norm);
		return false;
	}
	e = kv_map_get(&g_hook.by_text_norm, norm, nlen);
	free(norm);
	if (!e || !e->val || e->val_len == 0)
		return false;
	/* Only preserve outer whitespace if the translated value does not already duplicate it. */
	size_t vlead = 0, vtrail = 0;
	char *vnorm = normalize_utf8_key(e->val, e->val_len, NULL, &vlead, &vtrail);
	free(vnorm);
	size_t use_lead = vlead == 0 ? lead : 0;
	size_t use_trail = vtrail == 0 ? trail : 0;
	return copy_with_outer_ws(utf8, use_lead, len - trail, use_trail,
	                          e->val, e->val_len, out_utf8, out_len);
}

static bool lookup_speaker_raw(const char *utf8, size_t len, char **out_utf8, size_t *out_len)
{
	const struct kv_entry *e = kv_map_get(&g_hook.speakers, utf8, len);
	if (e && e->val && e->val_len > 0) {
		char *copy = dup_bytes(e->val, e->val_len);
		if (!copy)
			return false;
		*out_utf8 = copy;
		if (out_len)
			*out_len = e->val_len;
		return true;
	}
	size_t nlen = 0, lead = 0, trail = 0;
	char *norm = normalize_utf8_key(utf8, len, &nlen, &lead, &trail);
	if (!norm)
		return false;
	if (nlen == 0) {
		free(norm);
		return false;
	}
	e = kv_map_get(&g_hook.speakers_norm, norm, nlen);
	free(norm);
	if (!e || !e->val || e->val_len == 0)
		return false;
	return copy_with_outer_ws(utf8, lead, len - trail, trail,
	                          e->val, e->val_len, out_utf8, out_len);
}

/* UTF-8 for '【' (U+3010) and '】' (U+3011) */
static const char kOpenLenticular[3] = { (char)0xE3, (char)0x80, (char)0x90 };
static const char kCloseLenticular[3] = { (char)0xE3, (char)0x80, (char)0x91 };

bool retrom_text_hook_resolve_speaker(const char *utf8, size_t len, char **out_utf8, size_t *out_len)
{
	if (!g_hook.active || !utf8 || len == 0 || g_hook.speakers.len == 0)
		return false;
	if (lookup_speaker_raw(utf8, len, out_utf8, out_len))
		return true;

	/* Check bracketed 【speaker】 */
	size_t nlen = 0, lead = 0, trail = 0;
	char *norm = normalize_utf8_key(utf8, len, &nlen, &lead, &trail);
	if (!norm)
		return false;
	bool ok = false;
	if (nlen > 6 &&
	    memcmp(norm, kOpenLenticular, 3) == 0 &&
	    memcmp(norm + nlen - 3, kCloseLenticular, 3) == 0) {
		const char *inner = norm + 3;
		size_t inner_len = nlen - 6;
		char *mapped = NULL;
		size_t mapped_len = 0;
		if (lookup_speaker_raw(inner, inner_len, &mapped, &mapped_len)) {
			size_t wrapped_len = 3 + mapped_len + 3;
			char *wrapped = malloc(wrapped_len + 1);
			if (wrapped) {
				memcpy(wrapped, kOpenLenticular, 3);
				memcpy(wrapped + 3, mapped, mapped_len);
				memcpy(wrapped + 3 + mapped_len, kCloseLenticular, 3);
				wrapped[wrapped_len] = '\0';
				ok = copy_with_outer_ws(utf8, lead, len - trail, trail,
				                        wrapped, wrapped_len, out_utf8, out_len);
				free(wrapped);
			}
			free(mapped);
		}
	}
	free(norm);
	return ok;
}

static bool translate_segment(const char *utf8, size_t len, bool allow_speaker,
                              char **out_utf8, size_t *out_len)
{
	if (retrom_text_hook_resolve_text(utf8, len, out_utf8, out_len))
		return true;
	if (allow_speaker && retrom_text_hook_resolve_speaker(utf8, len, out_utf8, out_len))
		return true;

	/* Leading 【speaker】body composite split */
	if (len > 6 && memcmp(utf8, kOpenLenticular, 3) == 0) {
		const char *close = NULL;
		for (size_t i = 3; i + 3 <= len; i++) {
			if (memcmp(utf8 + i, kCloseLenticular, 3) == 0) {
				close = utf8 + i;
				break;
			}
		}
		if (close && (size_t)(close - (utf8 + 3)) > 0) {
			size_t name_len = (size_t)(close - (utf8 + 3));
			const char *body = close + 3;
			size_t body_len = len - (size_t)(body - utf8);
			if (body_len > 0) {
				char *tr_name = NULL;
				size_t tr_name_len = 0;
				bool name_hit = retrom_text_hook_resolve_speaker(utf8 + 3, name_len, &tr_name, &tr_name_len);
				if (!name_hit)
					name_hit = retrom_text_hook_resolve_text(utf8 + 3, name_len, &tr_name, &tr_name_len);
				char *tr_body = NULL;
				size_t tr_body_len = 0;
				bool body_hit = retrom_text_hook_resolve_text(body, body_len, &tr_body, &tr_body_len);
				if (name_hit || body_hit) {
					const char *fn = name_hit ? tr_name : (utf8 + 3);
					size_t fn_len = name_hit ? tr_name_len : name_len;
					const char *fb = body_hit ? tr_body : body;
					size_t fb_len = body_hit ? tr_body_len : body_len;
					size_t total = 3 + fn_len + 3 + fb_len;
					char *buf = malloc(total + 1);
					if (buf) {
						memcpy(buf, kOpenLenticular, 3);
						memcpy(buf + 3, fn, fn_len);
						memcpy(buf + 3 + fn_len, kCloseLenticular, 3);
						memcpy(buf + 6 + fn_len, fb, fb_len);
						buf[total] = '\0';
						*out_utf8 = buf;
						if (out_len)
							*out_len = total;
						free(tr_name);
						free(tr_body);
						return true;
					}
				}
				free(tr_name);
				free(tr_body);
			}
		}
	}

	/* Outer <...> / </...> Gpx2Plus & vmDrawMsg tag preservation */
	size_t prefix_end = 0;
	while (prefix_end < len && utf8[prefix_end] == '<') {
		const char *gt = memchr(utf8 + prefix_end, '>', len - prefix_end);
		if (!gt)
			break;
		size_t tag_len = (size_t)(gt - (utf8 + prefix_end)) + 1;
		if (tag_len < 3 || tag_len > 32)
			break;
		prefix_end += tag_len;
	}
	size_t suffix_start = len;
	while (suffix_start > prefix_end && utf8[suffix_start - 1] == '>') {
		size_t search = suffix_start - 1;
		size_t limit = suffix_start > 32 ? suffix_start - 32 : prefix_end;
		bool found_lt = false;
		while (search > limit) {
			search--;
			if (utf8[search] == '<') {
				found_lt = true;
				break;
			}
		}
		if (!found_lt || suffix_start - search < 3)
			break;
		suffix_start = search;
	}
	if ((prefix_end > 0 || suffix_start < len) && suffix_start > prefix_end) {
		char *inner_tr = NULL;
		size_t inner_len = 0;
		if (retrom_text_hook_resolve_text(utf8 + prefix_end, suffix_start - prefix_end,
		                                  &inner_tr, &inner_len)) {
			size_t suffix_len = len - suffix_start;
			size_t total = prefix_end + inner_len + suffix_len;
			char *buf = malloc(total + 1);
			if (buf) {
				if (prefix_end > 0)
					memcpy(buf, utf8, prefix_end);
				memcpy(buf + prefix_end, inner_tr, inner_len);
				if (suffix_len > 0)
					memcpy(buf + prefix_end + inner_len, utf8 + suffix_start, suffix_len);
				buf[total] = '\0';
				*out_utf8 = buf;
				if (out_len)
					*out_len = total;
				free(inner_tr);
				return true;
			}
			free(inner_tr);
		}
	}
	return false;
}

bool retrom_text_hook_translate_utf8(const char *utf8, size_t len,
                                     int32_t msg_no, bool allow_speaker,
                                     char **out_utf8, size_t *out_len)
{
	if (!g_hook.active || !utf8 || len == 0)
		return false;
	if (memchr(utf8, RETROM_UTF8_SO, len) != NULL)
		return false;
	if (retrom_text_hook_is_translated_output(utf8, len))
		return false;

	char *result = NULL;
	size_t result_len = 0;

	/* 1. Try by_id when msg_no is supplied */
	if (msg_no >= 0 && g_hook.by_id.len > 0) {
		char idbuf[64];
		int n = snprintf(idbuf, sizeof(idbuf), "msg:%d", msg_no);
		if (n > 0 && retrom_text_hook_resolve_by_id(idbuf, (size_t)n, &result, &result_len))
			goto matched;
		n = snprintf(idbuf, sizeof(idbuf), "%d", msg_no);
		if (n > 0 && retrom_text_hook_resolve_by_id(idbuf, (size_t)n, &result, &result_len))
			goto matched;
	}

	/* 2. Full segment lookup (exact, normalized, speaker, 【speaker】body, <tag>...</tag>) */
	if (translate_segment(utf8, len, allow_speaker, &result, &result_len))
		goto matched;

	/* 3. Multi-line '\n' fallback */
	if (memchr(utf8, '\n', len) != NULL) {
		size_t cap = len * 2 + 32;
		char *acc = malloc(cap);
		if (!acc)
			return false;
		size_t acc_len = 0;
		bool any_hit = false;
		size_t pos = 0;
		while (pos <= len) {
			const char *nl = (pos < len) ? memchr(utf8 + pos, '\n', len - pos) : NULL;
			size_t seg_len = nl ? (size_t)(nl - (utf8 + pos)) : (len - pos);
			const char *piece = utf8 + pos;
			size_t piece_len = seg_len;
			char *tr = NULL;
			size_t tr_len = 0;
			if (seg_len > 0 && translate_segment(utf8 + pos, seg_len, allow_speaker, &tr, &tr_len)) {
				piece = tr;
				piece_len = tr_len;
				any_hit = true;
			}
			size_t need = acc_len + piece_len + (nl ? 1 : 0) + 1;
			if (need > cap) {
				while (cap < need)
					cap *= 2;
				char *grown = realloc(acc, cap);
				if (!grown) {
					free(tr);
					free(acc);
					return false;
				}
				acc = grown;
			}
			if (piece_len > 0) {
				memcpy(acc + acc_len, piece, piece_len);
				acc_len += piece_len;
			}
			free(tr);
			if (nl) {
				acc[acc_len++] = '\n';
				pos = (size_t)(nl - utf8) + 1;
			} else {
				break;
			}
		}
		if (any_hit) {
			acc[acc_len] = '\0';
			result = acc;
			result_len = acc_len;
			goto matched;
		}
		free(acc);
	}
	return false;

matched:
	if (result_len == len && memcmp(result, utf8, len) == 0) {
		free(result);
		return false;
	}
	record_translated_output(&g_hook, result, result_len);
	*out_utf8 = result;
	if (out_len)
		*out_len = result_len;
	return true;
}

/* -------------------- Inline UTF-8 Framing & VM String Ops -------------------- */

bool retrom_codepoint_is_half_width(uint32_t code)
{
	if (code < 128u)
		return true;
	if (0xBFu <= code && code <= 0xFFu && code != 0xD7u && code != 0xF7u)
		return true;
	if (0xFF61u <= code && code <= 0xFF9Fu)
		return true;
	return false;
}

size_t retrom_encode_vm_char(int32_t vm_char, char *dst, size_t dst_cap)
{
	if (!dst || dst_cap == 0)
		return 0;
	uint32_t u = (uint32_t)vm_char;
	if ((u & RETROM_UNICODE_CHAR_TAG) != 0) {
		uint32_t cp = u & RETROM_UNICODE_CHAR_MASK;
		if (cp < 0x80u) {
			if (dst_cap < 2) {
				dst[0] = '\0';
				return 0;
			}
			dst[0] = (char)cp;
			dst[1] = '\0';
			return 1;
		}
		char ubuf[4];
		size_t ulen = retrom_encode_utf8_codepoint(cp, ubuf);
		if (dst_cap < ulen + 3) {
			dst[0] = '\0';
			return 0;
		}
		dst[0] = RETROM_UTF8_SO;
		memcpy(dst + 1, ubuf, ulen);
		dst[1 + ulen] = RETROM_UTF8_SI;
		dst[2 + ulen] = '\0';
		return ulen + 2;
	}
	uint8_t b0 = (uint8_t)(u & 0xFFu);
	if (SJIS_2BYTE(b0)) {
		uint8_t b1 = (uint8_t)((u >> 8) & 0xFFu);
		if (dst_cap < 3 || b1 == 0) {
			dst[0] = '\0';
			return 0;
		}
		dst[0] = (char)b0;
		dst[1] = (char)b1;
		dst[2] = '\0';
		return 2;
	}
	if (dst_cap < 2) {
		dst[0] = '\0';
		return 0;
	}
	dst[0] = (char)b0;
	dst[1] = '\0';
	return b0 ? 1 : 0;
}

char *retrom_frame_utf8_for_vm(const char *utf8, size_t len, size_t *out_len)
{
	if (!utf8)
		return dup_bytes("", 0);
	/* Worst case: every non-ASCII byte could be surrounded, so 3*len + 4 is ample. */
	size_t cap = len * 2 + 8;
	char *out = malloc(cap);
	if (!out)
		return NULL;
	size_t dst = 0;
	bool in_frame = false;

	for (size_t i = 0; i < len;) {
		unsigned char c = (unsigned char)utf8[i];
		if (c == (unsigned char)RETROM_UTF8_SO || c == (unsigned char)RETROM_UTF8_SI) {
			i++;
			continue;
		}
		if (dst + 8 >= cap) {
			cap *= 2;
			char *grown = realloc(out, cap);
			if (!grown) {
				free(out);
				return NULL;
			}
			out = grown;
		}
		if (c < 0x80u) {
			if (in_frame) {
				out[dst++] = RETROM_UTF8_SI;
				in_frame = false;
			}
			out[dst++] = (char)c;
			i++;
		} else {
			uint32_t cp = 0;
			size_t step = decode_utf8_one(utf8 + i, len - i, &cp);
			if (step == 0)
				break;
			if (!in_frame) {
				out[dst++] = RETROM_UTF8_SO;
				in_frame = true;
			}
			char ubuf[4];
			size_t ulen = retrom_encode_utf8_codepoint(cp, ubuf);
			memcpy(out + dst, ubuf, ulen);
			dst += ulen;
			i += step;
		}
	}
	if (in_frame)
		out[dst++] = RETROM_UTF8_SI;
	out[dst] = '\0';
	if (out_len)
		*out_len = dst;
	return out;
}

const char *retrom_text_next_char(const char *p, bool *in_utf8,
                                  uint32_t *out_codepoint,
                                  int32_t *out_vm_char,
                                  bool *out_is_utf8)
{
	bool utf_mode = in_utf8 ? *in_utf8 : false;
	while (p && *p) {
		if (*p == RETROM_UTF8_SO) {
			utf_mode = true;
			p++;
			continue;
		}
		if (*p == RETROM_UTF8_SI) {
			utf_mode = false;
			p++;
			continue;
		}
		break;
	}
	if (!p || !*p) {
		if (in_utf8)
			*in_utf8 = utf_mode;
		if (out_codepoint)
			*out_codepoint = 0;
		if (out_vm_char)
			*out_vm_char = 0;
		if (out_is_utf8)
			*out_is_utf8 = false;
		return p;
	}

	if (utf_mode) {
		size_t avail = 0;
		while (avail < 4 && p[avail] && p[avail] != RETROM_UTF8_SI && p[avail] != RETROM_UTF8_SO)
			avail++;
		uint32_t cp = 0;
		size_t step = decode_utf8_one(p, avail, &cp);
		p += step;
		while (*p == RETROM_UTF8_SI) {
			utf_mode = false;
			p++;
		}
		if (in_utf8)
			*in_utf8 = utf_mode;
		if (out_codepoint)
			*out_codepoint = cp;
		if (out_vm_char)
			*out_vm_char = (cp < 0x80u) ? (int32_t)cp : (int32_t)(RETROM_UNICODE_CHAR_TAG | cp);
		if (out_is_utf8)
			*out_is_utf8 = true;
		return p;
	}

	/* Legacy SJIS / GBK mode */
	const uint8_t *u = (const uint8_t *)p;
	int unicode = 0;
	const char *next = sjis_char2unicode(p, &unicode);
	int32_t vm_char;
	if (SJIS_2BYTE(u[0]) && u[1] != 0) {
		vm_char = (int32_t)((uint32_t)u[0] | ((uint32_t)u[1] << 8));
		/* Ensure pointer step matches SJIS_2BYTE (guards invalid trail byte truncation). */
		if (next == p + 1)
			vm_char = (int32_t)u[0];
	} else {
		vm_char = (int32_t)u[0];
	}
	if (in_utf8)
		*in_utf8 = false;
	if (out_codepoint)
		*out_codepoint = (uint32_t)unicode;
	if (out_vm_char)
		*out_vm_char = vm_char;
	if (out_is_utf8)
		*out_is_utf8 = false;
	return next;
}

const char *retrom_extract_char(const char *src, bool *in_utf8, char *dst, size_t dst_cap)
{
	if (!dst || dst_cap == 0)
		return src;
	dst[0] = '\0';
	if (!src || !*src)
		return src;

	uint32_t cp = 0;
	int32_t vm_char = 0;
	bool is_utf8 = false;
	const char *next = retrom_text_next_char(src, in_utf8, &cp, &vm_char, &is_utf8);
	if (vm_char == 0 && cp == 0)
		return next;
	retrom_encode_vm_char(vm_char, dst, dst_cap);
	return next;
}

char *retrom_decode_vm_string_to_utf8(const char *src, size_t len, size_t *out_len)
{
	if (!src) {
		if (out_len)
			*out_len = 0;
		return dup_bytes("", 0);
	}
	if (len == 0)
		len = strlen(src);
	/* Fast path: no inline UTF-8 framing -> direct sjis2utf */
	if (memchr(src, RETROM_UTF8_SO, len) == NULL && memchr(src, RETROM_UTF8_SI, len) == NULL) {
		char *u = sjis2utf(src, len);
		if (out_len)
			*out_len = strlen(u);
		return u;
	}

	size_t cap = len * 3 + 8;
	char *out = malloc(cap);
	if (!out)
		return NULL;
	size_t dst = 0;
	bool in_utf8 = false;
	const char *p = src;
	const char *end = src + len;

	/* Make a NUL-terminated view if len < strlen(src) */
	char *tmp_copy = NULL;
	if (src[len] != '\0') {
		tmp_copy = dup_bytes(src, len);
		if (!tmp_copy) {
			free(out);
			return NULL;
		}
		p = tmp_copy;
		end = tmp_copy + len;
	}

	while (p < end && *p) {
		uint32_t cp = 0;
		const char *next = retrom_text_next_char(p, &in_utf8, &cp, NULL, NULL);
		if (next == p)
			break;
		p = next;
		if (cp == 0)
			break;
		if (dst + 6 >= cap) {
			cap *= 2;
			char *grown = realloc(out, cap);
			if (!grown) {
				free(tmp_copy);
				free(out);
				return NULL;
			}
			out = grown;
		}
		char ubuf[4];
		size_t ulen = retrom_encode_utf8_codepoint(cp, ubuf);
		memcpy(out + dst, ubuf, ulen);
		dst += ulen;
	}
	free(tmp_copy);
	out[dst] = '\0';
	if (out_len)
		*out_len = dst;
	return out;
}

int retrom_str_count_char(const char *s)
{
	if (!s || !*s)
		return 0;
	if (!strchr(s, RETROM_UTF8_SO))
		return sjis_count_char(s);
	int count = 0;
	bool in_utf8 = false;
	const char *p = s;
	while (*p) {
		uint32_t cp = 0;
		const char *next = retrom_text_next_char(p, &in_utf8, &cp, NULL, NULL);
		if (next == p)
			break;
		p = next;
		if (cp != 0)
			count++;
	}
	return count;
}

int retrom_cstr_display_bytes(const char *s)
{
	if (!s || !*s)
		return 0;
	if (!strchr(s, RETROM_UTF8_SO))
		return (int)strlen(s);
	int bytes = 0;
	bool in_utf8 = false;
	const char *p = s;
	while (*p) {
		uint32_t cp = 0;
		const char *next = retrom_text_next_char(p, &in_utf8, &cp, NULL, NULL);
		if (next == p)
			break;
		p = next;
		if (cp != 0)
			bytes += retrom_codepoint_is_half_width(cp) ? 1 : 2;
	}
	return bytes;
}

int retrom_str_display_bytes(const struct string *s)
{
	if (!s || s->size == 0)
		return 0;
	if (!memchr(s->text, RETROM_UTF8_SO, s->size))
		return s->size;
	return retrom_cstr_display_bytes(s->text);
}

struct vm_str_builder {
	char *buf;
	size_t len;
	size_t cap;
	bool in_frame;
};

static void builder_init(struct vm_str_builder *b, size_t initial_cap)
{
	b->cap = initial_cap < 16 ? 16 : initial_cap;
	b->buf = xmalloc(b->cap);
	b->len = 0;
	b->in_frame = false;
}

static void builder_reserve(struct vm_str_builder *b, size_t extra)
{
	if (b->len + extra + 4 <= b->cap)
		return;
	while (b->len + extra + 4 > b->cap)
		b->cap *= 2;
	b->buf = xrealloc(b->buf, b->cap);
}

static void builder_push_vm_char(struct vm_str_builder *b, int32_t vm_char)
{
	uint32_t u = (uint32_t)vm_char;
	if ((u & RETROM_UNICODE_CHAR_TAG) != 0) {
		uint32_t cp = u & RETROM_UNICODE_CHAR_MASK;
		if (cp < 0x80u) {
			builder_reserve(b, 2);
			if (b->in_frame) {
				b->buf[b->len++] = RETROM_UTF8_SI;
				b->in_frame = false;
			}
			b->buf[b->len++] = (char)cp;
			return;
		}
		builder_reserve(b, 6);
		if (!b->in_frame) {
			b->buf[b->len++] = RETROM_UTF8_SO;
			b->in_frame = true;
		}
		char ubuf[4];
		size_t ulen = retrom_encode_utf8_codepoint(cp, ubuf);
		memcpy(b->buf + b->len, ubuf, ulen);
		b->len += ulen;
		return;
	}

	builder_reserve(b, 4);
	if (b->in_frame) {
		b->buf[b->len++] = RETROM_UTF8_SI;
		b->in_frame = false;
	}
	uint8_t b0 = (uint8_t)(u & 0xFFu);
	if (SJIS_2BYTE(b0)) {
		uint8_t b1 = (uint8_t)((u >> 8) & 0xFFu);
		b->buf[b->len++] = (char)b0;
		if (b1)
			b->buf[b->len++] = (char)b1;
	} else if (b0) {
		b->buf[b->len++] = (char)b0;
	}
}

static struct string *builder_finish(struct vm_str_builder *b)
{
	if (b->in_frame) {
		builder_reserve(b, 1);
		b->buf[b->len++] = RETROM_UTF8_SI;
		b->in_frame = false;
	}
	struct string *s = make_string(b->buf, b->len);
	free(b->buf);
	b->buf = NULL;
	b->len = 0;
	b->cap = 0;
	return s;
}

struct string *retrom_string_copy(const struct string *s, int index, int len)
{
	if (!s || s->size == 0)
		return make_string("", 0);
	if (!memchr(s->text, RETROM_UTF8_SO, s->size))
		return string_copy(s, index, len);

	if (index < 0)
		index = 0;
	if (len <= 0)
		return make_string("", 0);

	struct vm_str_builder b;
	builder_init(&b, 32);
	bool in_utf8 = false;
	const char *p = s->text;
	int cur = 0;
	int emitted = 0;
	while (*p && emitted < len) {
		uint32_t cp = 0;
		int32_t vm_char = 0;
		const char *next = retrom_text_next_char(p, &in_utf8, &cp, &vm_char, NULL);
		if (next == p)
			break;
		p = next;
		if (cp == 0)
			break;
		if (cur >= index) {
			builder_push_vm_char(&b, vm_char);
			emitted++;
		}
		cur++;
	}
	return builder_finish(&b);
}

static uint32_t *decode_to_codepoints(const char *s, size_t *out_count)
{
	size_t cap = 32;
	size_t n = 0;
	uint32_t *arr = xmalloc(cap * sizeof(uint32_t));
	bool in_utf8 = false;
	const char *p = s;
	while (p && *p) {
		uint32_t cp = 0;
		const char *next = retrom_text_next_char(p, &in_utf8, &cp, NULL, NULL);
		if (next == p)
			break;
		p = next;
		if (cp == 0)
			break;
		if (n >= cap) {
			cap *= 2;
			arr = xrealloc(arr, cap * sizeof(uint32_t));
		}
		arr[n++] = cp;
	}
	*out_count = n;
	return arr;
}

int retrom_string_find(const struct string *haystack, const struct string *needle)
{
	if (!haystack || !needle)
		return -1;
	if (!memchr(haystack->text, RETROM_UTF8_SO, haystack->size) &&
	    !memchr(needle->text, RETROM_UTF8_SO, needle->size)) {
		return string_find(haystack, needle);
	}
	size_t h_len = 0, n_len = 0;
	uint32_t *h_cps = decode_to_codepoints(haystack->text, &h_len);
	uint32_t *n_cps = decode_to_codepoints(needle->text, &n_len);
	int result = -1;
	if (n_len == 0) {
		result = 0;
	} else if (n_len <= h_len) {
		for (size_t i = 0; i <= h_len - n_len; i++) {
			if (memcmp(h_cps + i, n_cps, n_len * sizeof(uint32_t)) == 0) {
				result = (int)i;
				break;
			}
		}
	}
	free(h_cps);
	free(n_cps);
	return result;
}

int retrom_string_get_char(const struct string *str, int index)
{
	if (!str)
		return 0;
	if (!memchr(str->text, RETROM_UTF8_SO, str->size))
		return string_get_char(str, index);
	if (index < 0 || index > str->size)
		ERROR("String index out of bounds");
	bool in_utf8 = false;
	const char *p = str->text;
	int cur = 0;
	while (*p) {
		uint32_t cp = 0;
		int32_t vm_char = 0;
		const char *next = retrom_text_next_char(p, &in_utf8, &cp, &vm_char, NULL);
		if (next == p)
			break;
		p = next;
		if (cp == 0)
			break;
		if (cur == index)
			return vm_char;
		cur++;
	}
	return 0;
}

void retrom_string_push_back(struct string **str, int c)
{
	uint32_t u = (uint32_t)c;
	if ((u & RETROM_UNICODE_CHAR_TAG) == 0) {
		string_push_back(str, c);
		return;
	}
	uint32_t cp = u & RETROM_UNICODE_CHAR_MASK;
	if (cp < 0x80u) {
		string_push_back(str, (int)cp);
		return;
	}
	char ubuf[4];
	size_t ulen = retrom_encode_utf8_codepoint(cp, ubuf);
	/* If existing string ends with RETROM_UTF8_SI, merge cleanly into the open frame. */
	if ((*str)->size > 0 && (*str)->text[(*str)->size - 1] == RETROM_UTF8_SI) {
		size_t old_size = (*str)->size;
		*str = string_realloc(*str, (unsigned int)(old_size + ulen));
		memcpy((*str)->text + old_size - 1, ubuf, ulen);
		(*str)->text[old_size - 1 + ulen] = RETROM_UTF8_SI;
		return;
	}
	char framed[8];
	framed[0] = RETROM_UTF8_SO;
	memcpy(framed + 1, ubuf, ulen);
	framed[1 + ulen] = RETROM_UTF8_SI;
	string_append_cstr(str, framed, ulen + 2);
}

void retrom_string_set_char(struct string **str, int index, unsigned int c)
{
	if (!str || !*str)
		return;
	if (!memchr((*str)->text, RETROM_UTF8_SO, (*str)->size) &&
	    (c & RETROM_UNICODE_CHAR_TAG) == 0) {
		string_set_char(str, index, c);
		return;
	}
	if (index < 0 || index >= (*str)->size)
		ERROR("String index out of bounds");

	struct vm_str_builder b;
	builder_init(&b, (size_t)(*str)->size + 8);
	bool in_utf8 = false;
	const char *p = (*str)->text;
	int cur = 0;
	bool found = false;
	while (*p) {
		uint32_t cp = 0;
		int32_t vm_char = 0;
		const char *next = retrom_text_next_char(p, &in_utf8, &cp, &vm_char, NULL);
		if (next == p)
			break;
		p = next;
		if (cp == 0)
			break;
		if (cur == index) {
			found = true;
			if (c == 0)
				break; /* truncate */
			builder_push_vm_char(&b, (int32_t)c);
		} else {
			builder_push_vm_char(&b, vm_char);
		}
		cur++;
	}
	if (!found) {
		free(b.buf);
		return;
	}
	struct string *rebuilt = builder_finish(&b);
	free_string(*str);
	*str = rebuilt;
}

void retrom_string_pop_back(struct string **str)
{
	if (!str || !*str || (*str)->size == 0)
		return;
	if (!memchr((*str)->text, RETROM_UTF8_SO, (*str)->size)) {
		string_pop_back(str);
		return;
	}
	int total = retrom_str_count_char((*str)->text);
	if (total <= 1) {
		struct string *empty = make_string("", 0);
		free_string(*str);
		*str = empty;
		return;
	}
	struct string *rebuilt = retrom_string_copy(*str, 0, total - 1);
	free_string(*str);
	*str = rebuilt;
}

void retrom_string_erase(struct string **str, int index)
{
	if (!str || !*str || (*str)->size == 0)
		return;
	if (!memchr((*str)->text, RETROM_UTF8_SO, (*str)->size)) {
		string_erase(str, index);
		return;
	}
	if (index < 0)
		index = 0;
	if (index >= (*str)->size)
		return;

	struct vm_str_builder b;
	builder_init(&b, (size_t)(*str)->size);
	bool in_utf8 = false;
	const char *p = (*str)->text;
	int cur = 0;
	bool erased = false;
	while (*p) {
		uint32_t cp = 0;
		int32_t vm_char = 0;
		const char *next = retrom_text_next_char(p, &in_utf8, &cp, &vm_char, NULL);
		if (next == p)
			break;
		p = next;
		if (cp == 0)
			break;
		if (cur == index) {
			erased = true;
		} else {
			builder_push_vm_char(&b, vm_char);
		}
		cur++;
	}
	if (!erased) {
		free(b.buf);
		return;
	}
	struct string *rebuilt = builder_finish(&b);
	free_string(*str);
	*str = rebuilt;
}

/* -------------------- AIN & Render-Time Hook Entrypoints -------------------- */

static bool ends_with_ci(const char *s, size_t len, const char *suffix)
{
	size_t slen = strlen(suffix);
	if (len < slen)
		return false;
	for (size_t i = 0; i < slen; i++) {
		if (tolower((unsigned char)s[len - slen + i]) != tolower((unsigned char)suffix[i]))
			return false;
	}
	return true;
}

static bool is_protected_ain_string(struct ain *a, const char *raw, size_t raw_len, const char *utf8, size_t utf8_len)
{
	if (!raw || raw_len == 0)
		return true;
	/* Never rewrite font family names */
	if (strcmp(utf8, "ＭＳ ゴシック") == 0 || strcmp(utf8, "ＭＳ 明朝") == 0 ||
	    strcmp(utf8, "MS Gothic") == 0 || strcmp(utf8, "MS Mincho") == 0) {
		return true;
	}
	/* Never rewrite asset / system filenames or paths */
	if (memchr(raw, '\\', raw_len) != NULL || memchr(raw, '/', raw_len) != NULL)
		return true;
	static const char *const kProtectedExts[] = {
		".ain", ".ald", ".afa", ".alk", ".aar", ".dat", ".dll", ".inc",
		".ini", ".qnt", ".pms", ".png", ".jpg", ".bmp", ".ajp", ".dcf",
		".ogg", ".wav", ".bgi", ".wai", ".ex", ".fnl", ".ttf", ".otf",
		".ttc", ".asd", ".rsm", ".mpg", ".swf", ".flat", ".tx",
	};
	for (size_t i = 0; i < sizeof(kProtectedExts) / sizeof(kProtectedExts[0]); i++) {
		if (ends_with_ci(utf8, utf8_len, kProtectedExts[i]))
			return true;
	}
	/* Never rewrite strings that match AIN function names, scenario labels, or struct names */
	if (a) {
		if (a->_func_ht && ht_get(a->_func_ht, raw, NULL) != NULL)
			return true;
		if (a->_struct_ht && ht_get(a->_struct_ht, raw, (void *)-1) != (void *)-1)
			return true;
		for (int i = 0; i < a->nr_scenario_labels; i++) {
			if (a->scenario_labels[i].name && strcmp(a->scenario_labels[i].name, raw) == 0)
				return true;
		}
	}
	return false;
}

struct string *retrom_text_hook_get_message(struct ain *a, int msg_no)
{
	if (!a || msg_no < 0 || msg_no >= a->nr_messages || !a->messages[msg_no])
		return string_ref(&EMPTY_STRING);
	struct string *orig = a->messages[msg_no];
	if (!retrom_text_hook_has_text_mappings() || orig->size == 0)
		return string_ref(orig);

	ensure_ain_caches(a);
	if (g_hook.msg_cache_state && msg_no < g_hook.msg_cache_len) {
		if (g_hook.msg_cache_state[msg_no] == 2 && g_hook.msg_cache[msg_no])
			return string_ref(g_hook.msg_cache[msg_no]);
		if (g_hook.msg_cache_state[msg_no] == 1)
			return string_ref(orig);
	}

	size_t utf_len = 0;
	char *utf = retrom_decode_vm_string_to_utf8(orig->text, (size_t)orig->size, &utf_len);
	char *tr = NULL;
	size_t tr_len = 0;
	bool hit = utf && retrom_text_hook_translate_utf8(utf, utf_len, msg_no, true, &tr, &tr_len);
	free(utf);

	if (!hit) {
		if (g_hook.msg_cache_state && msg_no < g_hook.msg_cache_len)
			g_hook.msg_cache_state[msg_no] = 1;
		return string_ref(orig);
	}

	size_t framed_len = 0;
	char *framed = retrom_frame_utf8_for_vm(tr, tr_len, &framed_len);
	free(tr);
	if (!framed)
		return string_ref(orig);

	struct string *out = make_string(framed, framed_len);
	out->cow = 1;
	free(framed);

	if (g_hook.msg_cache && msg_no < g_hook.msg_cache_len) {
		g_hook.msg_cache[msg_no] = string_ref(out);
		g_hook.msg_cache_state[msg_no] = 2;
	}
	return out;
}

struct string *retrom_text_hook_get_string_borrowed(struct ain *a, int str_no)
{
	if (!a || str_no < 0 || str_no >= a->nr_strings || !a->strings[str_no])
		return &EMPTY_STRING;
	struct string *orig = a->strings[str_no];
	if (!retrom_text_hook_has_text_mappings() || orig->size == 0)
		return orig;

	ensure_ain_caches(a);
	if (g_hook.str_cache_state && str_no < g_hook.str_cache_len) {
		if (g_hook.str_cache_state[str_no] == 2 && g_hook.str_cache[str_no])
			return g_hook.str_cache[str_no];
		if (g_hook.str_cache_state[str_no] == 1)
			return orig;
	}

	size_t utf_len = 0;
	char *utf = retrom_decode_vm_string_to_utf8(orig->text, (size_t)orig->size, &utf_len);
	if (!utf || is_protected_ain_string(a, orig->text, (size_t)orig->size, utf, utf_len)) {
		free(utf);
		if (g_hook.str_cache_state && str_no < g_hook.str_cache_len)
			g_hook.str_cache_state[str_no] = 1;
		return orig;
	}

	char *tr = NULL;
	size_t tr_len = 0;
	bool hit = false;
	if (g_hook.by_id.len > 0) {
		char idbuf[64];
		int n = snprintf(idbuf, sizeof(idbuf), "str:%d", str_no);
		if (n > 0 && retrom_text_hook_resolve_by_id(idbuf, (size_t)n, &tr, &tr_len)) {
			if (tr_len != utf_len || memcmp(tr, utf, utf_len) != 0) {
				record_translated_output(&g_hook, tr, tr_len);
				hit = true;
			} else {
				free(tr);
				tr = NULL;
			}
		}
	}
	if (!hit) {
		hit = retrom_text_hook_translate_utf8(utf, utf_len, -1, true, &tr, &tr_len);
	}
	free(utf);

	if (!hit) {
		if (g_hook.str_cache_state && str_no < g_hook.str_cache_len)
			g_hook.str_cache_state[str_no] = 1;
		return orig;
	}

	size_t framed_len = 0;
	char *framed = retrom_frame_utf8_for_vm(tr, tr_len, &framed_len);
	free(tr);
	if (!framed)
		return orig;

	struct string *out = make_string(framed, framed_len);
	out->cow = 1;
	free(framed);

	if (g_hook.str_cache && str_no < g_hook.str_cache_len) {
		g_hook.str_cache[str_no] = out;
		g_hook.str_cache_state[str_no] = 2;
		return out;
	}
	/* Cache unavailable (should not happen when a->nr_strings > 0) */
	free_string(out);
	return orig;
}

struct string *retrom_text_hook_get_string(struct ain *a, int str_no)
{
	return string_ref(retrom_text_hook_get_string_borrowed(a, str_no));
}

const char *retrom_text_hook_translate_render_cstr(const char *raw, char **owned_out)
{
	*owned_out = NULL;
	if (!raw || !*raw || !retrom_text_hook_has_text_mappings())
		return raw;
	/* Already contains inline UTF-8 framing -> never re-translate */
	if (strchr(raw, RETROM_UTF8_SO) != NULL)
		return raw;
	/* Skip single-byte ASCII characters (typewriter/punctuation slices) */
	if (raw[1] == '\0' && (unsigned char)raw[0] < 0x80u)
		return raw;

	size_t utf_len = 0;
	char *utf = retrom_decode_vm_string_to_utf8(raw, strlen(raw), &utf_len);
	if (!utf)
		return raw;
	char *tr = NULL;
	size_t tr_len = 0;
	bool hit = retrom_text_hook_translate_utf8(utf, utf_len, -1, true, &tr, &tr_len);
	free(utf);
	if (!hit)
		return raw;

	size_t framed_len = 0;
	char *framed = retrom_frame_utf8_for_vm(tr, tr_len, &framed_len);
	free(tr);
	if (!framed)
		return raw;
	*owned_out = framed;
	return framed;
}

struct string *retrom_text_hook_translate_render_string(struct string *s)
{
	if (!s || s->size == 0 || !retrom_text_hook_has_text_mappings())
		return s ? string_ref(s) : string_ref(&EMPTY_STRING);
	char *owned = NULL;
	const char *res = retrom_text_hook_translate_render_cstr(s->text, &owned);
	if (!owned)
		return string_ref(s);
	struct string *out = make_string(res, strlen(res));
	free(owned);
	return out;
}
