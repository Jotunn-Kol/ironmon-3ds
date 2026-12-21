/* ironmon-3ds: the player's games on the SD card. See games.h.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "games.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define IRONMON_TRACKER_DIR "/ironmon/Ironmon-Tracker"

bool ironmonRomCode(const char* path, char code[5]) {
	FILE* f = fopen(path, "rb");
	if (!f) {
		return false;
	}
	bool ok = fseek(f, 0xAC, SEEK_SET) == 0 && fread(code, 1, 4, f) == 4;
	fclose(f);
	code[ok ? 4 : 0] = '\0';
	return ok;
}

int ironmonGameKind(const char* code) {
	if (!code || strlen(code) < 3) return IRONMON_GAME_OTHER;
	if (!strncmp(code, "BPE", 3)) return IRONMON_GAME_EMERALD;
	if (!strncmp(code, "BPR", 3)) return IRONMON_GAME_FIRERED;
	if (!strncmp(code, "BPG", 3)) return IRONMON_GAME_LEAFGREEN;
	if (!strncmp(code, "AXV", 3)) return IRONMON_GAME_RUBY;
	if (!strncmp(code, "AXP", 3)) return IRONMON_GAME_SAPPHIRE;
	return IRONMON_GAME_OTHER;
}

const char* ironmonGameTitle(int kind) {
	switch (kind) {
	case IRONMON_GAME_EMERALD: return "Emerald";
	case IRONMON_GAME_FIRERED: return "FireRed";
	case IRONMON_GAME_LEAFGREEN: return "LeafGreen";
	case IRONMON_GAME_RUBY: return "Ruby";
	case IRONMON_GAME_SAPPHIRE: return "Sapphire";
	default: return "GBA game";
	}
}

const char* ironmonGameProfileName(int kind) {
	switch (kind) {
	case IRONMON_GAME_EMERALD: return "Emerald Kaizo (official)";
	case IRONMON_GAME_FIRERED: return "FireRed Kaizo (official)";
	case IRONMON_GAME_LEAFGREEN: return "LeafGreen Kaizo (official)";
	// No official Ruby/Sapphire string: Emerald's (Kol, 2026-12-20), boosted once like Emerald
	case IRONMON_GAME_RUBY: return "Ruby Kaizo (Emerald settings)";
	case IRONMON_GAME_SAPPHIRE: return "Sapphire Kaizo (Emerald settings)";
	default: return NULL;
	}
}

static bool _addGame(struct IronmonGame* out, int* n, int max, const char* path) {
	if (*n >= max) return false;
	struct IronmonGame* g = &out[*n];
	snprintf(g->path, sizeof(g->path), "%s", path);
	if (!ironmonRomCode(path, g->code)) return false;
	g->kind = ironmonGameKind(g->code);
	++*n;
	return true;
}

static int _cmpName(const void* a, const void* b) {
	return strcasecmp(*(char* const*) a, *(char* const*) b);
}

int ironmonGamesList(struct IronmonGame* out, int max) {
	int n = 0;
	struct stat st;
	if (stat(IRONMON_LEGACY_BOOT_ROM, &st) == 0) {
		_addGame(out, &n, max, IRONMON_LEGACY_BOOT_ROM);
	}
	DIR* dir = opendir(IRONMON_GAMES_DIR);
	if (!dir) {
		return n;
	}
	char* names[IRONMON_GAMES_MAX];
	int count = 0;
	struct dirent* e;
	while ((e = readdir(dir)) && count < IRONMON_GAMES_MAX) {
		size_t len = strlen(e->d_name);
		if (len > 4 && !strcasecmp(e->d_name + len - 4, ".gba") && e->d_name[0] != '.') {
			names[count++] = strdup(e->d_name);
		}
	}
	closedir(dir);
	qsort(names, (size_t) count, sizeof(char*), _cmpName);
	for (int i = 0; i < count; ++i) {
		char path[256];
		snprintf(path, sizeof(path), IRONMON_GAMES_DIR "/%s", names[i]);
		_addGame(out, &n, max, path);
		free(names[i]);
	}
	return n;
}

// Before per-game records there was one: /ironmon/current-rom.txt (the last seed of any game).
#define IRONMON_LEGACY_CURRENT_FILE "/ironmon/current-rom.txt"

bool ironmonGameCurrentSeed(const char* code, char* out, size_t n) {
	char file[64];
	snprintf(file, sizeof(file), IRONMON_CURRENT_DIR "/%s.txt", code);
	FILE* f = fopen(file, "r");
	if (!f) {
		// older installs: use the single record if it is a seed of this game
		f = fopen(IRONMON_LEGACY_CURRENT_FILE, "r");
		if (!f) {
			const char* profile = ironmonGameProfileName(ironmonGameKind(code));
			char seedCode[5];
			if (!profile) return false;
			snprintf(out, n, IRONMON_TRACKER_DIR "/%s AutoRandomized.gba", profile);
			return ironmonRomCode(out, seedCode) && !strcmp(seedCode, code);
		}
		bool ok = fgets(out, (int) n, f) != NULL;
		fclose(f);
		if (!ok) return false;
		out[strcspn(out, "\r\n")] = '\0';
		char seedCode[5];
		if (out[0] == '/' && ironmonRomCode(out, seedCode) && !strcmp(seedCode, code)) {
			return true;
		}
		// else the tracker's own output for this game's New Run profile, if it is there
		const char* profile = ironmonGameProfileName(ironmonGameKind(code));
		if (!profile) return false;
		snprintf(out, n, IRONMON_TRACKER_DIR "/%s AutoRandomized.gba", profile);
		return ironmonRomCode(out, seedCode) && !strcmp(seedCode, code);
	}
	bool ok = fgets(out, (int) n, f) != NULL;
	fclose(f);
	if (!ok) return false;
	out[strcspn(out, "\r\n")] = '\0';
	struct stat st;
	return out[0] == '/' && stat(out, &st) == 0;
}

void ironmonGameSetCurrentSeed(const char* code, const char* path) {
	if (!code || !code[0]) return;
	mkdir(IRONMON_CURRENT_DIR, 0777);
	char file[64];
	snprintf(file, sizeof(file), IRONMON_CURRENT_DIR "/%s.txt", code);
	FILE* f = fopen(file, "w");
	if (f) {
		fputs(path, f);
		fclose(f);
	}
}

int ironmonGameAttempts(int kind) {
	const char* profile = ironmonGameProfileName(kind);
	if (!profile) return -1;
	char file[160];
	snprintf(file, sizeof(file), IRONMON_TRACKER_DIR "/%s Attempts.txt", profile);
	FILE* f = fopen(file, "r");
	if (!f) return -1;
	int v = -1;
	if (fscanf(f, "%d", &v) != 1) v = -1;
	fclose(f);
	return v;
}

void ironmonGameBootPath(const struct IronmonGame* g, char* out, size_t n) {
	if (!ironmonGameCurrentSeed(g->code, out, n)) {
		snprintf(out, n, "%s", g->path);
	}
}

void ironmonGamesMigrate(void) {
	// One-time: the single /ironmon/current-rom.txt of older versions becomes its game's /ironmon/current record
	char path[256];
	FILE* f = fopen(IRONMON_LEGACY_CURRENT_FILE, "r");
	if (!f) return;
	bool ok = fgets(path, sizeof(path), f) != NULL;
	fclose(f);
	if (!ok) return;
	path[strcspn(path, "\r\n")] = '\0';
	char code[5], file[64];
	if (path[0] != '/' || !ironmonRomCode(path, code)) return;
	snprintf(file, sizeof(file), IRONMON_CURRENT_DIR "/%s.txt", code);
	struct stat st;
	if (stat(file, &st) != 0) {
		ironmonGameSetCurrentSeed(code, path);
	}
}
