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

#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <ctype.h>

#include "system4.h"
#include "system4/file.h"
#include "system4/utfsjis.h"

#include "xsystem4.h"
#include "debugger.h"
#include "retrom_text_hook.h"

// In a Windows environment, console output should be SJIS-encoded
// (assuming the user is using Japanese non-unicode locale).
#if (defined(_WIN32) || defined(__WIN32))
#define NATIVE_SJIS
#endif

const char *display_sjis0(const char *sjis)
{
#ifdef NATIVE_SJIS
	return sjis;
#else
	static char *utf = NULL;
	free(utf);
	utf = retrom_decode_vm_string_to_utf8(sjis, 0, NULL);
	return utf;
#endif
}

const char *display_sjis1(const char *sjis)
{
#ifdef NATIVE_SJIS
	return sjis;
#else
	static char *utf = NULL;
	free(utf);
	utf = retrom_decode_vm_string_to_utf8(sjis, 0, NULL);
	return utf;
#endif
}

const char *display_sjis2(const char *sjis)
{
#ifdef NATIVE_SJIS
	return sjis;
#else
	static char *utf = NULL;
	free(utf);
	utf = retrom_decode_vm_string_to_utf8(sjis, 0, NULL);
	return utf;
#endif
}

const char *display_utf0(const char *utf)
{
#ifdef NATIVE_SJIS
	static char *sjis = NULL;
	free(sjis);
	sjis = utf2sjis(utf, 0);
	return sjis;
#else
	return utf;
#endif
}

const char *display_utf1(const char *utf)
{
#ifdef NATIVE_SJIS
	static char *sjis = NULL;
	free(sjis);
	sjis = utf2sjis(utf, 0);
	return sjis;
#else
	return utf;
#endif
}

const char *display_utf2(const char *utf)
{
#ifdef NATIVE_SJIS
	static char *sjis = NULL;
	free(sjis);
	sjis = utf2sjis(utf, 0);
	return sjis;
#else
	return utf;
#endif
}

char *unix_path(const char *path)
{
	char *utf = sjis2utf(path, strlen(path));
	for (int i = 0; utf[i]; i++) {
		if (utf[i] == '\\')
			utf[i] = '/';
	}
	return utf;
}

bool is_absolute_path(const char *path)
{
#if (defined(_WIN32) || defined(__WIN32__))
	int i = (isalpha(path[0]) && path[1] == ':') ? 2 : 0;
	return path[i] == '/' || path[i] == '\\';
#else
	return path[0] == '/';
#endif
}

static char *resolve_path_with_encoding(const char *dir, const char *path, bool force_sjis)
{
	bool prev_gbk = use_gbk;
	if (force_sjis)
		use_gbk = false;
	char *utf = unix_path(path);
	use_gbk = prev_gbk;
	if (is_absolute_path(utf))
		return utf;

	char *resolved = xmalloc(strlen(dir) + strlen(utf) + 2);
	strcpy(resolved, dir);
	strcat(resolved, "/");
	strcat(resolved, utf);

	free(utf);
	return resolved;
}

static char *resolve_path(const char *dir, const char *path)
{
	return resolve_path_with_encoding(dir, path, false);
}

static char *resolve_existing_dual_encoding(const char *dir, const char *path)
{
	char *resolved = resolve_path_with_encoding(dir, path, false);
	if (file_exists(resolved))
		return resolved;
	char *icase = path_get_icase(resolved);
	if (icase) {
		free(resolved);
		return icase;
	}
	if (use_gbk) {
		char *alt = resolve_path_with_encoding(dir, path, true);
		if (file_exists(alt)) {
			free(resolved);
			return alt;
		}
		char *alt_icase = path_get_icase(alt);
		free(alt);
		if (alt_icase) {
			free(resolved);
			return alt_icase;
		}
	}
	return resolved;
}

char *gamedir_path(const char *path)
{
	return resolve_existing_dual_encoding(config.game_dir, path);
}

char *gamedir_path_icase(const char *path)
{
	char *resolved = resolve_path_with_encoding(config.game_dir, path, false);
	if (file_exists(resolved))
		return resolved;
	char *tmp = path_get_icase(resolved);
	free(resolved);
	if (tmp)
		return tmp;
	if (use_gbk) {
		char *alt = resolve_path_with_encoding(config.game_dir, path, true);
		if (file_exists(alt))
			return alt;
		tmp = path_get_icase(alt);
		free(alt);
		return tmp;
	}
	return NULL;
}

char *savedir_path(const char *path)
{
	return resolve_existing_dual_encoding(config.save_dir, path);
}

void get_date(int *year, int *month, int *mday, int *wday)
{
	time_t t = time(NULL);
	struct tm *tm = localtime(&t);

	*year  = tm->tm_year + 1900;
	*month = tm->tm_mon + 1;
	*mday  = tm->tm_mday;
	*wday  = tm->tm_wday;
}

void get_time(int *hour, int *min, int *sec, int *ms)
{
	time_t t = time(NULL);
	struct tm *tm = localtime(&t);
	struct timespec ts;
	clock_gettime(CLOCK_REALTIME, &ts);

	*hour = tm->tm_hour;
	*min  = tm->tm_min;
	*sec  = tm->tm_sec;
	*ms   = ts.tv_nsec / 1000000;
}

void indent_message(int indent, const char *fmt, ...)
{
	for (int i = 0; i < indent; i++)
		putchar('\t');

	va_list ap;
	va_start(ap, fmt);
	sys_vmessage(fmt, ap);
	va_end(ap);
}

void log_message(const char *log, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	if (dbg_dap)
		dbg_dap_log(log, fmt, ap);
	else
		sys_vmessage(fmt, ap);
	va_end(ap);
}
