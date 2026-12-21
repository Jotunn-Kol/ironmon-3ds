/* ironmon-3ds: runs the C randomizer like tools/oracle/SeededCut.java runs the jar.
 * Usage: run-randomizer <data dir> <settings.rnqs> <input.gba> <output.gba> <seed> <K>
 * Writes <output.gba> and <output.gba>.log; prints "RNG Calls: N" and any steps the port does not have yet.
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds. GPL-3.0-or-later.
 */
#include "../upr-alloc.h" // same allocator as the randomizer sources (strings they return are freed here)
#include "../upr-randomizer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char* dataDir;

static uint8_t* readFile(const char* path, size_t* size) {
	FILE* f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t* b = malloc((size_t) n + 1);
	if (fread(b, 1, (size_t) n, f) != (size_t) n) exit(2);
	b[n] = 0;
	fclose(f);
	if (size) *size = (size_t) n;
	return b;
}

static const uint8_t* loadData(const char* name, size_t* size) {
	char path[512];
	snprintf(path, sizeof(path), "%s/%s", dataDir, name);
	return readFile(path, size);
}

static void logLine(const char* l) {
	fprintf(stderr, "%s\n", l);
}

int main(int argc, char** argv) {
	if (argc < 7) return 2;
	dataDir = argv[1];
	size_t n;
	uint8_t* settingsFile = readFile(argv[2], &n);
	struct UprSettings settings;
	const char* err = NULL;
	if (!settingsFile || !uprSettingsRead(&settings, settingsFile, n, &err)) {
		printf("settings: %s\n", err ? err : "cannot read");
		return 1;
	}
	uprSettingsCut(&settings, atoi(argv[6]));
	char path[512];
	snprintf(path, sizeof(path), "%s/gen3_offsets.ini", dataDir);
	char* ini = (char*) readFile(path, NULL);
	snprintf(path, sizeof(path), "%s/gba_english.tbl", dataDir);
	char* tbl = (char*) readFile(path, NULL);
	uint8_t* rom = readFile(argv[3], &n);
	struct UprGen3 g;
	if (!uprGen3Load(&g, rom, n, ini, tbl, logLine)) {
		printf("ROM not supported\n");
		return 1;
	}
	g.loadData = loadData;
	struct UprRandomizer r;
	memset(&r, 0, sizeof(r));
	r.settings = &settings;
	r.rh = &g;
	const char* slash = strrchr(argv[3], '/');
	r.romFileName = slash ? slash + 1 : argv[3];
	uprRandomize(&r, strtoll(argv[5], NULL, 10));
	if (r.failed) {
		printf("FAILED: %s\n", r.failure);
		return 4;
	}
	FILE* f = fopen(argv[4], "wb");
	fwrite(g.rom.data, 1, g.rom.size, f);
	fclose(f);
	snprintf(path, sizeof(path), "%s.log", argv[4]);
	f = fopen(path, "wb");
	fwrite(r.log.s, 1, r.log.n, f);
	fclose(f);
	printf("RNG Calls: %lld\n", (long long) (r.calls + r.cosmeticCalls));
	for (int i = 0; i < r.nUnported; ++i) printf("UNPORTED: %s\n", r.unported[i]);
	return r.nUnported ? 3 : 0;
}
