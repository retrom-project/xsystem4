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
#include <limits.h>
#include <assert.h>

#include "system4.h"
#include "system4/ald.h"
#include "system4/afa.h"
#include "system4/cg.h"
#include "system4/file.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"

#include "xsystem4.h"
#include "asset_manager.h"
#include "gfx/font.h"

enum archive_type {
	AR_TYPE_ALD,
	AR_TYPE_AFA,
	AR_TYPE_MAX
};

const char *asset_strtype(enum asset_type type)
{
	switch (type) {
	case ASSET_BGM:   return "BGM";
	case ASSET_SOUND: return "Sound";
	case ASSET_VOICE: return "Voice";
	case ASSET_CG:    return "CG";
	case ASSET_FLAT:  return "Flat";
	case ASSET_PACT:  return "Pact";
	case ASSET_DATA:  return "Data";
	case ASSET_FLASH: return "Flash";
	}
	return "Invalid";
}

#define MAX_ARCHIVES 8

struct asset_manager {
	bool (*load_archive)(struct asset_manager *manager, const char *name);
	bool (*exists_by_id)(struct asset_manager *manager, int id);
	bool (*exists_by_name)(struct asset_manager *manager, const char *name, int *id_out);
	struct archive_data *(*get_by_id)(struct asset_manager *manager, int id);
	struct archive_data *(*get_by_name)(struct asset_manager *manager, const char *name, int *id_out);
};

// XXX: also used for AFAv1 in Daiteikoku, Shaman's Sanctuary
struct asset_manager_ald {
	struct asset_manager manager;
	struct archive *archive;
};

struct asset_manager_afa {
	struct asset_manager manager;
	struct afa_archive *archives[MAX_ARCHIVES];
};

static struct asset_manager *assets[ASSET_TYPE_MAX] = {0};
static char *nspic_dir = NULL;

static char *find_loose_cg_path(int id)
{
	if (!nspic_dir || id < 0)
		return NULL;
	char buf[PATH_MAX];
	snprintf(buf, sizeof(buf), "%s/cg%d.QNT", nspic_dir, id);
	if (file_exists(buf))
		return strdup(buf);
	return path_get_icase(buf);
}

bool asset_manager_load_archive(enum asset_type type, const char *archive_name)
{
	if (!assets[type])
		return false;
	if (!assets[type]->load_archive)
		ERROR("load_archive not supported on this archive type");
	char *path = gamedir_path(archive_name);
	bool r = assets[type]->load_archive(assets[type], path);
	free(path);
	return r;
}

bool asset_exists(enum asset_type type, int id)
{
	if (type == ASSET_CG) {
		char *loose = find_loose_cg_path(id);
		if (loose) {
			free(loose);
			return true;
		}
	}
	if (!assets[type])
		return false;
	return assets[type]->exists_by_id(assets[type], id);
}

bool asset_exists_by_name(enum asset_type type, const char *name, int *id_out)
{
	if (!assets[type])
		return false;
	if (!assets[type]->exists_by_name)
		ERROR("exists_by_name not supported on this archive type");
	return assets[type]->exists_by_name(assets[type], name, id_out);
}

struct archive_data *asset_get(enum asset_type type, int id)
{
	if (!assets[type])
		return NULL;
	return assets[type]->get_by_id(assets[type], id);
}

struct archive_data *asset_get_by_name(enum asset_type type, const char *name, int *id_out)
{
	if (!assets[type])
		return NULL;
	if (!assets[type]->get_by_name)
		ERROR("get_by_name not supported on this archive type");
	return assets[type]->get_by_name(assets[type], name, id_out);
}

struct cg *asset_cg_load(int id)
{
	char *loose = find_loose_cg_path(id);
	if (loose) {
		struct cg *cg = cg_load_file(loose);
		free(loose);
		if (cg)
			return cg;
	}
	struct archive_data *data = asset_get(ASSET_CG, id);
	if (!data)
		return NULL;
	struct cg *cg = cg_load_data(data);
	archive_free_data(data);
	return cg;
}

struct cg *asset_cg_load_by_name(const char *name, int *id_out)
{
	struct archive_data *data = asset_get_by_name(ASSET_CG, name, id_out);
	if (!data)
		return NULL;
	struct cg *cg = cg_load_data(data);
	archive_free_data(data);
	return cg;
}

bool asset_cg_get_metrics(int id, struct cg_metrics *metrics)
{
	char *loose = find_loose_cg_path(id);
	if (loose) {
		size_t size = 0;
		uint8_t *buf = file_read(loose, &size);
		free(loose);
		if (buf) {
			struct archive_data tmp = { .data = buf, .size = size };
			bool ok = cg_get_metrics_data(&tmp, metrics);
			free(buf);
			if (ok)
				return true;
		}
	}
	struct archive_data *data = asset_get(ASSET_CG, id);
	if (!data)
		return false;
	bool r = cg_get_metrics_data(data, metrics);
	archive_free_data(data);
	return r;
}

bool asset_cg_get_metrics_by_name(const char *name, struct cg_metrics *metrics)
{
	struct archive_data *data = asset_get_by_name(ASSET_CG, name, NULL);
	if (!data)
		return false;
	bool r = cg_get_metrics_data(data, metrics);
	archive_free_data(data);
	return r;
}

static bool ald_exists_by_id(struct asset_manager *_manager, int id)
{
	struct asset_manager_ald *manager = (struct asset_manager_ald*)_manager;
	return archive_exists(manager->archive, id - 1);
}

static struct archive_data *ald_get_by_id(struct asset_manager *_manager, int id)
{
	struct asset_manager_ald *manager = (struct asset_manager_ald*)_manager;
	return archive_get(manager->archive, id - 1);
}

static bool afa_load_archive(struct asset_manager *_manager, const char *name)
{
	struct asset_manager_afa *manager = (struct asset_manager_afa*)_manager;
	if (manager->archives[MAX_ARCHIVES-1])
		ERROR("Archive limit exceeded");

	char path[PATH_MAX];
	snprintf(path, PATH_MAX, "%s.afa", name);

	int error;
	struct afa_archive *ar = afa_open(path, MMAP_IF_64BIT, &error);
	if (!ar) {
		snprintf(path, PATH_MAX, "%s.AFA", name);
		ar = afa_open(path, MMAP_IF_64BIT, &error);
		if (!ar) {
			WARNING("Failed to open archive: %s", display_utf0(path));
			return false;
		}
	}

	for (int i = MAX_ARCHIVES - 1; i > 0; i--) {
		manager->archives[i] = manager->archives[i-1];
	}
	manager->archives[0] = ar;
	return true;
}

static bool afa_exists_by_id(struct asset_manager *_manager, int id)
{
	struct asset_manager_afa *manager = (struct asset_manager_afa*)_manager;
	for (int i = 0; i < MAX_ARCHIVES && manager->archives[i]; i++) {
		if (archive_exists(&manager->archives[i]->ar, id - 1))
			return true;
	}
	return false;
}

static struct archive_data *afa_get_by_id(struct asset_manager *_manager, int id)
{
	struct asset_manager_afa *manager = (struct asset_manager_afa*)_manager;
	for (int i = 0; i < MAX_ARCHIVES && manager->archives[i]; i++) {
		struct archive_data *data = archive_get(&manager->archives[i]->ar, id - 1);
		if (data)
			return data;
	}
	return NULL;
}

static struct archive_data *afa_get_by_name(struct asset_manager *_manager, const char *name,
		int *id_out)
{
	struct asset_manager_afa *manager = (struct asset_manager_afa*)_manager;

	for (unsigned i = 0; i < MAX_ARCHIVES && manager->archives[i]; i++) {
		struct archive_data *data;
		data = archive_get_by_basename(&manager->archives[i]->ar, name);
		if (data) {
			if (id_out)
				*id_out = data->no + 1;
			return data;
		}
	}
	return NULL;
}

static bool afa_exists_by_name(struct asset_manager *_manager, const char *name, int *id_out)
{
	struct asset_manager_afa *manager = (struct asset_manager_afa*)_manager;

	for (unsigned i = 0; i < MAX_ARCHIVES && manager->archives[i]; i++) {
		if (archive_exists_by_basename(&manager->archives[i]->ar, name, id_out)) {
			if (id_out)
				*id_out += 1;
			return true;
		}
	}
	return false;
}

static void _ald_init(enum asset_type type, struct archive *ar)
{
	struct asset_manager_ald *manager = xcalloc(1, sizeof(struct asset_manager_ald));
	manager->manager.exists_by_id = ald_exists_by_id;
	manager->manager.get_by_id = ald_get_by_id;
	manager->manager.load_archive = NULL;
	manager->manager.exists_by_name = NULL;
	manager->manager.get_by_name = NULL;
	manager->archive = ar;
	assets[type] = &manager->manager;
}

static void ald_init(enum asset_type type, char **files, int count)
{
	if (count < 1)
		return;
	if (assets[type])
		WARNING("Multiple asset archives for type %s", asset_strtype(type));

	int error;
	struct archive *ar = ald_open(files, count, MMAP_IF_64BIT, &error);
	if (!ar)
		ERROR("Failed to open ALD file: %s", archive_strerror(error));

	_ald_init(type, ar);

	for (int i = 0; i < count; i++) {
		free(files[i]);
	}
}

static void afa_init(enum asset_type type, char *file)
{
	if (!file)
		return;
	if (assets[type])
		WARNING("Multiple asset archives for type %s", asset_strtype(type));

	int error;
	struct afa_archive *ar = afa_open(file, MMAP_IF_64BIT, &error);
	if (!ar)
		ERROR("Failed to open AFA file: %s", archive_strerror(error));

	struct asset_manager_afa *manager = xcalloc(1, sizeof(struct asset_manager_afa));
	manager->manager.load_archive = afa_load_archive;
	manager->manager.exists_by_id = afa_exists_by_id;
	manager->manager.get_by_id = afa_get_by_id;
	manager->manager.exists_by_name = afa_exists_by_name;
	manager->manager.get_by_name = afa_get_by_name;
	manager->archives[0] = ar;
	assets[type] = &manager->manager;

	free(file);
}

static char *get_base_name(const char *ain_filename)
{
	char *path = sjis2utf(ain_filename, 0);
	char *dot = strrchr(path, '.');
	if (dot)
		*dot = '\0';
	return path;
}

static int scan_archives_for_base(const char *base,
	char *ald_filenames[ASSET_TYPE_MAX][ALD_FILEMAX],
	int ald_count[ASSET_TYPE_MAX],
	char *afa_filenames[ASSET_TYPE_MAX])
{
	UDIR *dir = opendir_utf8(config.game_dir);
	if (!dir) {
		ERROR("Failed to open directory: %s", display_utf0(config.game_dir));
	}

	size_t base_len = strlen(base);
	int found = 0;
	char *d_name;

	while ((d_name = readdir_utf8(dir))) {
		if (strncasecmp(base, d_name, base_len))
			goto loop_next;
		const char *ext = file_extension(d_name);
		if (!ext)
			goto loop_next;
		if (!strcasecmp(ext, "ald")) {
			int dno = toupper((unsigned char)d_name[base_len+1]) - 'A';
			if (dno < 0 || dno >= ALD_FILEMAX) {
				WARNING("Invalid ALD index: %s", display_utf0(d_name));
				goto loop_next;
			}

			switch (d_name[base_len]) {
			case 'b':
			case 'B':
				ald_filenames[ASSET_BGM][dno] = path_join(config.game_dir, d_name);
				ald_count[ASSET_BGM] = max(ald_count[ASSET_BGM], dno+1);
				found++;
				break;
			case 'g':
			case 'G':
				ald_filenames[ASSET_CG][dno] = path_join(config.game_dir, d_name);
				ald_count[ASSET_CG] = max(ald_count[ASSET_CG], dno+1);
				found++;
				break;
			case 'w':
			case 'W':
				ald_filenames[ASSET_SOUND][dno] = path_join(config.game_dir, d_name);
				ald_count[ASSET_SOUND] = max(ald_count[ASSET_SOUND], dno+1);
				found++;
				break;
			case 'd':
			case 'D':
				ald_filenames[ASSET_DATA][dno] = path_join(config.game_dir, d_name);
				ald_count[ASSET_DATA] = max(ald_count[ASSET_DATA], dno+1);
				found++;
				break;
			default:
				WARNING("Unhandled ALD file: %s", display_utf0(d_name));
				break;
			}
		} else if (!strcasecmp(ext, "bgi")) {
			if (!config.bgi_path)
				config.bgi_path = path_join(config.game_dir, d_name);
		} else if (!strcasecmp(ext, "wai")) {
			if (!config.wai_path)
				config.wai_path = path_join(config.game_dir, d_name);
		} else if (!strcasecmp(ext, "ex")) {
			if (!config.ex_path)
				config.ex_path = path_join(config.game_dir, d_name);
		} else if (!strcasecmp(ext, "afa")) {
			const char *type = d_name + base_len;
			if (!strcasecmp(type, "BA.afa")) {
				afa_filenames[ASSET_BGM] = path_join(config.game_dir, d_name);
				found++;
			} else if (!strcasecmp(type, "WA.afa") || !strcasecmp(type, "Sound.afa")) {
				afa_filenames[ASSET_SOUND] = path_join(config.game_dir, d_name);
				found++;
			} else if (!strcasecmp(type, "Voice.afa")) {
				afa_filenames[ASSET_VOICE] = path_join(config.game_dir, d_name);
				found++;
			} else if (!strcasecmp(type, "CG.afa")) {
				afa_filenames[ASSET_CG] = path_join(config.game_dir, d_name);
				found++;
			} else if (!strcasecmp(type, "Flat.afa")) {
				afa_filenames[ASSET_FLAT] = path_join(config.game_dir, d_name);
				found++;
			} else if (!strcasecmp(type, "Pact.afa")) {
				afa_filenames[ASSET_PACT] = path_join(config.game_dir, d_name);
				found++;
			} else if (!strcasecmp(type, "AFF.afa")) {
				afa_filenames[ASSET_FLASH] = path_join(config.game_dir, d_name);
				found++;
			}
		} else if (!strcasecmp(ext, "fnl")) {
			if (!config.fnl_path)
				config.fnl_path = path_join(config.game_dir, d_name);
		}
	loop_next:
		free(d_name);
	}
	closedir_utf8(dir);
	return found;
}

static char *extract_archive_stem(const char *d_name)
{
	const char *ext = file_extension(d_name);
	if (!ext)
		return NULL;
	size_t nlen = strlen(d_name);
	if (!strcasecmp(ext, "ald") && nlen > 6) {
		size_t stem_len = nlen - 6; /* <stem><type><vol>.ald */
		char t = toupper((unsigned char)d_name[stem_len]);
		char v = toupper((unsigned char)d_name[stem_len + 1]);
		if ((t == 'B' || t == 'G' || t == 'W' || t == 'D') && v >= 'A' && v <= 'Z') {
			char *stem = xmalloc(stem_len + 1);
			memcpy(stem, d_name, stem_len);
			stem[stem_len] = '\0';
			return stem;
		}
	} else if (!strcasecmp(ext, "afa")) {
		static const char *const suffixes[] = {
			"BA.afa", "WA.afa", "Sound.afa", "Voice.afa",
			"CG.afa", "Flat.afa", "Pact.afa", "AFF.afa"
		};
		for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); i++) {
			size_t slen = strlen(suffixes[i]);
			if (nlen > slen && !strcasecmp(d_name + nlen - slen, suffixes[i])) {
				size_t stem_len = nlen - slen;
				char *stem = xmalloc(stem_len + 1);
				memcpy(stem, d_name, stem_len);
				stem[stem_len] = '\0';
				return stem;
			}
		}
	}
	return NULL;
}

static char *discover_fallback_archive_stem(void)
{
	UDIR *dir = opendir_utf8(config.game_dir);
	if (!dir)
		return NULL;

	struct stem_count {
		char *stem;
		int count;
	} *stems = NULL;
	size_t nr_stems = 0;

	char *d_name;
	while ((d_name = readdir_utf8(dir))) {
		char *stem = extract_archive_stem(d_name);
		free(d_name);
		if (!stem)
			continue;
		bool matched = false;
		for (size_t i = 0; i < nr_stems; i++) {
			if (!strcasecmp(stems[i].stem, stem)) {
				stems[i].count++;
				matched = true;
				break;
			}
		}
		if (!matched) {
			stems = xrealloc_array(stems, nr_stems, nr_stems + 1, sizeof(*stems));
			stems[nr_stems].stem = stem;
			stems[nr_stems].count = 1;
			nr_stems++;
		} else {
			free(stem);
		}
	}
	closedir_utf8(dir);

	char *best = NULL;
	int best_count = 0;
	for (size_t i = 0; i < nr_stems; i++) {
		if (stems[i].count > best_count ||
		    (stems[i].count == best_count && best && strcmp(stems[i].stem, best) < 0)) {
			best_count = stems[i].count;
			best = stems[i].stem;
		}
	}
	char *result = best ? strdup(best) : NULL;
	for (size_t i = 0; i < nr_stems; i++) {
		free(stems[i].stem);
	}
	free(stems);
	return result;
}

void asset_manager_init(void)
{
	char *ald_filenames[ASSET_TYPE_MAX][ALD_FILEMAX] = {0};
	int ald_count[ASSET_TYPE_MAX] = {0};
	char *afa_filenames[ASSET_TYPE_MAX] = {0};

	free(nspic_dir);
	nspic_dir = NULL;
	char *nspic_probe = gamedir_path_icase("NSPic");
	if (nspic_probe && is_directory(nspic_probe)) {
		nspic_dir = nspic_probe;
	} else {
		free(nspic_probe);
	}

	char *base = get_base_name(config.ain_filename);
	int found = scan_archives_for_base(base, ald_filenames, ald_count, afa_filenames);
	free(base);

	if (found == 0) {
		char *fallback_stem = discover_fallback_archive_stem();
		if (fallback_stem) {
			NOTICE("No archives matched AIN stem; using detected archive stem '%s'", fallback_stem);
			scan_archives_for_base(fallback_stem, ald_filenames, ald_count, afa_filenames);
			free(fallback_stem);
		}
	}

	// open ALD archives
	ald_init(ASSET_BGM, ald_filenames[ASSET_BGM], ald_count[ASSET_BGM]);
	ald_init(ASSET_SOUND, ald_filenames[ASSET_SOUND], ald_count[ASSET_SOUND]);
	ald_init(ASSET_VOICE, ald_filenames[ASSET_VOICE], ald_count[ASSET_VOICE]);
	ald_init(ASSET_CG, ald_filenames[ASSET_CG], ald_count[ASSET_CG]);
	ald_init(ASSET_FLAT, ald_filenames[ASSET_FLAT], ald_count[ASSET_FLAT]);
	ald_init(ASSET_PACT, ald_filenames[ASSET_PACT], ald_count[ASSET_PACT]);
	ald_init(ASSET_DATA, ald_filenames[ASSET_DATA], ald_count[ASSET_DATA]);
	ald_init(ASSET_FLASH, ald_filenames[ASSET_FLASH], ald_count[ASSET_FLASH]);

	// open AFA archives
	afa_init(ASSET_BGM, afa_filenames[ASSET_BGM]);
	afa_init(ASSET_SOUND, afa_filenames[ASSET_SOUND]);
	afa_init(ASSET_VOICE, afa_filenames[ASSET_VOICE]);
	afa_init(ASSET_CG, afa_filenames[ASSET_CG]);
	afa_init(ASSET_FLAT, afa_filenames[ASSET_FLAT]);
	afa_init(ASSET_PACT, afa_filenames[ASSET_PACT]);
	afa_init(ASSET_DATA, afa_filenames[ASSET_DATA]);
	afa_init(ASSET_FLASH, afa_filenames[ASSET_FLASH]);
}
