/* ironmon-3ds: prints the same lines as tools/oracle/DumpGen3Get.java (real randomizer), from the C port.
 * Usage: dump-gen3-get <data dir> <rom.gba>   (data dir holds gen3_offsets.ini, gba_english.tbl, patches/)
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds. GPL-3.0-or-later.
 */
#include "../upr-alloc.h" // same allocator as the randomizer sources (strings they return are freed here)
#include "../upr-constants.h"
#include "../upr-gen3.h"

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

static const char* num(const struct UprPokemon* p, char* buf) {
	if (!p) return "null";
	sprintf(buf, "%d", (int) p->number);
	return buf;
}

static void printIntList(const struct UprIntList* l) { // Java List.toString: [a, b, c]
	printf("[");
	for (size_t i = 0; i < l->n; ++i) printf(i ? ", %d" : "%d", (int) l->v[i]);
	printf("]");
}

static int cmpInt(const void* a, const void* b) {
	return *(const int*) a - *(const int*) b;
}

static int64_t crc32(const uint8_t* d, size_t n) {
	uint32_t crc = 0xFFFFFFFFu;
	for (size_t i = 0; i < n; ++i) {
		crc ^= d[i];
		for (int k = 0; k < 8; ++k) crc = (crc & 1) ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
	}
	return (int64_t) (crc ^ 0xFFFFFFFFu);
}

int main(int argc, char** argv) {
	if (argc < 3) return 2;
	dataDir = argv[1];
	size_t size;
	char path[512];
	snprintf(path, sizeof(path), "%s/gen3_offsets.ini", dataDir);
	char* ini = (char*) readFile(path, NULL);
	snprintf(path, sizeof(path), "%s/gba_english.tbl", dataDir);
	char* tbl = (char*) readFile(path, NULL);
	uint8_t* rom = readFile(argv[2], &size);
	struct UprGen3 g;
	if (!uprGen3Load(&g, rom, size, ini, tbl, logLine)) {
		printf("load failed\n");
		return 1;
	}
	g.loadData = loadData;
	char b1[32], b2[32];
	char** names;
	int32_t n;
	uprGen3TrainerClassNames(&g, &names, &n);
	for (int32_t i = 0; i < n; ++i) printf("class %s\n", names[i]);
	uprGen3TrainerNames(&g, &names, &n);
	for (int32_t i = 0; i < n; ++i) printf("tname %s\n", names[i]);
	struct UprPtrList trainers;
	uprGen3GetTrainers(&g, &trainers);
	for (size_t i = 0; i < trainers.n; ++i) {
		struct UprTrainer* t = trainers.v[i];
		printf("trainer %d off=%d type=%d class=%d name=%s full=%s tag=%s multi=%d [", (int) t->index, (int) t->offset, (int) t->poketype,
		       (int) t->trainerclass, t->name, t->fullDisplayName, t->tag ? t->tag : "null", (int) t->multiBattleStatus);
		for (size_t k = 0; k < t->pokemon.n; ++k) {
			struct UprTrainerPokemon* tp = t->pokemon.v[k];
			printf("%s:%d:%d:%d:%d,%d,%d,%d ", num(tp->pokemon, b1), (int) tp->level, (int) tp->IVs, (int) tp->heldItem, (int) tp->moves[0],
			       (int) tp->moves[1], (int) tp->moves[2], (int) tp->moves[3]);
		}
		printf("]\n");
	}
	struct UprPtrList encs;
	uprGen3GetEncounters(&g, false, &encs);
	for (size_t i = 0; i < encs.n; ++i) {
		struct UprEncounterSet* es = encs.v[i];
		printf("encset rate=%d name=%s [", (int) es->rate, es->displayName);
		for (size_t k = 0; k < es->encounters.n; ++k) {
			struct UprEncounter* e = es->encounters.v[k];
			printf("%d-%d:%s ", (int) e->level, (int) e->maxLevel, num(e->pokemon, b1));
		}
		int banned[512];
		size_t nb = 0;
		for (size_t k = 0; k < es->bannedPokemon.n && nb < 512; ++k) banned[nb++] = (int) ((struct UprPokemon*) es->bannedPokemon.v[k])->number;
		qsort(banned, nb, sizeof(int), cmpInt);
		printf("] banned=[");
		for (size_t k = 0; k < nb; ++k) printf(k ? ", %d" : "%d", banned[k]);
		printf("]\n");
	}
	struct UprPtrList statics;
	uprGen3GetStaticPokemon(&g, &statics);
	for (size_t i = 0; i < statics.n; ++i) {
		struct UprStaticEncounter* se = statics.v[i];
		printf("static %s level=%d egg=%s linked=[", num(se->pkmn, b1), (int) se->level, se->isEgg ? "true" : "false");
		for (size_t k = 0; k < se->linkedEncounters.n; ++k) {
			struct UprStaticEncounter* l = se->linkedEncounters.v[k];
			printf("%s:%d ", num(l->pkmn, b2), (int) l->level);
		}
		printf("]\n");
	}
	struct UprPokemon* st[3];
	uprGen3GetStarters(&g, st);
	struct UprIntList items;
	uprGen3GetStarterHeldItems(&g, &items);
	printf("starters %s,", num(st[0], b1));
	printf("%s,", num(st[1], b1));
	printf("%s, items=", num(st[2], b1));
	printIntList(&items);
	printf("\n");
	struct UprMovesets ms;
	uprGen3GetMovesLearnt(&g, &ms);
	for (int32_t i = 0; i < ms.count; ++i) {
		if (!ms.list[i].present) continue;
		printf("moveset %d [", (int) i);
		for (size_t k = 0; k < ms.list[i].n; ++k) printf("%d:%d ", (int) ms.list[i].v[k].level, (int) ms.list[i].v[k].move);
		printf("]\n");
	}
	struct UprIntListMap egg;
	uprGen3GetEggMoves(&g, &egg);
	for (int32_t i = 0; i < egg.count; ++i) {
		if (!egg.present[i]) continue;
		printf("egg %d ", (int) i);
		printIntList(&egg.list[i]);
		printf("\n");
	}
	struct UprIntList tms;
	uprGen3GetTMMoves(&g, &tms);
	printf("tms ");
	printIntList(&tms);
	printf("\n");
	struct UprCompat compat;
	uprGen3GetTMHMCompatibility(&g, &compat);
	for (int32_t i = 0; i < compat.count; ++i) {
		if (!compat.flags[i]) continue;
		printf("compat %d ", (int) i);
		for (int32_t k = 0; k < compat.width; ++k) putchar(compat.flags[i][k] ? '1' : '0');
		printf("\n");
	}
	struct UprIntList tutors;
	uprGen3GetMoveTutorMoves(&g, &tutors);
	printf("tutors ");
	printIntList(&tutors);
	printf("\n");
	struct UprPtrList trades;
	uprGen3GetIngameTrades(&g, &trades);
	for (size_t i = 0; i < trades.n; ++i) {
		struct UprIngameTrade* t = trades.v[i];
		printf("trade nick=%s given=%s ivs=", t->nickname, num(t->givenPokemon, b1));
		for (int k = 0; k < 6; ++k) printf("%d,", (int) t->ivs[k]);
		printf(" otId=%d item=%d ot=%s requested=%s\n", (int) t->otId, (int) t->item, t->otName, num(t->requestedPokemon, b2));
	}
	struct UprIntList fi, ftm;
	uprGen3GetRegularFieldItems(&g, &fi);
	uprGen3GetCurrentFieldTMs(&g, &ftm);
	printf("fieldItems ");
	printIntList(&fi);
	printf("\nfieldTMs ");
	printIntList(&ftm);
	printf("\n");
	struct UprPtrList pickups;
	uprGen3GetPickupItems(&g, &pickups);
	for (size_t i = 0; i < pickups.n; ++i) {
		struct UprPickupItem* p = pickups.v[i];
		printf("pickup %d ", (int) p->item);
		for (int k = 0; k < 10; ++k) printf("%d,", (int) p->probabilities[k]);
		printf("\n");
	}
	printf("romCRC32 %lld\n", (long long) crc32(g.rom.data, g.rom.size));
	return 0;
}
