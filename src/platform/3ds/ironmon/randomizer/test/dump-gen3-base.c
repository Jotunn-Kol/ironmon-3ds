/* ironmon-3ds: prints the same lines as tools/oracle/DumpGen3Base.java (real randomizer), from the C port, so the
 * two can be diffed. Usage: dump-gen3-base <gen3_offsets.ini> <gba_english.tbl> <rom.gba>
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds. GPL-3.0-or-later.
 */
#include "../upr-alloc.h" // same allocator as the randomizer sources (strings they return are freed here)
#include "../upr-gen3-base.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char* readFile(const char* path, size_t* size) {
	FILE* f = fopen(path, "rb");
	if (!f) {
		fprintf(stderr, "cannot open %s\n", path);
		exit(2);
	}
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	char* b = malloc((size_t) n + 1);
	if (fread(b, 1, (size_t) n, f) != (size_t) n) {
		exit(2);
	}
	b[n] = 0;
	fclose(f);
	if (size) {
		*size = (size_t) n;
	}
	return b;
}

static void logLine(const char* l) {
	fprintf(stderr, "%s\n", l);
}

static int cmpKey(const void* a, const void* b) {
	// Java TreeMap<String> order = String.compareTo = UTF-16 code unit order; keys here are ASCII
	return strcmp((*(const struct UprMapEntry* const*) a)->key, (*(const struct UprMapEntry* const*) b)->key);
}

static const struct UprMapEntry** sorted(const struct UprMap* m) {
	const struct UprMapEntry** v = malloc(sizeof(*v) * (m->n + 1));
	for (size_t i = 0; i < m->n; ++i) {
		v[i] = &m->e[i];
	}
	qsort(v, m->n, sizeof(*v), cmpKey);
	return v;
}

int main(int argc, char** argv) {
	if (argc < 4) {
		return 2;
	}
	struct UprRomEntryList roms;
	char* ini = readFile(argv[1], NULL);
	uprParseGen3Offsets(ini, &roms, logLine);
	printf("config.romEntries %zu\n", roms.n);
	for (size_t i = 0; i < roms.n; ++i) {
		struct UprRomEntry* re = &roms.e[i];
		if (strcmp(re->name, "Emerald (U)")) {
			continue;
		}
		printf("config.name %s\n", re->name);
		printf("config.romCode %s\n", re->romCode);
		printf("config.tableFile %s\n", re->tableFile);
		printf("config.version %d\n", re->version);
		printf("config.romType %d\n", re->romType);
		printf("config.copyStaticPokemon %s\n", re->copyStaticPokemon ? "true" : "false");
		printf("config.expectedCRC32 %" PRId64 "\n", re->expectedCRC32);
		const struct UprMapEntry** s = sorted(&re->entries);
		for (size_t k = 0; k < re->entries.n; ++k) printf("config.entry %s=%d\n", s[k]->key, s[k]->value);
		free(s);
		s = sorted(&re->arrayEntries);
		for (size_t k = 0; k < re->arrayEntries.n; ++k) {
			printf("config.array %s=", s[k]->key);
			for (size_t j = 0; j < s[k]->arrayLen; ++j) printf("%d,", s[k]->array[j]);
			printf("\n");
		}
		free(s);
		s = sorted(&re->strings);
		for (size_t k = 0; k < re->strings.n; ++k) printf("config.string %s=%s\n", s[k]->key, s[k]->string);
		free(s);
		s = sorted(&re->codeTweaks);
		for (size_t k = 0; k < re->codeTweaks.n; ++k) printf("config.tweak %s=%s\n", s[k]->key, s[k]->string);
		free(s);
		printf("config.staticPokemon %zu\n", re->nStatic);
		printf("config.roamingPokemon %zu\n", re->nRoaming);
		for (size_t k = 0; k < re->nTmmt; ++k) {
			struct UprTmmtText* t = &re->tmmt[k];
			printf("config.tmmt %d,%d,%d,%d,%d,%s,%s\n", t->number, t->mapBank, t->mapNumber, t->personNum, t->offsetInScript,
			       t->isMoveTutor ? "true" : "false", t->text);
		}
	}

	struct UprText text;
	char* tbl = readFile(argv[2], NULL);
	uprLoadTextTable(&text, tbl);
	size_t romSize;
	struct UprRom rom;
	rom.data = (uint8_t*) readFile(argv[3], &romSize);
	rom.size = romSize;

	const char* patterns[] = { "0348048009E00000FFFF0000", "80180068890B091808687047", "C078288030BC01BC00470000",
		                       "0448814208D0481C0004000C05E00000", "FFFF", "0000000000000000" };
	for (size_t p = 0; p < sizeof(patterns) / sizeof(*patterns); ++p) {
		struct UprIntList found = { 0 };
		uprFindMultiple(&rom, patterns[p], &found);
		long long sum = 0;
		char first[256] = "";
		for (size_t i = 0; i < found.n; ++i) {
			if (i < 8) snprintf(first + strlen(first), sizeof(first) - strlen(first), "%d,", found.v[i]);
			sum += found.v[i];
		}
		printf("search %s count=%zu sum=%lld first=%s\n", patterns[p], found.n, sum, first);
		uprIntListFree(&found);
	}

	// Pokemon names as Gen3RomHandler.loadPokemonNames reads them (Emerald: name table pointer at 0x144)
	struct UprRomEntry* em = NULL;
	for (size_t i = 0; i < roms.n; ++i) {
		if (!strcmp(roms.e[i].name, "Emerald (U)")) em = &roms.e[i];
	}
	int32_t offs = uprReadPointer(&rom, 0x144);
	int32_t nameLen = uprEntryValue(em, "PokemonNameLength");
	int32_t count = uprEntryValue(em, "PokemonCount");
	char** names = calloc((size_t) count + 1, sizeof(char*));
	for (int32_t i = 1; i <= count; ++i) {
		names[i] = uprReadString(&text, &rom, offs + i * nameLen, nameLen);
		printf("name %d %s\n", i, names[i]);
	}
	for (int32_t i = 1; i <= count; ++i) {
		size_t n;
		uint8_t* b = uprTranslateString(&text, names[i], &n);
		printf("encode %d ", i);
		for (size_t j = 0; j < n; ++j) printf("%02X", b[j]);
		printf("\n");
		free(b);
	}
	const char* extra[] = { "POKéMON", "Hello\\nWorld", "\\v01 got \\x10!", "♂♀…", "ABCxyz012" };
	for (size_t e = 0; e < sizeof(extra) / sizeof(*extra); ++e) {
		size_t n;
		uint8_t* b = uprTranslateString(&text, extra[e], &n);
		printf("encode x ");
		for (size_t j = 0; j < n; ++j) printf("%02X", b[j]);
		printf("\n");
		free(b);
	}
	return 0;
}
