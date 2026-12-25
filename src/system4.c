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
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <ctype.h>
#include <getopt.h>
#include <time.h>
#include <math.h>
#include <limits.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include "retrom_host.h"
#include "retrom_wasmfs.h"
#endif

#include "system4.h"
#include "system4/ain.h"
#include "system4/file.h"
#include "system4/ini.h"
#include "system4/instructions.h"
#include "system4/little_endian.h"
#include "system4/string.h"
#include "system4/utfsjis.h"

#include "xsystem4.h"
#include "asset_manager.h"
#include "debugger.h"
#include "gfx/gfx.h"
#include "gfx/font.h"
#include "retrom_text_hook.h"
#include "vm.h"

#include "version.h"

void set_msgskip_delay(struct ain *ain, unsigned ms);
void apply_game_specific_hacks(struct ain *ain);

struct config config = {
	.game_name = NULL,
	.boot_name = NULL,
	.ain_filename = NULL,
	.vm_name = NULL,
	.game_dir = NULL,
	.save_dir = NULL,
	.home_dir = NULL,
	.view_width = 800,
	.view_height = 600,
	.mixer_nr_channels = 0,
	.mixer_channels = NULL,
	.default_volume = 100,
	.joypad = false,
	.echo = false,
	.text_x_scale = 1.0,
	.manual_text_x_scale = false,
	.proportional_text = false,
	.save_format = SAVE_FORMAT_RSM,
	.msgskip_delay = 0,

	.bgi_path = NULL,
	.wai_path = NULL,
	.ex_path = NULL,
	.fnl_path = NULL,
	.font_paths = { NULL, NULL },
	.cjk_font_path = NULL,
	.text_hook_path = NULL,
};

// SaveFolder from System40.ini. It is converted to a path in config.save_dir
// only after .xsys4rc files are read, since they may change the encoding.
static char *ini_save_folder = NULL;

static struct string *ini_string(struct ini_entry *entry)
{
	if (entry->value.type != INI_STRING)
		ERROR("ini value for '%s' is not a string", entry->name->text);
	return entry->value.s;
}

static int ini_integer(struct ini_entry *entry)
{
	if (entry->value.type != INI_INTEGER)
		ERROR("ini value for '%s' is not an integer", entry->name->text);
	return entry->value.i;
}

static int ini_boolean(struct ini_entry *entry)
{
	if (entry->value.type != INI_BOOLEAN)
		ERROR("ini value for '%s' is not a boolean", entry->name->text);
	return entry->value.i;
}

static void read_mixer_channels(struct ini_entry *entry)
{
	if (entry->value.type != INI_LIST)
		ERROR("ini value for 'VolumeValancer' is not a list");

	config.mixer_nr_channels = entry->value.list_size;
	config.mixer_channels = xcalloc(entry->value.list_size, sizeof(char*));
	config.mixer_volumes = xcalloc(entry->value.list_size, sizeof(int));
	for (size_t i = 0; i < entry->value.list_size; i++) {
		if (entry->value.list[i].type == INI_NULL) {
			config.mixer_channels[i] = strdup("Unnamed");
			config.mixer_volumes[i] = 0;
		} else if (entry->value.list[i].type == INI_STRING) {
			config.mixer_channels[i] = strdup(entry->value.list[i].s->text);
			// XXX: assumes default_volume was already initialized
			config.mixer_volumes[i] = config.default_volume;
		} else if (entry->value.list[i].type == INI_LIST) {
			if (entry->value.list[i].list_size != 2)
				ERROR("ini value for 'VolumeValancer' is list of wrong size");
			if (entry->value.list[i].list[0].type != INI_STRING)
				ERROR("ini value for 'VolumeValancer' name is not a string");
			if (entry->value.list[i].list[1].type != INI_INTEGER)
				ERROR("ini value for 'VolumeValancer' level is not an integer");
			config.mixer_channels[i] = strdup(entry->value.list[i].list[0].s->text);
			config.mixer_volumes[i] = entry->value.list[i].list[1].i;
		}
	}
}

static bool read_config(const char *path)
{
	int ini_size;
	struct ini_entry *ini = ini_parse(path, &ini_size);
	if (!ini)
		return false;

	for (int i = 0; i < ini_size; i++) {
		if (!strcmp(ini[i].name->text, "GameName")) {
			config.game_name = strdup(ini_string(&ini[i])->text);
		} else if (!strcmp(ini[i].name->text, "BootName")) {
			config.boot_name = strdup(ini_string(&ini[i])->text);
		} else if (!strcmp(ini[i].name->text, "CodeName")) {
			config.ain_filename = strdup(ini_string(&ini[i])->text);
		} else if (!strcmp(ini[i].name->text, "MainVM")) {
			config.vm_name = strdup(ini_string(&ini[i])->text);
		} else if (!strcmp(ini[i].name->text, "SaveFolder")) {
			ini_save_folder = strdup(ini_string(&ini[i])->text);
		} else if (!strcmp(ini[i].name->text, "ViewWidth")) {
			config.view_width = ini_integer(&ini[i]);
		} else if (!strcmp(ini[i].name->text, "ViewHeight")) {
			config.view_height = ini_integer(&ini[i]);
		} else if (!strcmp(ini[i].name->text, "VolumeValancer")) {
			read_mixer_channels(&ini[i]);
		} else if (!strcmp(ini[i].name->text, "DefaultVolumeRate")) {
			config.default_volume = ini_integer(&ini[i]);
		} else if (!strcmp(ini[i].name->text, "UseJoypad")) {
			config.joypad = ini_boolean(&ini[i]);
		}
		ini_free_entry(&ini[i]);
	}
	free(ini);
	return true;
}

static char *user_config_path(struct ini_entry *entry, const char *basedir)
{
	const char *path = ini_string(entry)->text;
	if (basedir && !is_absolute_path(path)) {
		return path_join(basedir, path);
	}
	return xstrdup(path);
}

static bool auto_encoding = false;

static bool set_encoding(const char *name)
{
	if (!strcasecmp(name, "auto")) {
		auto_encoding = true;
	} else if (!strcasecmp(name, "sjis")) {
		auto_encoding = false;
		use_gbk = false;
	} else if (!strcasecmp(name, "gbk")) {
		auto_encoding = false;
		use_gbk = true;
	} else {
		return false;
	}
	return true;
}

static void score_text_bytes(const char *s, size_t len,
	size_t *sjis_err, size_t *gbk_err, size_t *sjis_kana, size_t *gbk_hanzi)
{
	const unsigned char *p = (const unsigned char *)s;
	for (size_t i = 0; i < len;) {
		unsigned char c = p[i];
		if (c < 0x80) {
			i++;
			continue;
		}
		if (c >= 0xA1 && c <= 0xDF) {
			/* Single-byte halfwidth katakana in SJIS, but in GBK could be lead byte */
			i++;
			continue;
		}
		if ((c >= 0x81 && c <= 0x9F) || (c >= 0xE0 && c <= 0xEF)) {
			if (i + 1 < len) {
				unsigned char c2 = p[i + 1];
				if ((c2 >= 0x40 && c2 <= 0x7E) || (c2 >= 0x80 && c2 <= 0xFC)) {
					if ((c == 0x82 && c2 >= 0x9F && c2 <= 0xF1) ||
					    (c == 0x83 && c2 >= 0x40 && c2 <= 0x96)) {
						(*sjis_kana)++;
					}
					i += 2;
					continue;
				}
			}
			(*sjis_err)++;
			i++;
			continue;
		}
		(*sjis_err)++;
		i++;
	}

	for (size_t i = 0; i < len;) {
		unsigned char c = p[i];
		if (c < 0x80) {
			i++;
			continue;
		}
		if (c >= 0x81 && c <= 0xFE && i + 1 < len) {
			unsigned char c2 = p[i + 1];
			if ((c2 >= 0x40 && c2 <= 0x7E) || (c2 >= 0x80 && c2 <= 0xFE)) {
				if (c >= 0xB0 && c <= 0xF7 && c2 >= 0xA1 && c2 <= 0xFE) {
					(*gbk_hanzi)++;
				}
				i += 2;
				continue;
			}
		}
		(*gbk_err)++;
		i++;
	}
}

static bool detect_ain_is_gbk(struct ain *a)
{
	size_t sjis_err = 0, gbk_err = 0, sjis_kana = 0, gbk_hanzi = 0;
	size_t sampled = 0;
	for (int i = 0; i < a->nr_messages && sampled < 4000; i++) {
		if (!a->messages[i] || a->messages[i]->size == 0)
			continue;
		score_text_bytes(a->messages[i]->text, a->messages[i]->size,
			&sjis_err, &gbk_err, &sjis_kana, &gbk_hanzi);
		sampled++;
	}
	for (int i = 0; i < a->nr_strings && sampled < 6000; i++) {
		if (!a->strings[i] || a->strings[i]->size == 0)
			continue;
		score_text_bytes(a->strings[i]->text, a->strings[i]->size,
			&sjis_err, &gbk_err, &sjis_kana, &gbk_hanzi);
		sampled++;
	}
	if (sjis_err > gbk_err && gbk_hanzi > 16)
		return true;
	if (gbk_hanzi > 64 && gbk_hanzi > sjis_kana * 4 && gbk_err == 0)
		return true;
	return false;
}

static void read_user_config_file(const char *path, const char *basedir)
{
	int ini_size;
	struct ini_entry *ini = ini_parse(path, &ini_size);
	if (!ini)
		return;

	for (int i = 0; i < ini_size; i++) {
		if (!strcmp(ini[i].name->text, "font-mincho")) {
			free(config.font_paths[FONT_MINCHO]);
			config.font_paths[FONT_MINCHO] = user_config_path(&ini[i], basedir);
		} else if (!strcmp(ini[i].name->text, "font-gothic")) {
			free(config.font_paths[FONT_GOTHIC]);
			config.font_paths[FONT_GOTHIC] = user_config_path(&ini[i], basedir);
		} else if (!strcmp(ini[i].name->text, "font-fnl")) {
			free(config.fnl_path);
			config.fnl_path = user_config_path(&ini[i], basedir);
		} else if (!strcmp(ini[i].name->text, "cjk-font")) {
			free(config.cjk_font_path);
			config.cjk_font_path = user_config_path(&ini[i], basedir);
		} else if (!strcmp(ini[i].name->text, "text-hook")) {
			free(config.text_hook_path);
			config.text_hook_path = user_config_path(&ini[i], basedir);
		} else if (!strcmp(ini[i].name->text, "font-x-scale")) {
			float f = strtof(ini_string(&ini[i])->text, NULL);
			if (fabsf(f) < 0.01) {
				WARNING("Invalid value for font-x-scale in config: \"%s\"",
						ini_string(&ini[i])->text);
			} else {
				config.manual_text_x_scale = true;
				config.text_x_scale = f;
			}
		} else if (!strcmp(ini[i].name->text, "font-proportional")) {
			config.proportional_text = ini_boolean(&ini[i]);
		} else if (!strcmp(ini[i].name->text, "msgskip-delay")) {
			config.msgskip_delay = ini_integer(&ini[i]);
			if (config.msgskip_delay < 0) {
				WARNING("Invalid value for msgskip-delay in config: \"%s\"",
						ini_string(&ini[i])->text);
				config.msgskip_delay = 0;
			}
		} else if (!strcmp(ini[i].name->text, "save-folder")) {
			free(config.save_dir);
			config.save_dir = user_config_path(&ini[i], basedir);
		} else if (!strcmp(ini[i].name->text, "save-format")) {
			if (!strcmp(ini_string(&ini[i])->text, "json")) {
				config.save_format = SAVE_FORMAT_JSON;
			} else if (!strcmp(ini_string(&ini[i])->text, "rsm")) {
				config.save_format = SAVE_FORMAT_RSM;
			} else {
				WARNING("Invalid value for save-format in config: \"%s\"",
						ini_string(&ini[i])->text);
			}
		} else if (!strcmp(ini[i].name->text, "encoding")) {
			if (!set_encoding(ini_string(&ini[i])->text)) {
				WARNING("Invalid value for encoding in config: \"%s\"",
						ini_string(&ini[i])->text);
			}
		}
		ini_free_entry(&ini[i]);
	}
	free(ini);
}

static void read_user_config(void)
{
	char *path;

	// global config
	path = xmalloc(PATH_MAX);
	snprintf(path, PATH_MAX-1, "%s/.xsys4rc", config.home_dir);
	read_user_config_file(path, NULL);
	free(path);

	// game-specific config
	path = gamedir_path(".xsys4rc");
	read_user_config_file(path, config.game_dir);
	free(path);
}

static char *get_xsystem4_home(void)
{
	// $XSYSTEM4_HOME
	char *env_home = getenv("XSYSTEM4_HOME");
	if (env_home && *env_home) {
		return xstrdup(env_home);
	}

	// $XDG_DATA_HOME/xsystem4
	env_home = getenv("XDG_DATA_HOME");
	if (env_home && *env_home) {
		char *home = xmalloc(strlen(env_home) + strlen("/xsystem4") + 1);
		strcpy(home, env_home);
		strcat(home, "/xsystem4");
		return home;
	}

	// $HOME/.xsystem4
	env_home = getenv("HOME");
	if (env_home && *env_home) {
		char *home = xmalloc(strlen(env_home) + strlen("/.xsystem4") + 1);
		strcpy(home, env_home);
		strcat(home, "/.xsystem4");
		return home;
	}

	// If all else fails, use the current directory
	return realpath_utf8(".");
}

static char *get_save_path(const char *dir_name)
{
	if (!dir_name)
		dir_name = "SaveData";

	char *utf8_game_name = sjis2utf(config.game_name, strlen(config.game_name));
	char *utf8_dir_name = sjis2utf(dir_name, strlen(dir_name));
	char *save_dir = xmalloc(strlen(config.home_dir) + 1 + strlen(utf8_game_name) + 1 + strlen(utf8_dir_name) + 1);
	strcpy(save_dir, config.home_dir);
	strcat(save_dir, "/");
	strcat(save_dir, utf8_game_name);
	strcat(save_dir, "/");
	strcat(save_dir, utf8_dir_name);
	free(utf8_game_name);
	free(utf8_dir_name);
	return save_dir;
}

static void config_init(void)
{
	config.home_dir = get_xsystem4_home();
	if (!config.game_name)
		config.game_name = strdup(config.ain_filename);
}

static bool config_init_with_ini(const char *ini_path)
{
	if (!read_config(ini_path))
		return false;
	if (!config.ain_filename)
		ERROR("No AIN filename specified in %s", ini_path);
	char *tmp = strdup(ini_path);
	config.game_dir = strdup(path_dirname(tmp));
	free(tmp);
	config_init();
	return true;
}

static bool config_init_with_dir(const char *dir)
{
	char path[PATH_MAX];
	snprintf(path, PATH_MAX, "%s/System40.ini", dir);
	if (!file_exists(path)) {
		snprintf(path, PATH_MAX, "%s/AliceStart.ini", dir);
		if (!file_exists(path))
			return false;
	}
	return config_init_with_ini(path);
}

static void config_init_with_ain(const char *ain_path)
{
	config.ain_filename = strdup(path_basename(ain_path));
	config.game_dir = strdup(path_dirname(ain_path));
	config_init();
}

static void ain_audit(FILE *f, struct ain *ain)
{
	init_libraries();

	for (size_t addr = 0; addr < ain->code_size;) {
		uint16_t opcode = LittleEndian_getW(ain->code, addr);
		const struct instruction *instr = &instructions[opcode];
		if (opcode >= NR_OPCODES) {
			ERROR("0x%08zx: Invalid/unknown opcode: %x", addr, opcode);
		}
		if (!instr->implemented) {
			fprintf(f, "0x%08zx: %s (unimplemented instruction)\n", addr, instr->name);
		}
		if (opcode == CALLSYS) {
			uint32_t syscode = LittleEndian_getDW(ain->code, addr + 2);
			if (syscode >= NR_SYSCALLS) {
				ERROR("0x%08zx: CALLSYS system.(0x%x)\n", addr, syscode);
			}
			const char * const name = syscalls[syscode].name;
			if (!name) {
				fprintf(f, "0x%08zx: CALLSYS system.(0x%x)\n", addr, syscode);
			} else if (!syscalls[syscode].implemented) {
				fprintf(f, "0x%08zx: CALLSYS %s (unimplemented system call)\n", addr, name);
			}

		}
		if (opcode == CALLHLL) {
			uint32_t lib = LittleEndian_getDW(ain->code, addr+2);
			uint32_t fun = LittleEndian_getDW(ain->code, addr+6);
			if (!library_exists(lib)) {
				fprintf(f, "0x%08zx: CALLHLL %s.%s (unimplemented library)\n", addr,
					ain->libraries[lib].name, ain->libraries[lib].functions[fun].name);
			} else if (!library_function_exists(lib, fun)) {
				fprintf(f, "0x%08zx: CALLHLL %s.%s (unimplemented function)\n", addr,
					ain->libraries[lib].name, ain->libraries[lib].functions[fun].name);
			}
		}
		// TODO: audit library calls
		addr += instruction_width(opcode);
	}
	fflush(f);
}

static void usage(void)
{
	puts("Usage: xsystem4 [options] [inifile-or-directory]");
	puts("    -h, --help           Display this message and exit");
	puts("    -v, --version        Display the version and exit");
	puts("    -a, --audit          Audit AIN file for xsystem4 compatibility");
	puts("    -e, --echo-message   Echo in-game messages to standard output");
	puts("        --encoding       Specify the game's character encoding. sjis (default) or gbk");
	puts("        --font-mincho    Specify the path to the mincho font to use (path[:index] for .ttc)");
	puts("        --font-gothic    Specify the path to the gothic font to use (path[:index] for .ttc)");
	puts("        --font-fnl       Specify the path to a .fnl font library to use");
	puts("        --cjk-font       Specify the path to the host CJK fallback font (path[:index])");
	puts("        --text-hook      Specify the path to an RTXTTHK1 translation table");
	puts("        --font-x-scale   Specify the x scale for text rendering (1.0 = default scale)");
	puts("        --font-proportional  Use the font's own glyph widths instead of fixed-width spacing");
	puts("    -j, --joypad         Enable joypad");
	puts("        --msgskip-delay  Specify the delay in ms to add when skipping messages with CTRL");
	puts("        --save-folder    Override save folder location");
	puts("        --save-format    Specify the resume save file format. json (default) or rsm");
#ifdef DEBUGGER_ENABLED
	puts("        --nodebug        Disable debugger");
	puts("        --debug          Start in debugger");
	puts("        --debug-info     Specify the path to the debug information file");
#endif
}

static _Noreturn void _usage_error(const char *fmt, ...)
{
	usage();
	puts("");

	va_list ap;
	va_start(ap, fmt);
	sys_verror(fmt, ap);
}
#define usage_error(fmt, ...) _usage_error("Error: " fmt "\n", ##__VA_ARGS__)

enum {
	LOPT_HELP = 256,
	LOPT_VERSION,
	LOPT_AUDIT,
	LOPT_ECHO_MESSAGE,
	LOPT_ENCODING,
	LOPT_FONT_MINCHO,
	LOPT_FONT_GOTHIC,
	LOPT_FONT_FNL,
	LOPT_CJK_FONT,
	LOPT_TEXT_HOOK,
	LOPT_FONT_X_SCALE,
	LOPT_FONT_PROPORTIONAL,
	LOPT_JOYPAD,
	LOPT_MSGSKIP_DELAY,
	LOPT_SAVE_FOLDER,
	LOPT_SAVE_FORMAT,
#ifdef DEBUGGER_ENABLED
	LOPT_NODEBUG,
	LOPT_DEBUG,
	LOPT_DEBUG_API,
	LOPT_DEBUG_INFO,
#endif
};

#ifdef __EMSCRIPTEN__
static void emscripten_error_handler(const char *msg)
{
	char *copy = strdup(msg ? msg : "xsystem4 error");
	MAIN_THREAD_ASYNC_EM_ASM({
		const text = UTF8ToString($0);
		_free($0);
		if (Module.shell && Module.shell.on_error) {
			Module.shell.on_error(text);
		}
	}, copy);
}

void sys_report(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	char msg[4096];
	vsnprintf(msg, sizeof(msg), fmt, ap);
	va_end(ap);
	char *copy = strdup(msg);
	MAIN_THREAD_ASYNC_EM_ASM({
		const text = UTF8ToString($0);
		_free($0);
		if (Module.shell && Module.shell.report_error) {
			Module.shell.report_error(text);
		}
	}, copy);
}
#else
static void error_handler(const char *msg)
{
	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "xsystem4", msg, NULL);
}
#endif

int main(int argc, char *argv[])
{
#ifdef __EMSCRIPTEN__
	sys_error_handler = emscripten_error_handler;
	retrom_wasmfs_init();
#else
	sys_error_handler = error_handler;
#endif

	char *ainfile;
	int err = AIN_SUCCESS;
	bool audit = false;
	char *encoding = NULL;

	char *font_mincho = NULL;
	char *font_gothic = NULL;
	char *font_fnl = NULL;
	char *cjk_font = NULL;
	char *text_hook = NULL;
	char *joypad = NULL;
	char *savedir = NULL;
	char *debug_info_path = NULL;

	while (1) {
		static struct option long_options[] = {
			{ "help",          no_argument,       0, LOPT_HELP },
			{ "version",       no_argument,       0, LOPT_VERSION },
			{ "audit",         no_argument,       0, LOPT_AUDIT },
			{ "echo-message",  no_argument,       0, LOPT_ECHO_MESSAGE },
			{ "encoding",      required_argument, 0, LOPT_ENCODING },
			{ "font-mincho",   required_argument, 0, LOPT_FONT_MINCHO },
			{ "font-gothic",   required_argument, 0, LOPT_FONT_GOTHIC },
			{ "font-fnl",      required_argument, 0, LOPT_FONT_FNL },
			{ "cjk-font",      required_argument, 0, LOPT_CJK_FONT },
			{ "text-hook",     required_argument, 0, LOPT_TEXT_HOOK },
			{ "font-x-scale",  required_argument, 0, LOPT_FONT_X_SCALE },
			{ "font-proportional", no_argument,   0, LOPT_FONT_PROPORTIONAL },
			{ "joypad",        optional_argument, 0, LOPT_JOYPAD },
			{ "msgskip-delay", required_argument, 0, LOPT_MSGSKIP_DELAY },
			{ "save-folder",   required_argument, 0, LOPT_SAVE_FOLDER },
			{ "save-format",   required_argument, 0, LOPT_SAVE_FORMAT },
#ifdef DEBUGGER_ENABLED
			{ "nodebug",       no_argument,       0, LOPT_NODEBUG },
			{ "debug",         no_argument,       0, LOPT_DEBUG },
			{ "debug-api",     no_argument,       0, LOPT_DEBUG_API },
			{ "debug-info",    required_argument, 0, LOPT_DEBUG_INFO },
#endif
			{ 0 }
		};
		int option_index = 0;
		int c = getopt_long(argc, argv, "haej::v", long_options, &option_index);
		if (c == -1)
			break;

		switch (c) {
		case 'h':
		case LOPT_HELP:
			usage();
			return 0;
		case 'v':
		case LOPT_VERSION:
			NOTICE("xsystem4 " XSYSTEM4_VERSION);
			return 0;
		case 'a':
		case LOPT_AUDIT:
			audit = true;
			break;
		case 'e':
		case LOPT_ECHO_MESSAGE:
			config.echo = true;
			break;
		case LOPT_ENCODING:
			encoding = optarg;
			break;
		case LOPT_FONT_MINCHO:
			font_mincho = optarg;
			break;
		case LOPT_FONT_GOTHIC:
			font_gothic = optarg;
			break;
		case LOPT_FONT_FNL:
			font_fnl = optarg;
			break;
		case LOPT_CJK_FONT:
			cjk_font = optarg;
			break;
		case LOPT_TEXT_HOOK:
			text_hook = optarg;
			break;
		case LOPT_FONT_X_SCALE:
			config.manual_text_x_scale = true;
			config.text_x_scale = strtof(optarg, NULL);
			if (fabsf(config.text_x_scale) < 0.01) {
				WARNING("Invalid value for --font-x-scale option: \"%s\"", optarg);
				config.manual_text_x_scale = false;
				config.text_x_scale = 1.0;
			}
			break;
		case LOPT_FONT_PROPORTIONAL:
			config.proportional_text = true;
			break;
		case 'j':
		case LOPT_JOYPAD:
			joypad = optarg ? optarg : "on";
			break;
		case LOPT_MSGSKIP_DELAY:
			config.msgskip_delay = atoi(optarg);
			if (config.msgskip_delay <= 0) {
				WARNING("Invalid value for --msgskip-delay: \"%s\"", optarg);
				config.msgskip_delay = 0;
			}
			break;
		case LOPT_SAVE_FOLDER:
			savedir = optarg;
			break;
		case LOPT_SAVE_FORMAT:
			if (!strcmp(optarg, "json")) {
				config.save_format = SAVE_FORMAT_JSON;
			} else if (!strcmp(optarg, "rsm")) {
				config.save_format = SAVE_FORMAT_RSM;
			} else {
				WARNING("Invalid value for --save-format option: \"%s\"", optarg);
			}
			break;
#ifdef DEBUGGER_ENABLED
		case LOPT_NODEBUG:
			dbg_enabled = false;
			break;
		case LOPT_DEBUG:
			dbg_start_in_debugger = true;
			break;
		case LOPT_DEBUG_API:
			dbg_dap = true;
			sys_silent = true;
			break;
		case LOPT_DEBUG_INFO:
			debug_info_path = optarg;
			break;
#endif
		}
	}
	argc -= optind;
	argv += optind;

	if (argc < 1) {
		if (!config_init_with_dir(".")) {
			if (!config_init_with_dir(".."))
				usage_error("Failed to find game in current or parent directory");
		}
	} else if (argc > 1) {
		usage_error("Too many arguments");
	} else if (is_directory(argv[0])) {
		if (!config_init_with_dir(argv[0]))
			usage_error("Failed to find game in '%s'", argv[0]);
	} else if (!strcasecmp(file_extension(argv[0]), "ini")) {
		if (!config_init_with_ini(argv[0]))
			usage_error("Failed to read .ini file '%s'", argv[0]);
	} else if (!strcasecmp(file_extension(argv[0]), "ain")) {
		config_init_with_ain(argv[0]);
	} else {
		usage_error("Can't initialize game with argument '%s'", argv[0]);
	}
	read_user_config();

	// NOTE: some command line options are handled here so that they
	//       will override settings from .xsys4rc files
	if (encoding && !set_encoding(encoding))
		WARNING("Invalid value for --encoding option: \"%s\"", encoding);

	if (auto_encoding) {
		/* Try GBK first if the raw AIN filename only resolves under GBK. */
		use_gbk = false;
		char *probe = gamedir_path_icase(config.ain_filename);
		if (!probe) {
			use_gbk = true;
			probe = gamedir_path_icase(config.ain_filename);
			if (!probe)
				use_gbk = false;
		}
		free(probe);
	}

	ainfile = gamedir_path_icase(config.ain_filename);
	if (!ainfile)
		ERROR("AIN file not found: %s", display_sjis0(config.ain_filename));

	if (font_mincho)
		config.font_paths[FONT_MINCHO] = font_mincho;
	if (font_gothic)
		config.font_paths[FONT_GOTHIC] = font_gothic;
	if (font_fnl)
		config.fnl_path = font_fnl;
	if (cjk_font)
		config.cjk_font_path = cjk_font;
	if (text_hook)
		config.text_hook_path = text_hook;
	if (config.text_hook_path && !retrom_text_hook_is_active()) {
		if (!retrom_text_hook_load_file(config.text_hook_path)) {
			ERROR("Failed to load RTXTTHK1 text hook from '%s'", config.text_hook_path);
		}
	}
	if (joypad) {
		if (!strcmp(joypad, "on"))
			config.joypad = true;
		else if (!strcmp(joypad, "off"))
			config.joypad = false;
		else
			WARNING("Invalid value for 'joypad' option (must be 'on' or 'off')");
	}
	if (savedir) {
		free(config.save_dir);
		config.save_dir = strdup(savedir);
	}
	if (!config.save_dir)
		config.save_dir = get_save_path(ini_save_folder);

#ifdef __EMSCRIPTEN__
	retrom_wasmfs_seed_baseline_saves(ini_save_folder ? ini_save_folder : "SaveData");
#endif
	free(ini_save_folder);

	if (!(ain = ain_open(ainfile, &err))) {
		ERROR("%s", ain_strerror(err));
	}

	if (ain->version >= 14) {
		ERROR("Unsupported AliceSoft System 4 AIN version %d (xsystem4 supports AIN v0-v13; AIN v14+ games such as Rance X, Dohna Dohna, and Evenicle 2 are not supported)", ain->version);
	}

	if (auto_encoding) {
		use_gbk = detect_ain_is_gbk(ain);
		NOTICE("Auto-detected text encoding: %s", use_gbk ? "gbk" : "sjis");
	}

	if (audit) {
		ain_audit(stdout, ain);
		ain_free(ain);
		return 0;
	}

	mkdir_p(config.save_dir);
	apply_game_specific_hacks(ain);
	if (config.msgskip_delay)
		set_msgskip_delay(ain, config.msgskip_delay);
	asset_manager_init();
	dbg_init(debug_info_path);
	sys_exit(vm_execute_ain(ain));
}
