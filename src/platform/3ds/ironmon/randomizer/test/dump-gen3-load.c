/* ironmon-3ds: prints the same lines as tools/oracle/DumpGen3Load.java (real randomizer), from the C port.
 * Usage: dump-gen3-load <gen3_offsets.ini> <gba_english.tbl> <rom.gba>
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds. GPL-3.0-or-later.
 */
#include "../upr-alloc.h" // same allocator as the randomizer sources (strings they return are freed here)
#include "../upr-constants.h"
#include "../upr-gen3.h"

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
	if (size) *size = (size_t) n;
	return b;
}

static void logLine(const char* l) {
	fprintf(stderr, "%s\n", l);
}

static const char* d(double v, char* buf) { // Long.toHexString(Double.doubleToLongBits(v))
	uint64_t bits;
	memcpy(&bits, &v, 8);
	sprintf(buf, "%" PRIx64, bits);
	return buf;
}

static const char* en(const char* const* names, int32_t v) {
	return v < 0 ? "null" : names[v];
}

static const char* num(const struct UprPokemon* p, char* buf) {
	if (!p) return "null";
	sprintf(buf, "%d", p->number);
	return buf;
}

static const char* b(bool v) {
	return v ? "true" : "false";
}

int main(int argc, char** argv) {
	if (argc < 4) return 2;
	char* ini = readFile(argv[1], NULL);
	char* tbl = readFile(argv[2], NULL);
	size_t size;
	uint8_t* rom = (uint8_t*) readFile(argv[3], &size);
	struct UprGen3 g;
	if (!uprGen3Load(&g, rom, size, ini, tbl, logLine)) {
		printf("load failed\n");
		return 1;
	}
	char b1[32], b2[32], b3[32];
	printf("isRomHack %s\n", b(g.isRomHack));
	printf("pokedexCount %d\n", g.pokedexCount);
	printf("numRealPokemon %d\n", g.numRealPokemon);
	printf("internalToPokedex ");
	for (int32_t i = 0; i <= g.numInternalPokes; ++i) printf("%d,", g.internalToPokedex[i]);
	printf("\npokedexToInternal ");
	for (int32_t i = 0; i <= g.numInternalPokes; ++i) printf("%d,", g.pokedexToInternal[i]);
	printf("\n");
	for (int32_t i = 1; i <= g.numInternalPokes; ++i) {
		struct UprPokemon* p = g.pokesInternal[i];
		printf("poke %d name=%s number=%d types=%s/%s stats=%d,%d,%d,%d,%d,%d abilities=%d,%d,%d catchRate=%d growth=%s items=%d,%d,%d,%d gender=%d\n",
		       i, p->name, p->number, en(UPR_TYPE_NAMES, p->primaryType), en(UPR_TYPE_NAMES, p->secondaryType), p->hp, p->attack,
		       p->defense, p->speed, p->spatk, p->spdef, p->ability1, p->ability2, p->ability3, p->catchRate,
		       en(UPR_EXP_CURVE_NAMES, p->growthCurve), p->guaranteedHeldItem, p->commonHeldItem, p->rareHeldItem,
		       p->darkGrassHeldItem, p->genderRatio);
	}
	printf("pokemonList ");
	for (size_t i = 0; i < g.pokemonList.n; ++i) printf("%s,", num(g.pokemonList.v[i], b1));
	printf("\n");
	for (size_t i = 0; i < g.pokemonList.n; ++i) {
		struct UprPokemon* p = g.pokemonList.v[i];
		if (!p) continue;
		printf("evo %d from=[", p->number);
		for (size_t k = 0; k < p->evolutionsFrom.n; ++k) {
			struct UprEvolution* e = p->evolutionsFrom.v[k];
			printf("%s:%s:%d:%s ", num(e->to, b1), en(UPR_EVOLUTION_TYPE_NAMES, e->type), e->extraInfo, b(e->carryStats));
		}
		printf("] to=[");
		for (size_t k = 0; k < p->evolutionsTo.n; ++k) {
			struct UprEvolution* e = p->evolutionsTo.v[k];
			printf("%s:%s ", num(e->from, b1), en(UPR_EVOLUTION_TYPE_NAMES, e->type));
		}
		printf("]\n");
	}
	for (int32_t i = 1; i <= g.moveCount; ++i) {
		struct UprMove* m = g.moves[i];
		printf("move %d name=%s number=%d internalId=%d power=%d pp=%d hitratio=%s type=%s category=%s statChangeMoveType=%s statChanges=[",
		       i, m->name, m->number, m->internalId, m->power, m->pp, d(m->hitratio, b1), en(UPR_TYPE_NAMES, m->type),
		       en(UPR_MOVE_CATEGORY_NAMES, m->category), en(UPR_STAT_CHANGE_MOVE_TYPE_NAMES, m->statChangeMoveType));
		for (int k = 0; k < 3; ++k) {
			printf("%s:%d:%s ", en(UPR_STAT_CHANGE_TYPE_NAMES, m->statChanges[k].type), m->statChanges[k].stages,
			       d(m->statChanges[k].percentChance, b1));
		}
		printf("] statusMoveType=%s statusType=%s crit=%s statusChance=%s flinch=%s recoil=%d absorb=%d priority=%d contact=%s charge=%s recharge=%s punch=%s sound=%s trap=%s effect=%d target=%d hitCount=%s\n",
		       en(UPR_STATUS_MOVE_TYPE_NAMES, m->statusMoveType), en(UPR_STATUS_TYPE_NAMES, m->statusType),
		       en(UPR_CRITICAL_CHANCE_NAMES, m->criticalChance), d(m->statusPercentChance, b2), d(m->flinchPercentChance, b3),
		       m->recoilPercent, m->absorbPercent, m->priority, b(m->makesContact), b(m->isChargeMove), b(m->isRechargeMove),
		       b(m->isPunchMove), b(m->isSoundMove), b(m->isTrapMove), m->effectIndex, m->target, d(m->hitCount, b1));
	}
	printf("perfectAccuracy %d\n", g.perfectAccuracy);

	// ---- part 2
	const char* keys[] = { "WildPokemon", "MapHeaders", "MapLabels", "MapBankCount" };
	for (int k = 0; k < 4; ++k) printf("entry %s=%d\n", keys[k], uprEntryValue(&g.entry, keys[k]));
	size_t nSizes;
	const int32_t* sizes = uprEntryArray(&g.entry, "MapBankSizes", &nSizes);
	printf("MapBankSizes ");
	for (size_t i = 0; i < nSizes; ++i) printf("%d,", sizes[i]);
	printf("\n");
	for (int32_t i = 0; i <= UPR_Gen3Constants_highestAbilityIndex; ++i) printf("ability %d %s\n", i, g.abilityNames[i]);
	for (int32_t i = 0; i < g.itemNameCount; ++i) printf("item %d %s\n", i, g.itemNames[i]);
	const struct UprItemList* lists[] = { &g.allowedItems, &g.nonBadItems };
	const char* listNames[] = { "allowedItems", "nonBadItems" };
	for (int k = 0; k < 2; ++k) {
		printf("%s items=", listNames[k]);
		for (int32_t i = 0; i < lists[k]->length; ++i) putchar(lists[k]->items[i] ? '1' : '0');
		printf(" tms=");
		for (int32_t i = 0; i < lists[k]->length; ++i) putchar(lists[k]->tms[i] ? '1' : '0');
		printf("\n");
	}
	printf("actualCRC32 %lld\n", (long long) g.actualCRC32);
	uprGen3PreprocessMaps(&g);
	printf("itemOffs ");
	for (size_t i = 0; i < g.itemOffs.n; ++i) printf("%d,", g.itemOffs.v[i]);
	printf("\n");
	for (int32_t bnk = 0; bnk < g.mapBankCount; ++bnk)
		for (int32_t m = 0; m < sizes[bnk]; ++m) printf("map %d.%d %s\n", bnk, m, g.mapNames[bnk][m]);
	for (size_t k = 0; k < g.entry.nTmmt; ++k)
		printf("tmmt %d %s actualOffset=%d\n", g.entry.tmmt[k].number, b(g.entry.tmmt[k].isMoveTutor), g.entry.tmmt[k].actualOffset);
	return 0;
}
