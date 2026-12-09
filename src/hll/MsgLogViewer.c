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

#include <stdbool.h>
#include <stdlib.h>
#include "vm.h"
#include "vm/heap.h"
#include "vm/page.h"
#include "system4/string.h"
#include "hll.h"
#include "MsgLogManager.h"

struct log_data {
	struct string *text;
	int voice;
	int separator;
};

static size_t log_viewer_size = 0;
static size_t log_viewer_i = 0;
static struct log_data *log_viewer = NULL;

static int MsgLogViewer_Numof(void)
{
	return log_viewer_i;
}

static void MsgLogViewer_Clear(void)
{
	for (size_t i = 0; i < log_viewer_i; i++) {
		free_string(log_viewer[i].text);
	}
	free(log_viewer);
	log_viewer = NULL;
	log_viewer_size = 0;
	log_viewer_i = 0;
}

static void log_viewer_alloc(void)
{
	if (log_viewer_i < log_viewer_size)
		return;
	if (!log_viewer_size)
		log_viewer_size = 128;
	log_viewer = xrealloc(log_viewer, sizeof(struct log_data) * log_viewer_size * 2);
	log_viewer_size *= 2;
}

static void log_viewer_push(struct string *s, int voice, int separator)
{
	log_viewer_alloc();
	log_viewer[log_viewer_i++] = (struct log_data) {
		.text = string_ref(s),
		.voice = voice,
		.separator = separator
	};
}

static void MsgLogViewer_Add(struct page *log)
{
	if (!log || log->nr_vars < 3)
		return;
	struct string *text = string_index_valid(log->values[0].i)
		? heap_get_string(log->values[0].i)
		: &EMPTY_STRING;
	log_viewer_push(text, log->values[1].i, log->values[2].i);
}

static void set_log_page(struct page *log, struct string *text, int voice, int separator)
{
	if (!log || log->nr_vars < 3)
		return;
	if (string_index_valid(log->values[0].i)) {
		heap_string_assign(log->values[0].i, text);
	} else {
		log->values[0].i = vm_string_ref(text);
	}
	log->values[1].i = voice;
	log->values[2].i = separator;
}

static void MsgLogViewer_Get(int index, struct page **log)
{
	if (!log || !*log)
		return;
	if (index < 0 || (size_t)index >= log_viewer_i) {
		set_log_page(*log, &EMPTY_STRING, 0, 0);
		return;
	}

	set_log_page(*log, log_viewer[index].text, log_viewer[index].voice, log_viewer[index].separator);
}

static void MsgLogViewer_ConvertFromMsgLogManager(possibly_unused int msg_log_manager)
{
	int log_size = MsgLogManager_Numof();
	MsgLogViewer_Clear();

	struct string *cur_text = string_ref(&EMPTY_STRING);
	int cur_voice = 0;
	bool has_text = false;

	for (int i = 0; i < log_size; i++) {
		switch (msg_log[i].type) {
		case 1001:
			if (msg_log[i].data_type == MSG_LOG_STRING && msg_log[i].s) {
				string_append(&cur_text, msg_log[i].s);
				has_text = true;
			}
			break;
		case 1101:
			log_viewer_push(cur_text, cur_voice, 0);
			free_string(cur_text);
			cur_text = string_ref(&EMPTY_STRING);
			break;
		case 1102:
		case 1105:
			if (has_text) {
				log_viewer_push(cur_text, cur_voice, 0);
				log_viewer_push(&EMPTY_STRING, 0, 1);
				has_text = false;
			}
			cur_voice = 0;
			free_string(cur_text);
			cur_text = string_ref(&EMPTY_STRING);
			break;
		case 1211:
			if (msg_log[i].data_type == MSG_LOG_INT)
				cur_voice = msg_log[i].i;
			break;
		default:
			break;
		}
	}

	free_string(cur_text);
}

HLL_LIBRARY(MsgLogViewer,
	    HLL_EXPORT(_ModuleFini, MsgLogViewer_Clear),
	    HLL_EXPORT(Numof, MsgLogViewer_Numof),
	    HLL_EXPORT(Clear, MsgLogViewer_Clear),
	    HLL_EXPORT(Add, MsgLogViewer_Add),
	    HLL_EXPORT(Get, MsgLogViewer_Get),
	    HLL_EXPORT(ConvertFromMsgLogManager, MsgLogViewer_ConvertFromMsgLogManager));
