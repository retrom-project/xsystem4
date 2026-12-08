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

#include <stdlib.h>
#include <string.h>
#include "system4.h"
#include "system4/string.h"
#include "hll.h"
#include "MsgLogManager.h"

static size_t msg_log_size = 0;
static size_t msg_log_i = 0;
static size_t msg_log_max = 2048;
struct msg_log_entry *msg_log = NULL;

static void msg_log_clear(void)
{
	for (size_t i = 0; i < msg_log_i; i++) {
		if (msg_log[i].data_type == MSG_LOG_STRING)
			free_string(msg_log[i].s);
	}
	free(msg_log);
	msg_log = NULL;
	msg_log_size = 0;
	msg_log_i = 0;
}

static void msg_log_alloc(void)
{
	if (msg_log_i >= msg_log_max && msg_log_max > 0) {
		size_t keep = msg_log_max / 2;
		if (keep == 0)
			keep = 1;
		size_t drop = msg_log_i - keep + 1;
		if (drop > msg_log_i)
			drop = msg_log_i;
		for (size_t i = 0; i < drop; i++) {
			if (msg_log[i].data_type == MSG_LOG_STRING)
				free_string(msg_log[i].s);
		}
		size_t remain = msg_log_i - drop;
		if (remain > 0)
			memmove(msg_log, msg_log + drop, sizeof(struct msg_log_entry) * remain);
		msg_log_i = remain;
		return;
	}
	if (msg_log_i < msg_log_size)
		return;
	if (!msg_log_size)
		msg_log_size = 1;

	msg_log = xrealloc(msg_log, sizeof(struct msg_log_entry) * msg_log_size * 2);
	msg_log_size *= 2;
}

int MsgLogManager_Numof(void)
{
	return msg_log_i;
}

static void MsgLogManager_AddInt(int type, int value)
{
	msg_log_alloc();
	msg_log[msg_log_i++] = (struct msg_log_entry) {
		.data_type = MSG_LOG_INT,
		.type = type,
		.i = value
	};
}

static void MsgLogManager_AddString(int type, struct string *str)
{
	msg_log_alloc();
	msg_log[msg_log_i++] = (struct msg_log_entry) {
		.data_type = MSG_LOG_STRING,
		.type = type,
		.s = string_ref(str)
	};
}

static int MsgLogManager_GetType(int index)
{
	if (index < 0 || (size_t)index >= msg_log_i)
		return 0;
	return msg_log[index].type;
}

static int MsgLogManager_GetInt(int index)
{
	if (index < 0 || (size_t)index >= msg_log_i)
		return 0;
	if (msg_log[index].data_type != MSG_LOG_INT)
		return 0;
	return msg_log[index].i;
}

static void MsgLogManager_GetString(int index, struct string **str)
{
	struct string *src = &EMPTY_STRING;
	if (index >= 0 && (size_t)index < msg_log_i && msg_log[index].data_type == MSG_LOG_STRING)
		src = msg_log[index].s;
	if (*str)
		free_string(*str);
	*str = string_ref(src);
}

HLL_WARN_UNIMPLEMENTED(0, int,  MsgLogManager, Save, struct string *filename);
HLL_WARN_UNIMPLEMENTED(0, int,  MsgLogManager, Load, struct string *filename);

static void MsgLogManager_SetLineMax(int line_max)
{
	if (line_max > 0)
		msg_log_max = (size_t)line_max;
}

static int MsgLogManager_GetInterface(void)
{
	return 1;
}

static void MsgLogManager_ModuleFini(void)
{
	msg_log_clear();
	msg_log_max = 2048;
}

HLL_LIBRARY(MsgLogManager,
	    HLL_EXPORT(_ModuleFini, MsgLogManager_ModuleFini),
	    HLL_EXPORT(Numof, MsgLogManager_Numof),
	    HLL_EXPORT(AddInt, MsgLogManager_AddInt),
	    HLL_EXPORT(AddString, MsgLogManager_AddString),
	    HLL_EXPORT(GetType, MsgLogManager_GetType),
	    HLL_EXPORT(GetInt, MsgLogManager_GetInt),
	    HLL_EXPORT(GetString, MsgLogManager_GetString),
	    HLL_EXPORT(Save, MsgLogManager_Save),
	    HLL_EXPORT(Load, MsgLogManager_Load),
	    HLL_EXPORT(SetLineMax, MsgLogManager_SetLineMax),
	    HLL_EXPORT(GetInterface, MsgLogManager_GetInterface));
