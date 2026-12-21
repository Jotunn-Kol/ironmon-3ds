/* ironmon-3ds: randomizer port: randomization steps (AbstractRomHandler / Gen3RomHandler), in Randomizer order.
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds.
 * This program is free software: you can redistribute it and/or modify it under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. This program is distributed WITHOUT ANY WARRANTY; see <https://www.gnu.org/licenses/>.
 */
#include "upr-alloc.h" // first: tracked allocations (see upr-alloc.h)
#include "upr-steps.h"
#include "upr-constants.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define C3(name) UPR_Gen3Constants_##name

// ---------------------------------------------------------------- shared helpers

// ItemList.randomNonTM(random)
int32_t uprRandomNonTM(struct UprRandomizer* r, const struct UprItemList* l) {
	int32_t chosen = 0;
	while (!l->items[chosen] || l->tms[chosen]) {
		chosen = uprNextInt(r, l->length);
	}
	return chosen;
}

// ItemList.randomItem(random)
int32_t uprRandomItem(struct UprRandomizer* r, const struct UprItemList* l) {
	int32_t chosen = 0;
	while (!l->items[chosen]) {
		chosen = uprNextInt(r, l->length);
	}
	return chosen;
}

// Gen3RomHandler.randomPokemonLimited
static struct UprPokemon* _randomPokemonLimited(struct UprRandomizer* r, int32_t maxValue, bool blockNonMales) {
	struct UprGen3* g = r->rh;
	struct UprPtrList valid = { 0 };
	for (size_t i = 0; i < r->mainPokemonList.n; ++i) {
		struct UprPokemon* pk = r->mainPokemonList.v[i];
		if (g->pokedexToInternal[pk->number] <= maxValue && (!blockNonMales || pk->genderRatio <= 0xFD)) {
			uprPtrListAdd(&valid, pk);
		}
	}
	struct UprPokemon* result = NULL;
	if (valid.n) {
		result = valid.v[uprNextInt(r, (int32_t) valid.n)];
	}
	uprPtrListFree(&valid);
	return result;
}

// Gen3RomHandler.pointerToHexString
static void _pointerToHexString(int32_t pointer, char out[9]) {
	char hex[9];
	snprintf(hex, sizeof(hex), "%08X", (unsigned) ((uint32_t) pointer + 0x08000000u));
	const int order[8] = { 6, 7, 4, 5, 2, 3, 0, 1 };
	for (int i = 0; i < 8; ++i) out[i] = hex[order[i]];
	out[8] = '\0';
}

// ---------------------------------------------------------------- misc tweaks (step 1)

enum { // MiscTweak values
	MT_FASTEST_TEXT = 1 << 3,
	MT_RUNNING_SHOES_INDOORS = 1 << 4,
	MT_RANDOMIZE_PC_POTION = 1 << 5,
	MT_NATIONAL_DEX_AT_START = 1 << 7,
	MT_UPDATE_TYPE_EFFECTIVENESS = 1 << 8,
	MT_LOWER_CASE_POKEMON_NAMES = 1 << 10,
	MT_RANDOMIZE_CATCHING_TUTORIAL = 1 << 11,
	MT_BAN_LUCKY_EGG = 1 << 12,
	MT_BAN_BIG_MANIAC_ITEMS = 1 << 14,
	MT_BALANCE_STATIC_LEVELS = 1 << 16,
	MT_RUN_WITHOUT_RUNNING_SHOES = 1 << 18,
};

static int32_t _miscTweaksAvailable(struct UprGen3* g);

int32_t uprMiscTweaksAvailable(struct UprGen3* g) {
	return _miscTweaksAvailable(g);
}

static int32_t _miscTweaksAvailable(struct UprGen3* g) {
	int32_t a = MT_LOWER_CASE_POKEMON_NAMES | MT_NATIONAL_DEX_AT_START | MT_UPDATE_TYPE_EFFECTIVENESS;
	if (uprEntryValue(&g->entry, "RunIndoorsTweakOffset") > 0) a |= MT_RUNNING_SHOES_INDOORS;
	if (uprEntryValue(&g->entry, "TextSpeedValuesOffset") > 0 || uprEntryTweak(&g->entry, "InstantTextTweak")) a |= MT_FASTEST_TEXT;
	if (uprEntryValue(&g->entry, "CatchingTutorialOpponentMonOffset") > 0 || uprEntryValue(&g->entry, "CatchingTutorialPlayerMonOffset") > 0) {
		a |= MT_RANDOMIZE_CATCHING_TUTORIAL;
	}
	if (uprEntryValue(&g->entry, "PCPotionOffset") != 0) a |= MT_RANDOMIZE_PC_POTION;
	a |= MT_BAN_LUCKY_EGG | MT_RUN_WITHOUT_RUNNING_SHOES;
	if (g->entry.romType == UPR_ROMTYPE_FRLG) a |= MT_BALANCE_STATIC_LEVELS;
	return a;
}

static void _patchForNationalDex(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	int32_t fso = uprEntryValue(&g->entry, "FreeSpace");
	if (g->entry.romType == UPR_ROMTYPE_FRLG) {
		// Gen3RomHandler.patchForNationalDex, FRLG branch
		int32_t pkDexOffset = uprFind(&g->rom, C3(frlgPokedexScriptIdentifier));
		if (pkDexOffset < 0) return;
		int32_t writeSpace = uprFreeSpaceFinder(&g->rom, (uint8_t) C3(freeSpaceByte), 10, fso, true);
		if (writeSpace < fso) return;
		g->rom.data[pkDexOffset] = 4;
		uprWritePointer(&g->rom, pkDexOffset + 1, writeSpace);
		g->rom.data[pkDexOffset + 5] = 0; // NOP
		uprWriteHexString(&g->rom, C3(frlgNatDexScript), writeSpace);
		// people using the national dex flag -> "beaten E4/Gary once" flag check
		struct UprIntList checks = { 0 };
		uprFindMultiple(&g->rom, C3(frlgNatDexFlagChecker), &checks);
		for (size_t i = 0; i < checks.n; ++i) uprWriteHexString(&g->rom, C3(frlgE4FlagChecker), checks.v[i]);
		uprIntListFree(&checks);
		int32_t oakLab = uprFind(&g->rom, C3(frlgOaksLabKantoDexChecker));
		if (oakLab > 0) uprWriteHexString(&g->rom, C3(frlgOaksLabFix), oakLab);
		int32_t oakHouse = uprFind(&g->rom, C3(frlgOakOutsideHouseCheck));
		if (oakHouse > 0) uprWriteHexString(&g->rom, C3(frlgOakOutsideHouseFix), oakHouse);
		int32_t oakAide = uprFind(&g->rom, C3(frlgOakAideCheckPrefix));
		if (oakAide > 0) {
			oakAide += (int32_t) strlen(C3(frlgOakAideCheckPrefix)) / 2; // it was a prefix
			g->rom.data[oakAide + 1] = 0xE0; // bne -> unconditional branch: always use the National Dex
		}
		return;
	}
	if (g->entry.romType == UPR_ROMTYPE_RUBY || g->entry.romType == UPR_ROMTYPE_SAPP) {
		// Gen3RomHandler.patchForNationalDex, Ruby/Sapphire branch
		int32_t pkDexOffset = uprFind(&g->rom, C3(rsPokedexScriptIdentifier));
		if (pkDexOffset < 0) return;
		int32_t textPointer = uprReadPointer(&g->rom, pkDexOffset - 4);
		int32_t realScriptLocation = pkDexOffset - 8;
		char hexRs[9];
		_pointerToHexString(realScriptLocation, hexRs);
		int32_t pointerLocToScript = uprFind(&g->rom, hexRs);
		if (pointerLocToScript < 0) return;
		int32_t writeSpace = uprFreeSpaceFinder(&g->rom, (uint8_t) C3(freeSpaceByte), 44, fso, true);
		if (writeSpace < fso) return;
		uprWritePointer(&g->rom, pointerLocToScript, writeSpace);
		uprWriteHexString(&g->rom, C3(rsNatDexScriptPart1), writeSpace);
		uprWritePointer(&g->rom, writeSpace + 4, textPointer);
		uprWriteHexString(&g->rom, C3(rsNatDexScriptPart2), writeSpace + 8);
		return;
	}
	int32_t pkDexOffset = uprFind(&g->rom, C3(ePokedexScriptIdentifier));
	if (pkDexOffset < 0) return; // "Patch unsuccessful." goes to the handler log, which the CLI does not have
	int32_t textPointer = uprReadPointer(&g->rom, pkDexOffset - 4);
	int32_t realScriptLocation = pkDexOffset - 8;
	char hex[9];
	_pointerToHexString(realScriptLocation, hex);
	int32_t pointerLocToScript = uprFind(&g->rom, hex);
	if (pointerLocToScript < 0) return;
	int32_t writeSpace = uprFreeSpaceFinder(&g->rom, (uint8_t) C3(freeSpaceByte), 27, fso, true);
	if (writeSpace < fso) return;
	uprWritePointer(&g->rom, pointerLocToScript, writeSpace);
	uprWriteHexString(&g->rom, C3(eNatDexScriptPart1), writeSpace);
	uprWritePointer(&g->rom, writeSpace + 4, textPointer);
	uprWriteHexString(&g->rom, C3(eNatDexScriptPart2), writeSpace + 8);
}

static void _writeMonCommand(struct UprGen3* g, int32_t offset, int32_t value) {
	uint8_t* rom = g->rom.data;
	if (value > 255) {
		rom[offset] = 0xFF;
		rom[offset + 1] = C3(gbaSetRxOpcode) | C3(gbaR1);
		rom[offset + 2] = (uint8_t) (value - 0xFF);
		rom[offset + 3] = C3(gbaAddRxOpcode) | C3(gbaR1);
	} else {
		rom[offset] = (uint8_t) value;
		rom[offset + 1] = C3(gbaSetRxOpcode) | C3(gbaR1);
		uprWriteWord(&g->rom, offset + 2, C3(gbaNopOpcode));
	}
}

static void _randomizeCatchingTutorial(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	if (uprEntryValue(&g->entry, "CatchingTutorialOpponentMonOffset") > 0) {
		int32_t oppOffset = uprEntryValue(&g->entry, "CatchingTutorialOpponentMonOffset");
		if (g->entry.romType == UPR_ROMTYPE_FRLG) {
			struct UprPokemon* opp = _randomPokemonLimited(r, 255, true);
			if (opp) {
				g->rom.data[oppOffset] = (uint8_t) g->pokedexToInternal[opp->number];
				g->rom.data[oppOffset + 1] = C3(gbaSetRxOpcode) | C3(gbaR1);
			}
		} else {
			struct UprPokemon* opp = _randomPokemonLimited(r, 510, true);
			if (opp) _writeMonCommand(g, oppOffset, g->pokedexToInternal[opp->number]);
		}
	}
	if (uprEntryValue(&g->entry, "CatchingTutorialPlayerMonOffset") > 0) {
		int32_t playerOffset = uprEntryValue(&g->entry, "CatchingTutorialPlayerMonOffset");
		struct UprPokemon* mon = _randomPokemonLimited(r, 510, false);
		if (mon) _writeMonCommand(g, playerOffset, g->pokedexToInternal[mon->number]);
	}
}

static void _applyMiscTweak(struct UprRandomizer* r, int32_t tweak) {
	struct UprGen3* g = r->rh;
	switch (tweak) {
	case MT_RUNNING_SHOES_INDOORS:
		if (uprEntryValue(&g->entry, "RunIndoorsTweakOffset") != 0) g->rom.data[uprEntryValue(&g->entry, "RunIndoorsTweakOffset")] = 0x00;
		break;
	case MT_FASTEST_TEXT:
		if (uprEntryTweak(&g->entry, "InstantTextTweak")) {
			if (!uprApplyPatch(g, uprEntryTweak(&g->entry, "InstantTextTweak"))) _unportedStep(r, "InstantTextTweak patch failed");
		} else if (uprEntryValue(&g->entry, "TextSpeedValuesOffset") > 0) {
			int32_t o = uprEntryValue(&g->entry, "TextSpeedValuesOffset");
			g->rom.data[o] = 4;
			g->rom.data[o + 1] = 1;
			g->rom.data[o + 2] = 0;
		}
		break;
	case MT_LOWER_CASE_POKEMON_NAMES:
		_unportedStep(r, "applyCamelCaseNames");
		break;
	case MT_NATIONAL_DEX_AT_START:
		_patchForNationalDex(r);
		break;
	case MT_RANDOMIZE_CATCHING_TUTORIAL:
		_randomizeCatchingTutorial(r);
		break;
	case MT_BAN_LUCKY_EGG:
		uprItemListBanSingle(&g->allowedItems, UPR_Gen3Items_luckyEgg);
		uprItemListBanSingle(&g->nonBadItems, UPR_Gen3Items_luckyEgg);
		break;
	case MT_RANDOMIZE_PC_POTION:
		if (uprEntryValue(&g->entry, "PCPotionOffset") != 0) {
			uprWriteWord(&g->rom, uprEntryValue(&g->entry, "PCPotionOffset"), uprRandomNonTM(r, &g->nonBadItems));
		}
		break;
	case MT_RUN_WITHOUT_RUNNING_SHOES: {
		const char* prefix = g->entry.romType == UPR_ROMTYPE_FRLG ? C3(runningShoesCheckPrefixFRLG)
		                     : (g->entry.romType == UPR_ROMTYPE_EM ? C3(runningShoesCheckPrefixE) : C3(runningShoesCheckPrefixRS));
		int32_t offset = uprFind(&g->rom, prefix);
		if (offset != 0) uprWriteWord(&g->rom, offset + 0x12, 0); // the Java checks != 0, so -1/-2 also write (at 0x11/0x10)
		break;
	}
	case MT_BALANCE_STATIC_LEVELS: {
		size_t n = 0;
		const int32_t* offs = uprEntryArray(&g->entry, "FossilLevelOffsets", &n);
		for (size_t i = 0; offs && i < n; ++i) uprWriteWord(&g->rom, offs[i], 30);
		break;
	}
	case MT_UPDATE_TYPE_EFFECTIVENESS:
		_unportedStep(r, "updateTypeEffectiveness");
		break;
	}
}

// ---------------------------------------------------------------- step 2: standardizeEXPCurves

static bool _inList(const int32_t* l, int n, int32_t v) {
	for (int i = 0; i < n; ++i) if (l[i] == v) return true;
	return false;
}

void uprStandardizeEXPCurves(struct UprRandomizer* r) {
	struct UprSettings* s = r->settings;
	struct UprGen3* g = r->rh;
	int32_t expCurve = s->selectedEXPCurve;
	for (size_t i = 0; i < g->pokemonList.n; ++i) { // getPokemonInclFormes (Gen 3: getPokemon)
		struct UprPokemon* p = g->pokemonList.v[i];
		if (!p) continue;
		if (s->expCurveMod == UPR_SET_ExpCurveMod_LEGENDARIES) {
			p->growthCurve = uprIsLegendary(p) ? UPR_EXP_CURVE_SLOW : expCurve;
		} else if (s->expCurveMod == UPR_SET_ExpCurveMod_STRONG_LEGENDARIES) {
			p->growthCurve = _inList(UPR_Pokemon_strongLegendaries, UPR_Pokemon_strongLegendaries_LEN, p->number) ? UPR_EXP_CURVE_SLOW : expCurve;
		} else if (s->expCurveMod == UPR_SET_ExpCurveMod_ALL) {
			p->growthCurve = expCurve;
		}
	}
}

// ---------------------------------------------------------------- step 3: randomizeWildHeldItems

static void _commonAndRare(struct UprRandomizer* r, struct UprPokemon* pk, const struct UprItemList* items) {
	pk->commonHeldItem = uprRandomItem(r, items);
	pk->rareHeldItem = uprRandomItem(r, items);
	while (pk->rareHeldItem == pk->commonHeldItem) {
		pk->rareHeldItem = uprRandomItem(r, items);
	}
}

void uprRandomizeWildHeldItems(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	const struct UprItemList* items = r->settings->banBadRandomWildPokemonHeldItems ? &g->nonBadItems : &g->allowedItems;
	for (size_t i = 0; i < g->pokemonList.n; ++i) { // allPokemonInclFormesWithoutNull
		struct UprPokemon* pk = g->pokemonList.v[i];
		if (!pk) continue;
		if (pk->guaranteedHeldItem == -1 && pk->commonHeldItem == -1 && pk->rareHeldItem == -1 && pk->darkGrassHeldItem == -1) {
			return;
		}
		bool canHaveDarkGrass = pk->darkGrassHeldItem != -1;
		if (pk->guaranteedHeldItem != -1) {
			if (pk->guaranteedHeldItem > 0) {
				double decision = uprNextDouble(r);
				if (decision < 0.9) {
					canHaveDarkGrass = false;
					pk->guaranteedHeldItem = uprRandomItem(r, items);
				} else {
					pk->guaranteedHeldItem = 0;
					_commonAndRare(r, pk, items);
				}
			} else {
				double decision = uprNextDouble(r);
				if (decision < 0.5) {
					pk->commonHeldItem = 0;
					pk->rareHeldItem = 0;
				} else if (decision < 0.65) {
					pk->commonHeldItem = 0;
					pk->rareHeldItem = uprRandomItem(r, items);
				} else if (decision < 0.8) {
					pk->commonHeldItem = uprRandomItem(r, items);
					pk->rareHeldItem = 0;
				} else if (decision < 0.95) {
					_commonAndRare(r, pk, items);
				} else {
					canHaveDarkGrass = false;
					pk->guaranteedHeldItem = uprRandomItem(r, items);
					pk->commonHeldItem = 0;
					pk->rareHeldItem = 0;
				}
			}
		} else {
			double decision = uprNextDouble(r);
			if (decision < 0.5) {
				pk->commonHeldItem = 0;
				pk->rareHeldItem = 0;
			} else if (decision < 0.65) {
				pk->commonHeldItem = 0;
				pk->rareHeldItem = uprRandomItem(r, items);
			} else if (decision < 0.8) {
				pk->commonHeldItem = uprRandomItem(r, items);
				pk->rareHeldItem = 0;
			} else {
				_commonAndRare(r, pk, items);
			}
		}
		if (canHaveDarkGrass) {
			double dg = uprNextDouble(r);
			pk->darkGrassHeldItem = dg < 0.5 ? uprRandomItem(r, items) : 0;
		} else if (pk->darkGrassHeldItem != -1) {
			pk->darkGrassHeldItem = 0;
		}
	}
}

// ---------------------------------------------------------------- step 4: randomizeEvolutions

int32_t uprShuffleNextInt(void* r, int32_t bound) {
	return uprNextInt(r, bound);
}

static struct UprEvolution* _evoNew(struct UprPokemon* from, struct UprPokemon* to, bool carryStats, int32_t type, int32_t extra) {
	struct UprEvolution* e = calloc(1, sizeof(*e));
	e->from = from;
	e->to = to;
	e->carryStats = carryStats;
	e->type = type;
	e->extraInfo = extra;
	e->formeSuffix = "";
	return e;
}

// List<Evolution>.remove(Object): removes the first element equal to e (same from, to and type)
static void _removeEvoEqual(struct UprPtrList* l, const struct UprEvolution* e) {
	for (size_t i = 0; i < l->n; ++i) {
		struct UprEvolution* o = l->v[i];
		if (o->from == e->from && o->to == e->to && o->type == e->type) {
			memmove(&l->v[i], &l->v[i + 1], sizeof(void*) * (l->n - i - 1));
			--l->n;
			return;
		}
	}
}

static void _removePtr(struct UprPtrList* l, const void* p) { // remove first occurrence
	for (size_t i = 0; i < l->n; ++i) {
		if (l->v[i] == p) {
			memmove(&l->v[i], &l->v[i + 1], sizeof(void*) * (l->n - i - 1));
			--l->n;
			return;
		}
	}
}

static bool _isCyclic(struct UprPokemon* pk, struct UprPtrList* visited, struct UprPtrList* recStack) {
	if (!uprPtrListContains(visited, pk)) {
		uprPtrListAdd(visited, pk);
		uprPtrListAdd(recStack, pk);
		for (size_t i = 0; i < pk->evolutionsFrom.n; ++i) {
			struct UprEvolution* ev = pk->evolutionsFrom.v[i];
			if (!uprPtrListContains(visited, ev->to) && _isCyclic(ev->to, visited, recStack)) {
				return true;
			} else if (uprPtrListContains(recStack, ev->to)) {
				return true;
			}
		}
	}
	_removePtr(recStack, pk);
	return false;
}

static bool _evoCycleCheck(struct UprPokemon* from, struct UprPokemon* to) {
	struct UprEvolution temp = { .from = from, .to = to, .type = UPR_EVOLUTION_TYPE_NONE };
	uprPtrListAdd(&from->evolutionsFrom, &temp);
	struct UprPtrList visited = { 0 }, recStack = { 0 };
	bool recur = _isCyclic(from, &visited, &recStack);
	_removeEvoEqual(&from->evolutionsFrom, &temp);
	uprPtrListFree(&visited);
	uprPtrListFree(&recStack);
	return recur;
}

static void _relatedPokemon(struct UprPokemon* original, struct UprPtrList* results) {
	memset(results, 0, sizeof(*results));
	uprPtrListAdd(results, original);
	struct UprPtrList queue = { 0 };
	uprPtrListAdd(&queue, original);
	for (size_t head = 0; head < queue.n; ++head) {
		struct UprPokemon* check = queue.v[head];
		for (size_t i = 0; i < check->evolutionsFrom.n; ++i) {
			struct UprEvolution* ev = check->evolutionsFrom.v[i];
			if (!uprPtrListContains(results, ev->to)) {
				uprPtrListAdd(results, ev->to);
				uprPtrListAdd(&queue, ev->to);
			}
		}
		for (size_t i = 0; i < check->evolutionsTo.n; ++i) {
			struct UprEvolution* ev = check->evolutionsTo.v[i];
			if (!uprPtrListContains(results, ev->from)) {
				uprPtrListAdd(results, ev->from);
				uprPtrListAdd(&queue, ev->from);
			}
		}
	}
	uprPtrListFree(&queue);
}

static int _numPreEvolutions(struct UprPokemon* pk, int depth, int maxInterested) {
	if (pk->evolutionsTo.n == 0) return 0;
	if (depth == maxInterested - 1) return 1;
	int maxPreEvos = 0;
	for (size_t i = 0; i < pk->evolutionsTo.n; ++i) {
		struct UprEvolution* ev = pk->evolutionsTo.v[i];
		int v = _numPreEvolutions(ev->from, depth + 1, maxInterested) + 1;
		if (v > maxPreEvos) maxPreEvos = v;
	}
	return maxPreEvos;
}

int32_t uprBstForPowerLevels(const struct UprPokemon* p) {
	if (p->number == UPR_Species_shedinja) {
		return (p->attack + p->defense + p->spatk + p->spdef + p->speed) * 6 / 5;
	}
	return p->hp + p->attack + p->defense + p->spatk + p->spdef + p->speed;
}

static struct UprPokemon* _pickEvoPowerLvlReplacement(struct UprRandomizer* r, struct UprPtrList* pool, struct UprPokemon* current) {
	int32_t currentBST = uprBstForPowerLevels(current);
	int32_t minTarget = currentBST - currentBST / 10;
	int32_t maxTarget = currentBST + currentBST / 10;
	struct UprPtrList canPick = { 0 }, emergency = { 0 };
	int expandRounds = 0;
	while (canPick.n == 0 || (canPick.n < 3 && expandRounds < 3)) {
		for (size_t i = 0; i < pool->n; ++i) {
			struct UprPokemon* pk = pool->v[i];
			int32_t bst = uprBstForPowerLevels(pk);
			if (bst >= minTarget && bst <= maxTarget && !uprPtrListContains(&canPick, pk) && !uprPtrListContains(&emergency, pk)) {
				if (uprPtrListContains(&r->alreadyPicked, pk)) uprPtrListAdd(&emergency, pk);
				else uprPtrListAdd(&canPick, pk);
			}
		}
		if (expandRounds >= 2 && canPick.n == 0) {
			for (size_t i = 0; i < emergency.n; ++i) uprPtrListAdd(&canPick, emergency.v[i]);
		}
		minTarget -= currentBST / 20;
		maxTarget += currentBST / 20;
		++expandRounds;
	}
	struct UprPokemon* picked = canPick.v[uprNextInt(r, (int32_t) canPick.n)];
	uprPtrListFree(&canPick);
	uprPtrListFree(&emergency);
	return picked;
}

struct _Pair {
	struct UprPokemon *from, *to;
};
struct _PairSet {
	struct _Pair* v;
	size_t n, cap;
};
static bool _pairHas(const struct _PairSet* s, struct UprPokemon* from, struct UprPokemon* to) {
	for (size_t i = 0; i < s->n; ++i) if (s->v[i].from == from && s->v[i].to == to) return true;
	return false;
}
static void _pairAdd(struct _PairSet* s, struct UprPokemon* from, struct UprPokemon* to) {
	if (_pairHas(s, from, to)) return;
	if (s->n == s->cap) {
		s->cap = s->cap ? s->cap * 2 : 64;
		s->v = realloc(s->v, sizeof(*s->v) * s->cap);
	}
	s->v[s->n].from = from;
	s->v[s->n].to = to;
	++s->n;
}

bool uprRandomizeEvolutions(struct UprRandomizer* r) {
	struct UprSettings* s = r->settings;
	bool similarStrength = s->evosSimilarStrength, sameType = s->evosSameTyping, forceChange = s->evosForceChange;
	int stageLimit = s->evosMaxThreeStages ? 3 : 10;
	// Gen 3: no alt formes, no cosmetic Pokemon, no banned formes
	struct UprPtrList pool = { 0 };
	for (size_t i = 0; i < r->mainPokemonList.n; ++i) uprPtrListAdd(&pool, r->mainPokemonList.v[i]);
	// originalEvos: copy of each Pokemon's evolutionsFrom (indexed by National Dex number)
	int32_t maxNum = r->rh->pokedexCount + 1;
	struct UprPtrList* originalEvos = calloc((size_t) maxNum, sizeof(struct UprPtrList));
	for (size_t i = 0; i < pool.n; ++i) {
		struct UprPokemon* pk = pool.v[i];
		for (size_t k = 0; k < pk->evolutionsFrom.n; ++k) uprPtrListAdd(&originalEvos[pk->number], pk->evolutionsFrom.v[k]);
	}
	struct _PairSet newEvoPairs = { 0 }, oldEvoPairs = { 0 };
	if (forceChange) {
		for (size_t i = 0; i < pool.n; ++i) {
			struct UprPokemon* pk = pool.v[i];
			for (size_t k = 0; k < pk->evolutionsFrom.n; ++k) {
				struct UprEvolution* ev = pk->evolutionsFrom.v[k];
				_pairAdd(&oldEvoPairs, ev->from, ev->to);
			}
		}
	}
	struct UprPtrList replacements = { 0 };
	bool hadError = false;
	for (size_t i = 0; i < pool.n; ++i) {
		struct UprPokemon* pk = pool.v[i];
		pk->evolutionsFrom.n = 0;
		pk->evolutionsTo.n = 0;
	}
	newEvoPairs.n = 0;
	jshuffle(pool.v, pool.n, sizeof(void*), uprShuffleNextInt, r);
	const struct UprPtrList* chosenList = &r->mainPokemonList; // allowAltFormes: same Pokemon in Gen 3
	for (size_t fi = 0; fi < pool.n && !hadError; ++fi) {
		struct UprPokemon* fromPK = pool.v[fi];
		struct UprPtrList* oldEvos = &originalEvos[fromPK->number];
		for (size_t ei = 0; ei < oldEvos->n; ++ei) {
			struct UprEvolution* ev = oldEvos->v[ei];
			replacements.n = 0;
			for (size_t ci = 0; ci < chosenList->n; ++ci) {
				struct UprPokemon* pk = chosenList->v[ci];
				if (pk == fromPK) continue;
				if (pk->growthCurve != fromPK->growthCurve) continue;
				if (_pairHas(&newEvoPairs, fromPK, pk)) continue;
				if (forceChange && _pairHas(&oldEvoPairs, fromPK, pk)) continue;
				if (_evoCycleCheck(fromPK, pk)) continue;
				struct UprEvolution temp = { .from = fromPK, .to = pk, .type = UPR_EVOLUTION_TYPE_NONE };
				uprPtrListAdd(&fromPK->evolutionsFrom, &temp);
				uprPtrListAdd(&pk->evolutionsTo, &temp);
				bool exceededLimit = false;
				struct UprPtrList related;
				_relatedPokemon(fromPK, &related);
				for (size_t ri = 0; ri < related.n; ++ri) {
					struct UprPokemon* pk2 = related.v[ri];
					int numPreEvos = _numPreEvolutions(pk2, 0, stageLimit);
					if (numPreEvos >= stageLimit) {
						exceededLimit = true;
						break;
					} else if (numPreEvos == stageLimit - 1 && pk2->evolutionsFrom.n == 0 && originalEvos[pk2->number].n > 0) {
						exceededLimit = true;
						break;
					}
				}
				uprPtrListFree(&related);
				_removeEvoEqual(&fromPK->evolutionsFrom, &temp);
				_removeEvoEqual(&pk->evolutionsTo, &temp);
				if (exceededLimit) continue;
				uprPtrListAdd(&replacements, pk);
			}
			if (replacements.n == 0) {
				hadError = true;
				break;
			}
			if (replacements.n > 1 && sameType) {
				struct UprPtrList includeType = { 0 };
				for (size_t k = 0; k < replacements.n; ++k) {
					struct UprPokemon* pk = replacements.v[k];
					bool inc;
					if (fromPK->number == UPR_Species_eevee) {
						inc = pk->primaryType == ev->to->primaryType || (pk->secondaryType >= 0 && pk->secondaryType == ev->to->primaryType);
					} else {
						inc = pk->primaryType == fromPK->primaryType
						      || (fromPK->secondaryType >= 0 && pk->primaryType == fromPK->secondaryType)
						      || (pk->secondaryType >= 0 && pk->secondaryType == fromPK->primaryType)
						      || (fromPK->secondaryType >= 0 && pk->secondaryType >= 0 && pk->secondaryType == fromPK->secondaryType);
					}
					if (inc) uprPtrListAdd(&includeType, pk);
				}
				if (includeType.n != 0) { // retainAll
					size_t w = 0;
					for (size_t k = 0; k < replacements.n; ++k) {
						if (uprPtrListContains(&includeType, replacements.v[k])) replacements.v[w++] = replacements.v[k];
					}
					replacements.n = w;
				}
				uprPtrListFree(&includeType);
			}
			bool containsAll = true;
			for (size_t k = 0; k < replacements.n; ++k) {
				if (!uprPtrListContains(&r->alreadyPicked, replacements.v[k])) {
					containsAll = false;
					break;
				}
			}
			if (!containsAll && !similarStrength) { // removeAll(alreadyPicked)
				size_t w = 0;
				for (size_t k = 0; k < replacements.n; ++k) {
					if (!uprPtrListContains(&r->alreadyPicked, replacements.v[k])) replacements.v[w++] = replacements.v[k];
				}
				replacements.n = w;
			}
			struct UprPokemon* picked;
			if (replacements.n == 1) {
				picked = replacements.v[0];
			} else if (similarStrength) {
				picked = _pickEvoPowerLvlReplacement(r, &replacements, ev->to);
			} else {
				picked = replacements.v[uprNextInt(r, (int32_t) replacements.n)];
			}
			uprPtrListAdd(&r->alreadyPicked, picked);
			struct UprEvolution* newEvo = _evoNew(fromPK, picked, ev->carryStats, ev->type, ev->extraInfo);
			if (newEvo->type == UPR_EVOLUTION_TYPE_LEVEL_FEMALE_ESPURR) newEvo->type = UPR_EVOLUTION_TYPE_LEVEL_FEMALE_ONLY;
			uprPtrListAdd(&fromPK->evolutionsFrom, newEvo);
			uprPtrListAdd(&picked->evolutionsTo, newEvo);
			_pairAdd(&newEvoPairs, fromPK, picked);
		}
	}
	uprPtrListFree(&replacements);
	uprPtrListFree(&pool);
	free(newEvoPairs.v);
	free(oldEvoPairs.v);
	for (int32_t i = 0; i < maxNum; ++i) uprPtrListFree(&originalEvos[i]);
	free(originalEvos);
	if (hadError) {
		r->failed = true;
		r->failure = "Not able to randomize evolutions in a sane amount of retries.";
		return false;
	}
	return true;
}

// ---------------------------------------------------------------- step 5: randomizePokemonStats

// Math.round(double): round half up, exactly (no floor(x + 0.5) error), NaN -> 0
int64_t uprJavaRound(double x) {
	if (x != x) return 0;
	double f = floor(x);
	return (int64_t) (x - f >= 0.5 ? f + 1 : f);
}

static int32_t _bst(const struct UprPokemon* p) {
	return p->hp + p->attack + p->defense + p->spatk + p->spdef + p->speed;
}

static int32_t _part(double w, double tot, int32_t bst) {
	int64_t v = uprJavaRound(w / tot * bst);
	return (int32_t) (v > 1 ? v : 1);
}

// Pokemon.randomizeStatsWithinBST
static void _randomizeStatsWithinBST(struct UprRandomizer* r, struct UprPokemon* p) {
	for (;;) {
		if (p->number == UPR_Species_shedinja) {
			int32_t bst = _bst(p) - 51;
			double atkW = uprNextDouble(r), defW = uprNextDouble(r);
			double spaW = uprNextDouble(r), spdW = uprNextDouble(r), speW = uprNextDouble(r);
			double totW = atkW + defW + spaW + spdW + speW;
			p->hp = 1;
			p->attack = _part(atkW, totW, bst) + 10;
			p->defense = _part(defW, totW, bst) + 10;
			p->spatk = _part(spaW, totW, bst) + 10;
			p->spdef = _part(spdW, totW, bst) + 10;
			p->speed = _part(speW, totW, bst) + 10;
		} else {
			int32_t bst = _bst(p) - 70;
			double hpW = uprNextDouble(r), atkW = uprNextDouble(r), defW = uprNextDouble(r);
			double spaW = uprNextDouble(r), spdW = uprNextDouble(r), speW = uprNextDouble(r);
			double totW = hpW + atkW + defW + spaW + spdW + speW;
			p->hp = _part(hpW, totW, bst) + 20;
			p->attack = _part(atkW, totW, bst) + 10;
			p->defense = _part(defW, totW, bst) + 10;
			p->spatk = _part(spaW, totW, bst) + 10;
			p->spdef = _part(spdW, totW, bst) + 10;
			p->speed = _part(speW, totW, bst) + 10;
		}
		if (p->hp > 255 || p->attack > 255 || p->defense > 255 || p->spatk > 255 || p->spdef > 255 || p->speed > 255) {
			continue; // re-roll (the Java recurses)
		}
		break;
	}
}

void uprRandomizePokemonStats(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	if (r->settings->baseStatsFollowEvolutions) {
		_unportedStep(r, "randomizePokemonStats with evolution sanity (copyUpEvolutionsHelper)");
		return;
	}
	for (size_t i = 0; i < g->pokemonList.n; ++i) {
		struct UprPokemon* p = g->pokemonList.v[i];
		if (p) _randomizeStatsWithinBST(r, p);
	}
	// no cosmetic formes or mega evolutions in Gen 3
}

// ---------------------------------------------------------------- step 6: randomizeAbilities

static int32_t _pickRandomAbilityVariation(struct UprRandomizer* r, int32_t selected, const int32_t* already, int nAlready) {
	int32_t newAbility = selected;
	for (;;) {
		for (int k = 0; k < UPR_Gen3Constants_abilityVariations_LEN; ++k) {
			if (UPR_Gen3Constants_abilityVariations_keys[k] == selected) {
				int32_t start = UPR_Gen3Constants_abilityVariations_valueStart[k];
				int32_t n = UPR_Gen3Constants_abilityVariations_valueStart[k + 1] - start;
				newAbility = UPR_Gen3Constants_abilityVariations_values[start + uprNextInt(r, n)];
				break;
			}
		}
		bool repeat = false;
		for (int i = 0; i < nAlready; ++i) {
			if (already[i] == newAbility) repeat = true;
		}
		if (!repeat) break;
	}
	return newAbility;
}

static int32_t _pickRandomAbility(struct UprRandomizer* r, int32_t maxAbility, const struct UprIntList* banned, bool useVariations,
                                  const int32_t* already, int nAlready) {
	int32_t newAbility;
	for (;;) {
		newAbility = uprNextInt(r, maxAbility) + 1;
		bool isBanned = false;
		for (size_t i = 0; i < banned->n; ++i) {
			if (banned->v[i] == newAbility) isBanned = true;
		}
		if (isBanned) continue;
		bool repeat = false;
		for (int i = 0; i < nAlready; ++i) {
			if (already[i] == newAbility) {
				repeat = true;
				break;
			}
		}
		if (!repeat) {
			if (useVariations) newAbility = _pickRandomAbilityVariation(r, newAbility, already, nAlready);
			break;
		}
	}
	return newAbility;
}

void uprRandomizeAbilities(struct UprRandomizer* r) {
	struct UprSettings* s = r->settings;
	struct UprGen3* g = r->rh;
	struct UprIntList banned = { 0 }; // Gen3RomHandler.getUselessAbilities(): copy of Gen3Constants.uselessAbilities
	for (int i = 0; i < UPR_Gen3Constants_uselessAbilities_LEN; ++i) uprIntListAdd(&banned, UPR_Gen3Constants_uselessAbilities[i]);
	if (!s->allowWonderGuard) uprIntListAdd(&banned, UPR_Abilities_wonderGuard);
	if (s->banTrappingAbilities) {
		for (int i = 0; i < UPR_GlobalConstants_battleTrappingAbilities_LEN; ++i) uprIntListAdd(&banned, UPR_GlobalConstants_battleTrappingAbilities[i]);
	}
	if (s->banNegativeAbilities) {
		for (int i = 0; i < UPR_GlobalConstants_negativeAbilities_LEN; ++i) uprIntListAdd(&banned, UPR_GlobalConstants_negativeAbilities[i]);
	}
	if (s->banBadAbilities) {
		for (int i = 0; i < UPR_GlobalConstants_badAbilities_LEN; ++i) uprIntListAdd(&banned, UPR_GlobalConstants_badAbilities[i]);
		if (!s->doubleBattleMode) {
			for (int i = 0; i < UPR_GlobalConstants_doubleBattleAbilities_LEN; ++i) uprIntListAdd(&banned, UPR_GlobalConstants_doubleBattleAbilities[i]);
		}
	}
	bool weigh = s->weighDuplicateAbilitiesTogether;
	if (weigh) {
		for (int i = 0; i < UPR_GlobalConstants_duplicateAbilities_LEN; ++i) uprIntListAdd(&banned, UPR_GlobalConstants_duplicateAbilities[i]);
		uprIntListAdd(&banned, C3(airLockIndex));
	}
	int32_t maxAbility = C3(highestAbilityIndex);
	if (s->abilitiesFollowEvolutions) {
		_unportedStep(r, "randomizeAbilities with evolution sanity (copyUpEvolutionsHelper)");
		uprIntListFree(&banned);
		return;
	}
	for (size_t i = 0; i < g->pokemonList.n; ++i) {
		struct UprPokemon* pk = g->pokemonList.v[i];
		if (!pk) continue;
		if (pk->ability1 != UPR_Abilities_wonderGuard && pk->ability2 != UPR_Abilities_wonderGuard && pk->ability3 != UPR_Abilities_wonderGuard) {
			pk->ability1 = _pickRandomAbility(r, maxAbility, &banned, weigh, NULL, 0);
			if (s->ensureTwoAbilities || uprNextDouble(r) < 0.5) {
				int32_t already[1] = { pk->ability1 };
				pk->ability2 = _pickRandomAbility(r, maxAbility, &banned, weigh, already, 1);
			} else {
				pk->ability2 = 0;
			}
			// abilitiesPerPokemon() == 2 in Gen 3: no third ability
		}
	}
	uprIntListFree(&banned);
}

// ---------------------------------------------------------------- steps 7-8: impossible / time-based evolutions

static void _evoUpdateAdd(struct UprEvoUpdateSet* s, struct UprEvolution* evo, int32_t type, const char* extra) {
	struct UprEvolutionUpdate u = { .from = evo->from, .to = evo->to, .type = type };
	snprintf(u.extraInfo, sizeof(u.extraInfo), "%s", extra);
	size_t pos = 0;
	for (; pos < s->n; ++pos) { // TreeSet.add: compareTo by (from.number, to.number); equal -> keep the existing one
		struct UprEvolutionUpdate* o = &s->v[pos];
		int c = o->from->number != u.from->number ? (o->from->number < u.from->number ? -1 : 1)
		      : (o->to->number != u.to->number ? (o->to->number < u.to->number ? -1 : 1) : 0);
		if (c == 0) return;
		if (c > 0) break;
	}
	if (s->n == s->cap) {
		s->cap = s->cap ? s->cap * 2 : 32;
		s->v = realloc(s->v, sizeof(*s->v) * s->cap);
	}
	memmove(&s->v[pos + 1], &s->v[pos], sizeof(*s->v) * (s->n - pos));
	s->v[pos] = u;
	++s->n;
}

static void _evoUpdateLevel(struct UprEvoUpdateSet* s, struct UprEvolution* evo) {
	char lvl[16];
	snprintf(lvl, sizeof(lvl), "%d", (int) evo->extraInfo);
	_evoUpdateAdd(s, evo, UPR_EVOLUTION_TYPE_LEVEL, lvl);
}

static void _attemptObedienceEvolutionPatches(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	if (r->havePatchedObedience) return;
	r->havePatchedObedience = true;
	int32_t o = uprFind(&g->rom, C3(deoxysObeyCode));
	if (o > 0) {
		g->rom.data[o] = 0x00;
		g->rom.data[o + 1] = C3(gbaSetRxOpcode) | C3(gbaR1);
		g->rom.data[o + 2] = 0x00;
		g->rom.data[o + 3] = C3(gbaSetRxOpcode) | C3(gbaR1);
		if (uprReadWord(&g->rom, o + C3(mewObeyOffsetFromDeoxysObey)) == (((C3(gbaCmpRxOpcode) | C3(gbaR0)) << 8) | UPR_Species_mew)) {
			uprWriteWord(&g->rom, o + C3(mewObeyOffsetFromDeoxysObey), ((C3(gbaCmpRxOpcode) | C3(gbaR0)) << 8) | 0);
		}
	}
	if (g->entry.romType == UPR_ROMTYPE_FRLG) {
		int32_t evoJump = uprFind(&g->rom, C3(levelEvoKantoDexCheckCode));
		if (evoJump > 0) {
			uprWriteWord(&g->rom, evoJump, C3(gbaNopOpcode));
			uprWriteWord(&g->rom, evoJump + 2, (C3(gbaUnconditionalJumpOpcode) << 8) | C3(levelEvoKantoDexJumpAmount));
		}
		int32_t stoneJump = uprFind(&g->rom, C3(stoneEvoKantoDexCheckCode));
		if (stoneJump > 0) {
			uprWriteWord(&g->rom, stoneJump, C3(gbaNopOpcode));
			uprWriteWord(&g->rom, stoneJump + 2, (C3(gbaUnconditionalJumpOpcode) << 8) | C3(stoneEvoKantoDexJumpAmount));
		}
	}
}

void uprRemoveImpossibleEvolutions(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	struct UprEvoUpdateSet* set = &r->impossibleEvolutionUpdates;
	bool frlg = g->entry.romType == UPR_ROMTYPE_FRLG;
	_attemptObedienceEvolutionPatches(r);
	for (int32_t i = 0; i <= g->pokedexCount; ++i) {
		struct UprPokemon* p = g->pokes[i];
		if (!p) continue;
		for (size_t k = 0; k < p->evolutionsFrom.n; ++k) {
			struct UprEvolution* evo = p->evolutionsFrom.v[k];
#define ET(x) UPR_EVOLUTION_TYPE_##x
			if (evo->type == ET(HAPPINESS_DAY) && frlg) {
				evo->type = ET(STONE);
				evo->extraInfo = UPR_Gen3Items_sunStone;
				_evoUpdateAdd(set, evo, ET(STONE), g->itemNames[UPR_Gen3Items_sunStone]);
			}
			if (evo->type == ET(HAPPINESS_NIGHT) && frlg) {
				evo->type = ET(STONE);
				evo->extraInfo = UPR_Gen3Items_moonStone;
				_evoUpdateAdd(set, evo, ET(STONE), g->itemNames[UPR_Gen3Items_moonStone]);
			}
			if (evo->type == ET(LEVEL_HIGH_BEAUTY) && frlg) {
				evo->type = ET(LEVEL);
				evo->extraInfo = 35;
				_evoUpdateLevel(set, evo);
			}
			if (evo->type == ET(TRADE)) {
				evo->type = ET(LEVEL);
				evo->extraInfo = 37;
				_evoUpdateLevel(set, evo);
			}
			if (evo->type == ET(TRADE_ITEM)) {
				int32_t from = evo->from->number;
				if (from == UPR_Species_poliwhirl) {
					evo->type = ET(LEVEL);
					evo->extraInfo = 37;
					_evoUpdateLevel(set, evo);
				} else if (from == UPR_Species_slowpoke) {
					evo->type = ET(STONE);
					evo->extraInfo = UPR_Gen3Items_waterStone;
					_evoUpdateAdd(set, evo, ET(STONE), g->itemNames[UPR_Gen3Items_waterStone]);
				} else if (from == UPR_Species_seadra) {
					evo->type = ET(LEVEL);
					evo->extraInfo = 40;
					_evoUpdateLevel(set, evo);
				} else if (from == UPR_Species_clamperl && evo->extraInfo == UPR_Gen3Items_deepSeaTooth) {
					evo->type = ET(LEVEL);
					evo->extraInfo = 30;
					_evoUpdateLevel(set, evo);
				} else if (from == UPR_Species_clamperl && evo->extraInfo == UPR_Gen3Items_deepSeaScale) {
					evo->type = ET(STONE);
					evo->extraInfo = UPR_Gen3Items_waterStone;
					_evoUpdateAdd(set, evo, ET(STONE), g->itemNames[UPR_Gen3Items_waterStone]);
				} else {
					evo->type = ET(LEVEL);
					evo->extraInfo = 30;
					_evoUpdateLevel(set, evo);
				}
			}
		}
	}
}

void uprRemoveTimeBasedEvolutions(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	for (int32_t i = 0; i <= g->pokedexCount; ++i) {
		struct UprPokemon* p = g->pokes[i];
		if (!p) continue;
		for (size_t k = 0; k < p->evolutionsFrom.n; ++k) {
			struct UprEvolution* evol = p->evolutionsFrom.v[k];
			if (evol->type == ET(HAPPINESS_DAY)) {
				evol->type = ET(STONE);
				evol->extraInfo = UPR_Gen3Items_sunStone;
				_evoUpdateAdd(&r->timeBasedEvolutionUpdates, evol, ET(STONE), g->itemNames[evol->extraInfo]);
			} else if (evol->type == ET(HAPPINESS_NIGHT)) {
				evol->type = ET(STONE);
				evol->extraInfo = UPR_Gen3Items_moonStone;
				_evoUpdateAdd(&r->timeBasedEvolutionUpdates, evol, ET(STONE), g->itemNames[evol->extraInfo]);
			}
		}
	}
#undef ET
}

// ---------------------------------------------------------------- steps 9-10: starters

// AbstractRomHandler.random2EvosPokemon(allowAltFormes): Gen 3 has no formes, so both lists are getPokemon()
struct UprPokemon* uprRandom2EvosPokemon(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	if (!r->twoEvoPokesBuilt) {
		r->twoEvoPokesBuilt = true;
		for (int32_t i = 0; i <= g->pokedexCount; ++i) {
			struct UprPokemon* pk = g->pokes[i];
			if (!pk || pk->evolutionsTo.n != 0 || pk->evolutionsFrom.n == 0) continue;
			for (size_t k = 0; k < pk->evolutionsFrom.n; ++k) {
				struct UprEvolution* ev = pk->evolutionsFrom.v[k];
				if (ev->to->evolutionsFrom.n > 0) {
					uprPtrListAdd(&r->twoEvoPokes, pk);
					break;
				}
			}
		}
	}
	return r->twoEvoPokes.v[uprNextInt(r, (int32_t) r->twoEvoPokes.n)];
}

// Gen3RomHandler.writeFRLGStarterText: Prof. Oak's line for one starter ball
static void _writeFRLGStarterText(struct UprGen3* g, const struct UprIntList* found, const struct UprPokemon* pk,
                                  const char* oakText) {
	if (!found->n) return;
	int32_t offset = found->v[0];
	const char* type = pk->primaryType < 0 ? "???" : UPR_TYPE_NAMES[pk->primaryType];
	if (!strcmp(type, "NORMAL") && pk->secondaryType >= 0) type = UPR_TYPE_NAMES[pk->secondaryType];
	char speech[256];
	// Java: pokeName + " is your choice.\\pSo, \\v01, " + oakText + pokeType + " POK\u00e9MON " + pokeName + "?"
	snprintf(speech, sizeof(speech), "%s is your choice.\\pSo, \\v01, %s%s POK\xC3\xA9MON %s?", pk->name, oakText, type, pk->name);
	uprWriteFixedLengthString(&g->text, &g->rom, speech, offset, uprLengthOfStringAt(&g->rom, offset) + 1);
}

// RomFunctions.search(rom, translateString(pokes[n].name.toUpperCase()))
static void _searchUpperName(struct UprGen3* g, int32_t number, struct UprIntList* out) {
	char name[64];
	snprintf(name, sizeof(name), "%s", g->pokes[number]->name);
	for (char* c = name; *c; ++c) {
		if (*c >= 'a' && *c <= 'z') *c = (char) (*c - 'a' + 'A');
	}
	size_t len = 0;
	uint8_t* needle = uprTranslateString(&g->text, name, &len);
	if (needle && len) uprSearch(g->rom.data, 0, (int32_t) g->rom.size, needle, (int32_t) len, out);
	free(needle);
}

// Gen3RomHandler.setStarters
static void _setStarters(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	if (r->pickedStarters.n != 3) return;
	_attemptObedienceEvolutionPatches(r);
	int32_t base = uprEntryValue(&g->entry, "StarterPokemon");
	int32_t s0 = g->pokedexToInternal[((struct UprPokemon*) r->pickedStarters.v[0])->number];
	int32_t s1 = g->pokedexToInternal[((struct UprPokemon*) r->pickedStarters.v[1])->number];
	int32_t s2 = g->pokedexToInternal[((struct UprPokemon*) r->pickedStarters.v[2])->number];
	if (g->entry.romType == UPR_ROMTYPE_FRLG) {
		// order: 0, 1, 2 (each ball's script also names the next one)
		uprWriteWord(&g->rom, base, s0);
		uprWriteWord(&g->rom, base + C3(frlgStarterRepeatOffset), s1);
		uprWriteWord(&g->rom, base + C3(frlgStarter2Offset), s1);
		uprWriteWord(&g->rom, base + C3(frlgStarter2Offset) + C3(frlgStarterRepeatOffset), s2);
		uprWriteWord(&g->rom, base + C3(frlgStarter3Offset), s2);
		uprWriteWord(&g->rom, base + C3(frlgStarter3Offset) + C3(frlgStarterRepeatOffset), s0);
		char region = strlen(g->entry.romCode) > 3 ? g->entry.romCode[3] : 0;
		if (region != 'J' && region != 'B') {
			// Prof. Oak's description of each starter: the first hit for each original starter's name is that text
			struct UprIntList b = { 0 }, c = { 0 }, sq = { 0 };
			_searchUpperName(g, C3(frlgBaseStarter1), &b);
			_searchUpperName(g, C3(frlgBaseStarter2), &c);
			_searchUpperName(g, C3(frlgBaseStarter3), &sq);
			_writeFRLGStarterText(g, &b, r->pickedStarters.v[0], "you want to go with\\nthe ");
			_writeFRLGStarterText(g, &c, r->pickedStarters.v[1], "you\xE2\x80\x99re claiming the\\n");
			_writeFRLGStarterText(g, &sq, r->pickedStarters.v[2], "you\xE2\x80\x99ve decided on the\\n");
			uprIntListFree(&b);
			uprIntListFree(&c);
			uprIntListFree(&sq);
		}
		return;
	}
	uprWriteWord(&g->rom, base, s0);
	uprWriteWord(&g->rom, base + C3(rseStarter2Offset), s1);
	uprWriteWord(&g->rom, base + C3(rseStarter3Offset), s2);
}

void uprRandomizeStarters(struct UprRandomizer* r, bool twoEvos) {
	// banned: getBannedFormesForPlayerPokemon / ability-dependent / irregular formes are all empty in Gen 3
	r->pickedStarters.n = 0;
	for (int i = 0; i < 3; ++i) { // starterCount() == 3
		struct UprPokemon* pk = twoEvos ? uprRandom2EvosPokemon(r) : uprRandomPokemon(r);
		while (uprPtrListContains(&r->pickedStarters, pk) || (!twoEvos && pk->actuallyCosmetic)) {
			pk = twoEvos ? uprRandom2EvosPokemon(r) : uprRandomPokemon(r);
		}
		uprPtrListAdd(&r->pickedStarters, pk);
	}
	_setStarters(r);
}

void uprRandomizeStarterHeldItems(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	const struct UprItemList* items = r->settings->banBadRandomStarterHeldItems ? &g->nonBadItems : &g->allowedItems;
	if (g->entry.romType == UPR_ROMTYPE_FRLG) {
		int32_t base = uprEntryValue(&g->entry, "StarterPokemon");
		uprWriteWord(&g->rom, base + C3(frlgStarterItemsOffset), uprRandomItem(r, items));
		return;
	}
	int32_t item = uprRandomItem(r, items); // getStarterHeldItems() has one entry
	int32_t base = uprEntryValue(&g->entry, "StarterItems");
	if (item <= 0xFF) {
		g->rom.data[base] = (uint8_t) item;
		g->rom.data[base + 2] = 0;
	} else {
		g->rom.data[base] = 0xFF;
		g->rom.data[base + 2] = (uint8_t) (item - 0xFF);
	}
	g->rom.data[base + 3] = C3(gbaAddRxOpcode) | C3(gbaR2);
}

// ---------------------------------------------------------------- step 11: movesets + egg moves

// The valid move sets of createSetsOfMoves. Type lists are indexed by UprType ordinal; a NULL list means "no key".
struct _MoveSets {
	struct UprPtrList valid, validDamaging;
	struct UprPtrList validType[UPR_TYPE_COUNT], validTypeDamaging[UPR_TYPE_COUNT];
	bool hasType[UPR_TYPE_COUNT], hasTypeDamaging[UPR_TYPE_COUNT];
};

static void _moveSetsFree(struct _MoveSets* m) {
	uprPtrListFree(&m->valid);
	uprPtrListFree(&m->validDamaging);
	for (int t = 0; t < UPR_TYPE_COUNT; ++t) {
		uprPtrListFree(&m->validType[t]);
		uprPtrListFree(&m->validTypeDamaging[t]);
	}
}

static bool _isGoodDamaging(const struct UprMove* mv, int32_t perfectAccuracy) {
	double p = mv->power * mv->hitCount;
	return p >= 2 * UPR_GlobalConstants_MIN_DAMAGING_MOVE_POWER
	       || (p >= UPR_GlobalConstants_MIN_DAMAGING_MOVE_POWER && (mv->hitratio >= 90 || mv->hitratio == perfectAccuracy));
}

static bool _intIn(const int32_t* a, int n, int32_t v) {
	for (int i = 0; i < n; ++i) if (a[i] == v) return true;
	return false;
}

// AbstractRomHandler.createSetsOfMoves. NOTE: the Java sums the per-type averages over a HashMap<Type,...> keySet,
// whose order depends on enum identity hashes (differs per JVM run); this sums in Type ordinal order. The two can
// differ only in the last bit of totalAvgPower, which matters only if a type average sits exactly on 0.75x / 1.25x.
static void _createSetsOfMoves(struct UprRandomizer* r, bool noBroken, struct _MoveSets* m) {
	struct UprGen3* g = r->rh;
	memset(m, 0, sizeof(*m));
	static const int32_t gameBreaking[] = { 49, 82 }; // getGameBreakingMoves: Sonicboom, Dragon Rage
	for (int32_t i = 0; i <= g->moveCount; ++i) {
		struct UprMove* mv = g->moves[i];
		if (!mv) continue;
		int32_t num = mv->number;
		if (UPR_GlobalConstants_bannedRandomMoves[num]) continue;
		if ((noBroken && _intIn(gameBreaking, 2, num)) || _intIn(UPR_Gen3Constants_hmMoves, UPR_Gen3Constants_hmMoves_LEN, num)
		    || _intIn(UPR_GlobalConstants_zMoves, UPR_GlobalConstants_zMoves_LEN, num)) {
			continue; // getMovesBannedFromLevelup / getIllegalMoves are empty in Gen 3
		}
		uprPtrListAdd(&m->valid, mv);
		if (mv->type >= 0) {
			m->hasType[mv->type] = true;
			uprPtrListAdd(&m->validType[mv->type], mv);
		}
		if (!UPR_GlobalConstants_bannedForDamagingMove[num] && _isGoodDamaging(mv, g->perfectAccuracy)) {
			uprPtrListAdd(&m->validDamaging, mv);
			if (mv->type >= 0) {
				m->hasTypeDamaging[mv->type] = true;
				uprPtrListAdd(&m->validTypeDamaging[mv->type], mv);
			}
		}
	}
	double avgTypePowers[UPR_TYPE_COUNT];
	double totalAvgPower = 0;
	int nTypes = 0;
	for (int t = 0; t < UPR_TYPE_COUNT; ++t) {
		if (!m->hasType[t]) continue;
		struct UprPtrList* typeMoves = &m->validType[t];
		int32_t attackingSum = 0;
		for (size_t k = 0; k < typeMoves->n; ++k) {
			struct UprMove* tm = typeMoves->v[k];
			if (tm->power > 0) attackingSum = (int32_t) (attackingSum + tm->power * tm->hitCount); // int += double
		}
		avgTypePowers[t] = (double) attackingSum / (double) typeMoves->n;
		totalAvgPower += avgTypePowers[t];
		++nTypes;
	}
	totalAvgPower /= (double) nTypes;
	double minAvg = totalAvgPower * 0.75;
	double maxAvg = totalAvgPower * 1.25;
	struct UprPtrList cand = { 0 }, alreadyPicked = { 0 };
	for (int t = 0; t < UPR_TYPE_COUNT; ++t) { // TreeMap<Type,Double>: ordinal order
		if (!m->hasType[t]) continue;
		double avg = avgTypePowers[t];
		struct UprPtrList* typeMoves = &m->validType[t];
		alreadyPicked.n = 0;
		for (int pass = 0; pass < 2; ++pass) {
			int iterLoops = 0;
			while ((pass == 0 ? avg < minAvg : avg > maxAvg) && iterLoops < 10000) {
				cand.n = 0;
				for (size_t k = 0; k < typeMoves->n; ++k) {
					struct UprMove* mv = typeMoves->v[k];
					double p = mv->power * mv->hitCount;
					if (pass == 0 ? p > avg : p < avg) uprPtrListAdd(&cand, mv);
				}
				if (cand.n == 0) break;
				bool containsAll = true;
				for (size_t k = 0; k < cand.n; ++k) {
					if (!uprPtrListContains(&alreadyPicked, cand.v[k])) {
						containsAll = false;
						break;
					}
				}
				if (containsAll) {
					alreadyPicked.n = 0;
				} else { // removeAll(alreadyPicked)
					size_t w = 0;
					for (size_t k = 0; k < cand.n; ++k) {
						if (!uprPtrListContains(&alreadyPicked, cand.v[k])) cand.v[w++] = cand.v[k];
					}
					cand.n = w;
				}
				struct UprMove* extra = cand.v[uprNextInt(r, (int32_t) cand.n)];
				avg = (avg * typeMoves->n + extra->power * extra->hitCount) / (typeMoves->n + 1);
				uprPtrListAdd(typeMoves, extra);
				uprPtrListAdd(&alreadyPicked, extra);
				++iterLoops;
			}
		}
	}
	uprPtrListFree(&cand);
	uprPtrListFree(&alreadyPicked);
}

static bool _checkForUnusedMove(const struct UprPtrList* list, const struct UprIntList* used) {
	for (size_t i = 0; i < list->n; ++i) {
		int32_t num = ((struct UprMove*) list->v[i])->number;
		bool found = false;
		for (size_t k = 0; k < used->n; ++k) {
			if (used->v[k] == num) {
				found = true;
				break;
			}
		}
		if (!found) return true;
	}
	return false;
}

static bool _intListContains(const struct UprIntList* l, int32_t v) {
	for (size_t i = 0; i < l->n; ++i) if (l->v[i] == v) return true;
	return false;
}

static struct UprPokemon* _findInPool(struct UprPtrList* pool, int32_t number) {
	for (size_t i = 0; i < pool->n; ++i) {
		struct UprPokemon* p = pool->v[i];
		if (p->number == number) return p;
	}
	return NULL;
}

// The shared move pick of randomizeMovesLearnt / randomizeEggMoves
static int32_t _pickMove(struct UprRandomizer* r, struct _MoveSets* m, struct UprPokemon* pkmn, bool typeThemed, bool attemptDamaging,
                         const struct UprIntList* learnt, double atkSpAtkRatio) {
	int32_t typeOfMove = -1;
	if (typeThemed) {
		double picked = uprNextDouble(r);
		int32_t p1 = pkmn->primaryType, p2 = pkmn->secondaryType;
		if ((p1 == UPR_TYPE_NORMAL && p2 >= 0) || p2 == UPR_TYPE_NORMAL) {
			int32_t other = p1 == UPR_TYPE_NORMAL ? p2 : p1;
			if (picked < 0.1) typeOfMove = UPR_TYPE_NORMAL;
			else if (picked < 0.4) typeOfMove = other;
		} else if (p2 >= 0) {
			if (picked < 0.2) typeOfMove = p1;
			else if (picked < 0.4) typeOfMove = p2;
		} else if (picked < 0.4) {
			typeOfMove = p1;
		}
	}
	struct UprPtrList* pickList = &m->valid;
	struct UprPtrList filtered = { 0 };
	if (attemptDamaging) {
		if (typeOfMove >= 0) {
			if (m->hasTypeDamaging[typeOfMove] && _checkForUnusedMove(&m->validTypeDamaging[typeOfMove], learnt)) {
				pickList = &m->validTypeDamaging[typeOfMove];
			} else if (_checkForUnusedMove(&m->validDamaging, learnt)) {
				pickList = &m->validDamaging;
			}
		} else if (_checkForUnusedMove(&m->validDamaging, learnt)) {
			pickList = &m->validDamaging;
		}
		int32_t forced = uprNextDouble(r) < atkSpAtkRatio ? UPR_MOVE_CATEGORY_PHYSICAL : UPR_MOVE_CATEGORY_SPECIAL;
		for (size_t k = 0; k < pickList->n; ++k) {
			struct UprMove* mv = pickList->v[k];
			if (mv->category == forced) uprPtrListAdd(&filtered, mv);
		}
		if (filtered.n != 0 && _checkForUnusedMove(&filtered, learnt)) pickList = &filtered;
	} else if (typeOfMove >= 0) {
		if (m->hasType[typeOfMove] && _checkForUnusedMove(&m->validType[typeOfMove], learnt)) {
			pickList = &m->validType[typeOfMove];
		}
	}
	struct UprMove* mv = pickList->v[uprNextInt(r, (int32_t) pickList->n)];
	while (_intListContains(learnt, mv->number)) {
		mv = pickList->v[uprNextInt(r, (int32_t) pickList->n)];
	}
	int32_t num = mv->number;
	uprPtrListFree(&filtered);
	return num;
}

static double _atkSpAtkRatio(const struct UprPokemon* p) {
	return (double) p->attack / ((double) p->attack + (double) p->spatk);
}

// Gen3RomHandler.setMovesLearnt (non-Jambo moveset format)
static void _setMovesLearnt(struct UprRandomizer* r, struct UprMovesets* ms) {
	struct UprGen3* g = r->rh;
	int32_t base = uprEntryValue(&g->entry, "PokemonMovesets");
	int32_t fso = uprEntryValue(&g->entry, "FreeSpace");
	uint8_t* rom = g->rom.data;
	for (int32_t i = 1; i <= g->numRealPokemon; ++i) {
		struct UprPokemon* p = g->pokemonList.v[i];
		int32_t offsToPtr = base + g->pokedexToInternal[p->number] * 4;
		int32_t loc = uprReadPointer(&g->rom, offsToPtr);
		struct UprMoveLearntList* moves = &ms->list[p->number];
		int32_t newCount = (int32_t) moves->n;
		int32_t mloc = loc;
		while (rom[mloc] != 0xFF || rom[mloc + 1] != 0xFF) mloc += 2;
		int32_t currentCount = (mloc - loc) / 2;
		if (newCount > currentCount) {
			int32_t need = newCount * 2 + 4;
			int32_t ws = uprFreeSpaceFinder(&g->rom, (uint8_t) C3(freeSpaceByte), need, fso, true);
			if (ws < fso) {
				r->failed = true;
				r->failure = "ROM is full";
				return;
			}
			uprWritePointer(&g->rom, offsToPtr, ws);
			loc = ws;
		}
		for (size_t k = 0; k < moves->n; ++k) {
			struct UprMoveLearnt* ml = &moves->v[k];
			rom[loc] = (uint8_t) (ml->move & 0xFF);
			int32_t levelPart = (ml->level << 1) & 0xFE;
			if (ml->move > 255) ++levelPart;
			rom[loc + 1] = (uint8_t) levelPart;
			loc += 2;
		}
		if (newCount != currentCount) {
			rom[loc] = 0xFF;
			rom[loc + 1] = 0xFF;
			rom[loc + 2] = 0x00;
			rom[loc + 3] = 0x00;
		}
	}
}

static void _movesetsFree(struct UprMovesets* ms) {
	for (int32_t i = 0; i < ms->count; ++i) free(ms->list[i].v);
	free(ms->list);
}

void uprRandomizeMovesLearnt(struct UprRandomizer* r) {
	struct UprSettings* s = r->settings;
	struct UprGen3* g = r->rh;
	bool typeThemed = s->movesetsMod == UPR_SET_MovesetsMod_RANDOM_PREFER_SAME_TYPE;
	bool forceStartingMoves = s->startWithGuaranteedMoves; // supportsFourStartingMoves() is true in Gen 3
	int32_t forceCount = s->guaranteedMoveCount;
	double goodPct = s->movesetsForceGoodDamaging ? s->movesetsGoodDamagingPercent / 100.0 : 0;
	if (s->evolutionMovesForAll) _unportedStep(r, "evolutionMovesForAll");
	// jamboMovesetHack is only ever set for unknown ROM hacks, which this port does not load
	struct UprMovesets ms;
	uprGen3GetMovesLearnt(g, &ms);
	struct _MoveSets m;
	_createSetsOfMoves(r, s->blockBrokenMovesetMoves, &m);
	struct UprIntList learnt = { 0 };
	for (int32_t num = 0; num < ms.count; ++num) { // TreeMap: ascending dex number
		struct UprMoveLearntList* moves = &ms.list[num];
		if (!moves->present) continue;
		learnt.n = 0;
		int32_t lv1AttackingMove = 0;
		struct UprPokemon* pkmn = _findInPool(&r->mainPokemonListInclFormes, num);
		if (!pkmn) continue;
		double ratio = _atkSpAtkRatio(pkmn);
		if (forceStartingMoves) {
			int32_t lv1count = 0;
			for (size_t k = 0; k < moves->n; ++k) if (moves->v[k].level == 1) ++lv1count;
			for (int32_t k = 0; k < forceCount - lv1count; ++k) { // moves.add(0, fakeLv1)
				if (moves->n == moves->cap) {
					moves->cap = moves->cap ? moves->cap * 2 : 8;
					moves->v = realloc(moves->v, sizeof(*moves->v) * moves->cap);
				}
				memmove(&moves->v[1], &moves->v[0], sizeof(*moves->v) * moves->n);
				moves->v[0].level = 1;
				moves->v[0].move = 0;
				++moves->n;
			}
		}
		// actuallyCosmetic: none in Gen 3
		size_t lv1index = moves->v[0].level == 1 ? 0 : 1;
		while (lv1index < moves->n && moves->v[lv1index].level == 1) ++lv1index;
		if (lv1index != 0) --lv1index;
		int32_t goodLeft = (int32_t) uprJavaRound(goodPct * moves->n);
		for (size_t i = 0; i < moves->n; ++i) {
			bool attemptDamaging = i == lv1index || goodLeft > 0;
			int32_t mv = _pickMove(r, &m, pkmn, typeThemed, attemptDamaging, &learnt, ratio);
			if (i == lv1index) lv1AttackingMove = mv;
			else --goodLeft;
			uprIntListAdd(&learnt, mv);
		}
		jshuffle(learnt.v, learnt.n, sizeof(int32_t), uprShuffleNextInt, r);
		if (learnt.v[lv1index] != lv1AttackingMove) {
			for (size_t i = 0; i < learnt.n; ++i) {
				if (learnt.v[i] == lv1AttackingMove) {
					learnt.v[i] = learnt.v[lv1index];
					learnt.v[lv1index] = lv1AttackingMove;
					break;
				}
			}
		}
		for (size_t i = 0; i < learnt.n; ++i) {
			moves->v[i].move = learnt.v[i];
			if (i == lv1index) moves->v[i].level = 1;
		}
	}
	uprIntListFree(&learnt);
	_moveSetsFree(&m);
	_setMovesLearnt(r, &ms);
	_movesetsFree(&ms);
}

void uprRandomizeEggMoves(struct UprRandomizer* r) {
	struct UprSettings* s = r->settings;
	struct UprGen3* g = r->rh;
	bool typeThemed = s->movesetsMod == UPR_SET_MovesetsMod_RANDOM_PREFER_SAME_TYPE;
	double goodPct = s->movesetsForceGoodDamaging ? s->movesetsGoodDamagingPercent / 100.0 : 0;
	struct UprIntListMap em;
	uprGen3GetEggMoves(g, &em);
	struct _MoveSets m;
	_createSetsOfMoves(r, s->blockBrokenMovesetMoves, &m);
	struct UprIntList learnt = { 0 };
	for (int32_t num = 0; num < em.count; ++num) {
		if (!em.present[num]) continue;
		struct UprIntList* moves = &em.list[num];
		learnt.n = 0;
		struct UprPokemon* pkmn = _findInPool(&r->mainPokemonListInclFormes, num);
		if (!pkmn) continue;
		double ratio = _atkSpAtkRatio(pkmn);
		int32_t goodLeft = (int32_t) uprJavaRound(goodPct * moves->n);
		for (size_t i = 0; i < moves->n; ++i) {
			int32_t mv = _pickMove(r, &m, pkmn, typeThemed, goodLeft > 0, &learnt, ratio);
			--goodLeft;
			uprIntListAdd(&learnt, mv);
		}
		jshuffle(learnt.v, learnt.n, sizeof(int32_t), uprShuffleNextInt, r);
		for (size_t i = 0; i < learnt.n; ++i) moves->v[i] = learnt.v[i];
	}
	uprIntListFree(&learnt);
	_moveSetsFree(&m);
	// Gen3RomHandler.setEggMoves
	int32_t off = uprEntryValue(&g->entry, "EggMoves");
	for (int32_t num = 0; num < em.count; ++num) {
		if (!em.present[num]) continue;
		uprWriteWord(&g->rom, off, g->pokedexToInternal[num] + 20000);
		off += 2;
		for (size_t k = 0; k < em.list[num].n; ++k) {
			uprWriteWord(&g->rom, off, em.list[num].v[k]);
			off += 2;
		}
	}
	for (int32_t num = 0; num < em.count; ++num) uprIntListFree(&em.list[num]);
	free(em.list);
	free(em.present);
}

// ---------------------------------------------------------------- steps 12-14: TMs and TM/HM compatibility

void uprRandomizeTMMoves(struct UprRandomizer* r) {
	struct UprSettings* s = r->settings;
	struct UprGen3* g = r->rh;
	bool noBroken = s->blockBrokenTMMoves, preserveField = s->keepFieldMoveTMs;
	double goodPct = s->tmsForceGoodDamaging ? s->tmsGoodDamagingPercent / 100.0 : 0;
	int32_t tmCount = C3(tmCount);
	struct UprIntList oldTMs;
	uprGen3GetTMMoves(g, &oldTMs);
	bool frlg = g->entry.romType == UPR_ROMTYPE_FRLG;
	const int32_t* fieldMoves = frlg ? UPR_Gen3Constants_frlgFieldMoves : UPR_Gen3Constants_rseFieldMoves;
	int nField = frlg ? UPR_Gen3Constants_frlgFieldMoves_LEN : UPR_Gen3Constants_rseFieldMoves_LEN;
	struct UprIntList banned = { 0 };
	if (noBroken) {
		uprIntListAdd(&banned, 49); // getGameBreakingMoves
		uprIntListAdd(&banned, 82);
	}
	int32_t preservedFieldMoveCount = 0;
	if (preserveField) {
		for (size_t i = 0; i < oldTMs.n; ++i) {
			if (_intIn(fieldMoves, nField, oldTMs.v[i])) {
				uprIntListAdd(&banned, oldTMs.v[i]);
				++preservedFieldMoveCount;
			}
		}
	}
	struct UprPtrList usable = { 0 }, usableDamaging = { 0 };
	for (int32_t i = 1; i <= g->moveCount; ++i) { // getMoves() minus the null entry
		struct UprMove* mv = g->moves[i];
		int32_t num = mv->number;
		bool unusable = UPR_GlobalConstants_bannedRandomMoves[num] || _intIn(UPR_GlobalConstants_zMoves, UPR_GlobalConstants_zMoves_LEN, num)
		                || _intIn(UPR_Gen3Constants_hmMoves, UPR_Gen3Constants_hmMoves_LEN, num) || _intListContains(&banned, num);
		if (unusable) continue;
		uprPtrListAdd(&usable, mv);
		if (!(UPR_GlobalConstants_bannedForDamagingMove[num] || !_isGoodDamaging(mv, g->perfectAccuracy))) uprPtrListAdd(&usableDamaging, mv);
	}
	struct UprIntList picked = { 0 };
	int32_t goodLeft = (int32_t) uprJavaRound(goodPct * (tmCount - preservedFieldMoveCount));
	for (int32_t i = 0; i < tmCount - preservedFieldMoveCount; ++i) {
		struct UprMove* chosen;
		if (goodLeft > 0 && usableDamaging.n > 0) {
			chosen = usableDamaging.v[uprNextInt(r, (int32_t) usableDamaging.n)];
		} else {
			chosen = usable.v[uprNextInt(r, (int32_t) usable.n)];
		}
		uprIntListAdd(&picked, chosen->number);
		_removePtr(&usable, chosen);
		_removePtr(&usableDamaging, chosen);
		--goodLeft;
	}
	jshuffle(picked.v, picked.n, sizeof(int32_t), uprShuffleNextInt, r);
	int32_t* newTMs = malloc(sizeof(int32_t) * (size_t) tmCount);
	size_t pi = 0;
	for (int32_t i = 0; i < tmCount; ++i) {
		if (preserveField && _intIn(fieldMoves, nField, oldTMs.v[i])) newTMs[i] = oldTMs.v[i];
		else newTMs[i] = picked.v[pi++];
	}
	uprGen3SetTMMoves(g, newTMs);
	free(newTMs);
	uprIntListFree(&picked);
	uprPtrListFree(&usable);
	uprPtrListFree(&usableDamaging);
	uprIntListFree(&banned);
	uprIntListFree(&oldTMs);
}

// AbstractRomHandler.getMoveCompatibilityProbability
static double _moveCompatProbability(const struct UprPokemon* pk, const struct UprMove* mv, bool requiredEarlyOn, bool preferSameType) {
	double probability = 0.5;
	if (preferSameType) {
		if (pk->primaryType == mv->type || (pk->secondaryType >= 0 && pk->secondaryType == mv->type)) {
			probability = 0.9;
		} else if (mv->type >= 0 && mv->type == UPR_TYPE_NORMAL) {
			probability = 0.5;
		} else {
			probability = 0.25;
		}
	}
	if (requiredEarlyOn) {
		probability = probability * 1.8 < 1.0 ? probability * 1.8 : 1.0;
	}
	return probability;
}

void uprRandomizeTMHMCompatibility(struct UprRandomizer* r) {
	struct UprSettings* s = r->settings;
	struct UprGen3* g = r->rh;
	bool preferSameType = s->tmsHmsCompatibilityMod == UPR_SET_TMsHMsCompatibilityMod_RANDOM_PREFER_TYPE;
	if (s->tmsFollowEvolutions) {
		_unportedStep(r, "randomizeTMHMCompatibility with tmsFollowEvolutions (copyUpEvolutionsHelper)");
		return;
	}
	bool frlg = g->entry.romType == UPR_ROMTYPE_FRLG;
	const int32_t* early = frlg ? UPR_Gen3Constants_frlgEarlyRequiredHMMoves : UPR_Gen3Constants_rseEarlyRequiredHMMoves;
	int nEarly = frlg ? UPR_Gen3Constants_frlgEarlyRequiredHMMoves_LEN : UPR_Gen3Constants_rseEarlyRequiredHMMoves_LEN;
	struct UprCompat compat;
	uprGen3GetTMHMCompatibility(g, &compat);
	struct UprIntList tmHMs;
	uprGen3GetTMMoves(g, &tmHMs);
	for (int i = 0; i < UPR_Gen3Constants_hmMoves_LEN; ++i) uprIntListAdd(&tmHMs, UPR_Gen3Constants_hmMoves[i]);
	for (int32_t num = 0; num < compat.count; ++num) { // TreeMap<Pokemon>: by number
		bool* flags = compat.flags[num];
		if (!flags) continue;
		struct UprPokemon* pk = g->pokes[num];
		for (size_t i = 1; i <= tmHMs.n; ++i) {
			int32_t move = tmHMs.v[i - 1];
			double probability = _moveCompatProbability(pk, g->moves[move], _intIn(early, nEarly, move), preferSameType);
			flags[i] = uprNextDouble(r) < probability;
		}
	}
	uprGen3SetTMHMCompatibility(g, &compat);
	uprIntListFree(&tmHMs);
	uprCompatFree(&compat);
}

void uprFullHMCompatibility(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	struct UprCompat compat;
	uprGen3GetTMHMCompatibility(g, &compat);
	for (int32_t num = 0; num < compat.count; ++num) {
		if (!compat.flags[num]) continue;
		for (int32_t i = C3(tmCount) + 1; i < compat.width; ++i) compat.flags[num][i] = true;
	}
	uprGen3SetTMHMCompatibility(g, &compat);
	uprCompatFree(&compat);
}

void uprCopyTMCompatibilityToCosmeticFormes(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	struct UprCompat compat; // no cosmetic formes in Gen 3: a get/set round trip, as in the Java
	uprGen3GetTMHMCompatibility(g, &compat);
	uprGen3SetTMHMCompatibility(g, &compat);
	uprCompatFree(&compat);
}

// ---------------------------------------------------------------- step 15: addTrainerPokemon

static bool _startsWith(const char* s, const char* p) {
	return !strncmp(s, p, strlen(p));
}

static bool _endsWithS(const char* s, const char* suf) {
	size_t a = strlen(s), b = strlen(suf);
	return a >= b && !memcmp(s + a - b, suf, b);
}

bool uprTrainerIsBoss(const struct UprTrainer* t) {
	const char* g = t->tag;
	return g && (_startsWith(g, "ELITE") || _startsWith(g, "CHAMPION") || _startsWith(g, "UBER") || _endsWithS(g, "LEADER"));
}

bool uprTrainerIsImportant(const struct UprTrainer* t) {
	const char* g = t->tag;
	return g && (_startsWith(g, "RIVAL") || _startsWith(g, "FRIEND") || _endsWithS(g, "STRONG"));
}

bool uprTrainerSkipImportant(const struct UprTrainer* t) {
	const char* g = t->tag;
	return g && (_startsWith(g, "RIVAL1-") || _startsWith(g, "FRIEND1-") || _endsWithS(g, "NOTSTRONG"));
}

struct UprTrainerPokemon* uprTrainerPokemonCopy(const struct UprTrainerPokemon* src) {
	struct UprTrainerPokemon* tp = malloc(sizeof(*tp));
	*tp = *src;
	tp->formeSuffix = strdup(src->formeSuffix ? src->formeSuffix : "");
	return tp;
}

void uprAddTrainerPokemon(struct UprRandomizer* r) {
	struct UprSettings* s = r->settings;
	struct UprGen3* g = r->rh;
	struct UprPtrList trainers;
	uprGen3GetTrainers(g, &trainers);
	struct UprPtrList potential = { 0 };
	for (size_t ti = 0; ti < trainers.n; ++ti) {
		struct UprTrainer* t = trainers.v[ti];
		int32_t additional;
		if (uprTrainerIsBoss(t)) {
			additional = s->additionalBossTrainerPokemon;
		} else if (uprTrainerIsImportant(t)) {
			if (uprTrainerSkipImportant(t)) continue;
			additional = s->additionalImportantTrainerPokemon;
		} else {
			additional = s->additionalRegularTrainerPokemon;
		}
		if (additional == 0) continue;
		int32_t lowest = 100;
		potential.n = 0;
		for (size_t k = 0; k < t->pokemon.n; ++k) {
			struct UprTrainerPokemon* tp = t->pokemon.v[k];
			if (tp->level < lowest) lowest = tp->level;
		}
		for (size_t k = 0; k < t->pokemon.n; ++k) {
			struct UprTrainerPokemon* tp = t->pokemon.v[k];
			if (tp->level == lowest) uprPtrListAdd(&potential, tp);
		}
		size_t maxPokemon = t->multiBattleStatus != UPR_MULTI_NEVER ? 3 : 6;
		for (int32_t i = 0; i < additional; ++i) {
			if (t->pokemon.n >= maxPokemon) break;
			size_t at = t->pokemon.n - 1; // add(secondToLastIndex, ...)
			struct UprTrainerPokemon* np = uprTrainerPokemonCopy(potential.v[(size_t) i % potential.n]);
			np->heldItem = 0;
			uprPtrListAdd(&t->pokemon, NULL);
			memmove(&t->pokemon.v[at + 1], &t->pokemon.v[at], sizeof(void*) * (t->pokemon.n - 1 - at));
			t->pokemon.v[at] = np;
		}
	}
	uprPtrListFree(&potential);
	if (!uprGen3SetTrainers(g, &trainers, false)) {
		r->failed = true;
		r->failure = "ROM is full";
	}
	uprGen3FreeTrainers(&trainers);
}

// ---------------------------------------------------------------- step 16: randomizeTrainerPokes

static bool _hasWonderGuard(const struct UprPokemon* pk) {
	return pk->ability1 == UPR_Abilities_wonderGuard || pk->ability2 == UPR_Abilities_wonderGuard || pk->ability3 == UPR_Abilities_wonderGuard;
}

// AbstractRomHandler.pickTrainerPokeReplacement (no type theme, no placement history, no mega swaps: Gen 3 / not ported)
static struct UprPokemon* _pickTrainerPokeReplacement(struct UprRandomizer* r, struct UprPokemon* current, bool usePowerLevels,
                                                      bool wonderGuardAllowed) {
	struct UprPtrList* pickFrom = &r->cachedAllList;
	struct UprPtrList without = { 0 };
	for (size_t i = 0; i < pickFrom->n; ++i) {
		if (!uprPtrListContains(&r->bannedList, pickFrom->v[i])) uprPtrListAdd(&without, pickFrom->v[i]);
	}
	if (without.n != 0) pickFrom = &without;
	struct UprPokemon* chosen;
	if (usePowerLevels) {
		int32_t currentBST = uprBstForPowerLevels(current);
		int32_t minTarget = currentBST - currentBST / 10;
		int32_t maxTarget = currentBST + currentBST / 10;
		struct UprPtrList canPick = { 0 };
		int expandRounds = 0;
		while (canPick.n == 0 || (canPick.n < 3 && expandRounds < 2)) {
			for (size_t i = 0; i < pickFrom->n; ++i) {
				struct UprPokemon* pk = pickFrom->v[i];
				int32_t bst = uprBstForPowerLevels(pk);
				if (bst >= minTarget && bst <= maxTarget && (wonderGuardAllowed || !_hasWonderGuard(pk))) uprPtrListAdd(&canPick, pk);
			}
			minTarget -= currentBST / 20;
			maxTarget += currentBST / 20;
			++expandRounds;
		}
		chosen = canPick.v[uprNextInt(r, (int32_t) canPick.n)];
		uprPtrListFree(&canPick);
	} else if (wonderGuardAllowed) {
		chosen = pickFrom->v[uprNextInt(r, (int32_t) pickFrom->n)];
	} else {
		chosen = pickFrom->v[uprNextInt(r, (int32_t) pickFrom->n)];
		while (_hasWonderGuard(chosen)) chosen = pickFrom->v[uprNextInt(r, (int32_t) pickFrom->n)];
	}
	uprPtrListFree(&without);
	return chosen;
}

// AbstractRomHandler.getRandomAbilitySlot (abilitiesPerPokemon() == 2 in Gen 3)
int32_t uprGetRandomAbilitySlot(struct UprRandomizer* r, const struct UprPokemon* pk) {
	int32_t abilities[3] = { pk->ability1, pk->ability2, pk->ability3 };
	int32_t slot = uprNextInt(r, 2);
	while (abilities[slot] == 0) slot = uprNextInt(r, 2);
	return slot + 1;
}

static void _applyLevelModifier(struct UprTrainer* t, int32_t levelModifier) {
	if (levelModifier == 0) return;
	for (size_t k = 0; k < t->pokemon.n; ++k) {
		struct UprTrainerPokemon* tp = t->pokemon.v[k];
		int64_t lv = uprJavaRound(tp->level * (1 + levelModifier / 100.0));
		tp->level = (int32_t) (lv < 100 ? lv : 100);
	}
}

void uprRandomizeTrainerPokes(struct UprRandomizer* r) {
	struct UprSettings* s = r->settings;
	struct UprGen3* g = r->rh;
	bool usePowerLevels = s->trainersUsePokemonOfSimilarStrength;
	bool noLegendaries = s->trainersBlockLegendaries;
	bool noEarlyWonderGuard = s->trainersBlockEarlyWonderGuard;
	int32_t levelModifier = s->trainersLevelModified ? s->trainersLevelModifier : 0;
	int32_t mod = s->trainersMod;
	if (mod == UPR_SET_TrainersMod_TYPE_THEMED || mod == UPR_SET_TrainersMod_TYPE_THEMED_ELITE4_GYMS
	    || mod == UPR_SET_TrainersMod_DISTRIBUTED || mod == UPR_SET_TrainersMod_MAINPLAYTHROUGH) {
		_unportedStep(r, "randomizeTrainerPokes: type-themed / distributed / main-playthrough modes");
		return;
	}
	if (s->eliteFourUniquePokemonNumber > 0) {
		_unportedStep(r, "randomizeTrainerPokes: eliteFourUniquePokemonNumber");
		return;
	}
	// shinyChance and swapTrainerMegaEvos: Gen 3 has no megas; shinyChance handled below
	r->cachedAllList.n = 0;
	const struct UprPtrList* src = noLegendaries ? &r->noLegendaryList : &r->mainPokemonList;
	for (size_t i = 0; i < src->n; ++i) {
		struct UprPokemon* pk = src->v[i];
		if (!pk->actuallyCosmetic) uprPtrListAdd(&r->cachedAllList, pk);
	}
	// banned formes / ability-dependent / irregular formes: none in Gen 3
	struct UprPtrList trainers;
	uprGen3GetTrainers(g, &trainers);
	struct UprPtrList scrambled = { 0 };
	for (size_t i = 0; i < trainers.n; ++i) uprPtrListAdd(&scrambled, trainers.v[i]);
	jshuffle(scrambled.v, scrambled.n, sizeof(void*), uprShuffleNextInt, r);
	// getEliteFourTrainers / getMainPlaythroughTrainers: no RNG, unused on this path
	for (size_t ti = 0; ti < scrambled.n; ++ti) {
		struct UprTrainer* t = scrambled.v[ti];
		_applyLevelModifier(t, levelModifier);
		if (t->tag && !strcmp(t->tag, "IRIVAL")) continue;
		for (size_t k = 0; k < t->pokemon.n; ++k) {
			struct UprTrainerPokemon* tp = t->pokemon.v[k];
			bool wgAllowed = !noEarlyWonderGuard || tp->level >= 20;
			struct UprPokemon* oldPK = tp->pokemon; // tp.forme is 0 in Gen 3
			r->bannedList.n = 0;
			for (size_t u = 0; u < r->usedAsUniqueList.n; ++u) uprPtrListAdd(&r->bannedList, r->usedAsUniqueList.v[u]);
			// willForceEvolve adds evolvesIntoTheWrongType, which is empty without a trainer type
			struct UprPokemon* newPK = _pickTrainerPokeReplacement(r, oldPK, usePowerLevels, wgAllowed);
			tp->pokemon = newPK;
			// setFormeForTrainerPokemon: Gen 3 has no formes and no cosmetic forms (no RNG)
			free(tp->formeSuffix);
			tp->formeSuffix = strdup("");
			tp->forme = 0;
			tp->abilitySlot = uprGetRandomAbilitySlot(r, newPK);
			tp->resetMoves = true;
			if (s->shinyChance) {
				if (uprNextInt(r, 256) == 0) tp->IVs |= (1 << 30);
			}
		}
	}
	uprPtrListFree(&scrambled);
	if (!uprGen3SetTrainers(g, &trainers, false)) {
		r->failed = true;
		r->failure = "ROM is full";
	}
	uprGen3FreeTrainers(&trainers);
}

// ---------------------------------------------------------------- steps 17-18: rival starter, fully evolved

static int32_t _validAbilitySlotFromOriginal(const struct UprPokemon* pk, int32_t slot) {
	return (slot == 2 && pk->ability2 == 0) ? 1 : slot;
}

static int _numEvolutions(const struct UprPokemon* pk, int depth, int maxInterested) {
	if (pk->evolutionsFrom.n == 0) return 0;
	if (depth == maxInterested - 1) return 1;
	int maxEvos = 0;
	for (size_t i = 0; i < pk->evolutionsFrom.n; ++i) {
		struct UprEvolution* ev = pk->evolutionsFrom.v[i];
		int v = _numEvolutions(ev->to, depth + 1, maxInterested) + 1;
		if (v > maxEvos) maxEvos = v;
	}
	return maxEvos;
}

static struct UprPokemon* _pickRandomEvolutionOf(struct UprRandomizer* r, struct UprPokemon* base, bool mustEvolveItself) {
	struct UprPtrList cand = { 0 };
	for (size_t i = 0; i < base->evolutionsFrom.n; ++i) {
		struct UprEvolution* ev = base->evolutionsFrom.v[i];
		if (!mustEvolveItself || ev->to->evolutionsFrom.n > 0) uprPtrListAdd(&cand, ev->to);
	}
	if (cand.n == 0) {
		r->failed = true;
		r->failure = "Random evolution called on a Pokemon without any usable evolutions.";
		return base;
	}
	struct UprPokemon* p = cand.v[uprNextInt(r, (int32_t) cand.n)];
	uprPtrListFree(&cand);
	return p;
}

static int32_t _getLevelOfStarter(struct UprPtrList* trainers, const char* tag) {
	for (size_t ti = 0; ti < trainers->n; ++ti) {
		struct UprTrainer* t = trainers->v[ti];
		if (!t->tag || strcmp(t->tag, tag)) continue;
		int32_t highest = ((struct UprTrainerPokemon*) t->pokemon.v[0])->level;
		size_t count = t->pokemon.n;
		for (size_t i = 1; i < count; ++i) {
			int32_t bonus = (i == count - 1) ? 2 : 0;
			int32_t lv = ((struct UprTrainerPokemon*) t->pokemon.v[i])->level;
			if (lv + bonus > highest) highest = lv; // the Java stores the level without the bonus
		}
		return highest;
	}
	return 0;
}

static void _changeStarterWithTag(struct UprPtrList* trainers, const char* tag, struct UprPokemon* starter, int32_t abilitySlot) {
	for (size_t ti = 0; ti < trainers->n; ++ti) {
		struct UprTrainer* t = trainers->v[ti];
		if (!t->tag || strcmp(t->tag, tag)) continue;
		struct UprTrainerPokemon* best = t->pokemon.v[0];
		if (t->forceStarterPosition >= 0) {
			best = t->pokemon.v[t->forceStarterPosition];
		} else {
			size_t count = t->pokemon.n;
			for (size_t i = 1; i < count; ++i) {
				int32_t bonus = (i == count - 1) ? 2 : 0;
				struct UprTrainerPokemon* tp = t->pokemon.v[i];
				if (tp->level + bonus > best->level) best = tp;
			}
		}
		best->pokemon = starter;
		free(best->formeSuffix); // setFormeForTrainerPokemon: no formes in Gen 3
		best->formeSuffix = strdup("");
		best->forme = 0;
		best->resetMoves = true;
		best->abilitySlot = abilitySlot;
	}
}

static void _rivalCarriesStarterUpdate(struct UprRandomizer* r, struct UprPtrList* trainers, const char* prefix, int offset,
                                       struct UprPokemon* starters[3]) {
	size_t pl = strlen(prefix);
	int highest = 0;
	for (size_t ti = 0; ti < trainers->n; ++ti) {
		struct UprTrainer* t = trainers->v[ti];
		if (t->tag && !strncmp(t->tag, prefix, pl)) {
			int n = atoi(t->tag + pl); // Integer.parseInt(tag.substring(prefix.length(), tag.indexOf('-')))
			if (n > highest) highest = n;
		}
	}
	if (highest == 0) return;
	char tag[32];
#define TAG(j, i) (snprintf(tag, sizeof(tag), "%s%d-%d", prefix, (int) (j), (int) (i)), tag)
	for (int i = 0; i < 3 && !r->failed; ++i) {
		struct UprPokemon* st = starters[(i + offset) % 3];
		int timesEvolves = _numEvolutions(st, 0, 2);
		int32_t slot = uprGetRandomAbilitySlot(r, st);
		while (slot == 3) slot = uprGetRandomAbilitySlot(r, st);
		if (timesEvolves == 0) {
			for (int j = 1; j <= highest; ++j) _changeStarterWithTag(trainers, TAG(j, i), st, slot);
		} else if (timesEvolves == 1) {
			int j = 1;
			for (; j <= highest / 2; ++j) {
				if (_getLevelOfStarter(trainers, TAG(j, i)) >= 30) break;
				_changeStarterWithTag(trainers, TAG(j, i), st, slot);
			}
			st = _pickRandomEvolutionOf(r, st, false);
			int32_t es = _validAbilitySlotFromOriginal(st, slot);
			for (; j <= highest; ++j) _changeStarterWithTag(trainers, TAG(j, i), st, es);
		} else if (timesEvolves == 2) {
			int j = 1;
			for (; j <= highest; ++j) {
				if (_getLevelOfStarter(trainers, TAG(j, i)) >= 16) break;
				_changeStarterWithTag(trainers, TAG(j, i), st, slot);
			}
			st = _pickRandomEvolutionOf(r, st, true);
			if (r->failed) return;
			int32_t es = _validAbilitySlotFromOriginal(st, slot);
			for (; j <= highest; ++j) {
				if (_getLevelOfStarter(trainers, TAG(j, i)) >= 36) break;
				_changeStarterWithTag(trainers, TAG(j, i), st, es);
			}
			st = _pickRandomEvolutionOf(r, st, false);
			es = _validAbilitySlotFromOriginal(st, slot);
			for (; j <= highest; ++j) _changeStarterWithTag(trainers, TAG(j, i), st, es);
		}
	}
#undef TAG
}

bool uprRivalCarriesStarter(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	struct UprPtrList trainers;
	uprGen3GetTrainers(g, &trainers);
	struct UprPokemon* starters[3];
	uprGen3GetStarters(g, starters);
	_rivalCarriesStarterUpdate(r, &trainers, "RIVAL", 1, starters); // isORAS is false
	if (!r->failed) _rivalCarriesStarterUpdate(r, &trainers, "FRIEND", 2, starters);
	if (!r->failed && !uprGen3SetTrainers(g, &trainers, false)) {
		r->failed = true;
		r->failure = "ROM is full";
	}
	uprGen3FreeTrainers(&trainers);
	return !r->failed;
}

static struct UprPokemon* _fullyEvolve(struct UprRandomizer* r, struct UprPokemon* pk, int32_t trainerIndex) {
	if (!r->fullyEvolvedSeedSet) {
		r->fullyEvolvedRandomSeed = uprNextInt(r, UPR_GlobalConstants_LARGEST_NUMBER_OF_SPLIT_EVOS);
		r->fullyEvolvedSeedSet = true;
	}
	struct UprPtrList seen = { 0 };
	uprPtrListAdd(&seen, pk);
	for (;;) {
		if (pk->evolutionsFrom.n == 0) break;
		bool cyclic = false;
		for (size_t i = 0; i < pk->evolutionsFrom.n; ++i) {
			if (uprPtrListContains(&seen, ((struct UprEvolution*) pk->evolutionsFrom.v[i])->to)) {
				cyclic = true;
				break;
			}
		}
		if (cyclic) break;
		size_t idx = (size_t) (r->fullyEvolvedRandomSeed + trainerIndex) % pk->evolutionsFrom.n;
		pk = ((struct UprEvolution*) pk->evolutionsFrom.v[idx])->to;
		uprPtrListAdd(&seen, pk);
	}
	uprPtrListFree(&seen);
	return pk;
}

void uprForceFullyEvolvedTrainerPokes(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	int32_t minLevel = r->settings->trainersForceFullyEvolvedLevel;
	struct UprPtrList trainers;
	uprGen3GetTrainers(g, &trainers);
	for (size_t ti = 0; ti < trainers.n; ++ti) {
		struct UprTrainer* t = trainers.v[ti];
		for (size_t k = 0; k < t->pokemon.n; ++k) {
			struct UprTrainerPokemon* tp = t->pokemon.v[k];
			if (tp->level < minLevel) continue;
			struct UprPokemon* np = _fullyEvolve(r, tp->pokemon, t->index);
			if (np != tp->pokemon) {
				tp->pokemon = np;
				free(tp->formeSuffix);
				tp->formeSuffix = strdup("");
				tp->forme = 0;
				tp->abilitySlot = _validAbilitySlotFromOriginal(np, tp->abilitySlot);
				tp->resetMoves = true;
			}
		}
	}
	if (!uprGen3SetTrainers(g, &trainers, false)) {
		r->failed = true;
		r->failure = "ROM is full";
	}
	uprGen3FreeTrainers(&trainers);
}

// ---------------------------------------------------------------- steps 19-20: trainer class names, trainer names

// CustomNamesSet: version byte 1, then 5 blocks (big-endian size + UTF-8 lines; Scanner.nextLine + trim, empties dropped)
struct _CustomNames {
	char** lists[5]; // trainerNames, trainerClasses, doublesTrainerNames, doublesTrainerClasses, pokemonNicknames
	size_t counts[5];
};

static void _customNamesFree(struct _CustomNames* c) {
	for (int b = 0; b < 5; ++b) {
		for (size_t i = 0; i < c->counts[b]; ++i) free(c->lists[b][i]);
		free(c->lists[b]);
	}
}

static bool _loadCustomNames(struct UprRandomizer* r, struct _CustomNames* out) {
	memset(out, 0, sizeof(*out));
	struct UprGen3* g = r->rh;
	size_t size = 0;
	const uint8_t* d = g->loadData ? g->loadData("customnames.rncn", &size) : NULL;
	if (!d || size < 1 || d[0] != 1) return false;
	size_t o = 1;
	for (int b = 0; b < 5; ++b) {
		if (o + 4 > size) return false;
		size_t n = ((size_t) d[o] << 24) | ((size_t) d[o + 1] << 16) | ((size_t) d[o + 2] << 8) | d[o + 3];
		o += 4;
		if (o + n > size) return false;
		size_t cap = 16;
		out->lists[b] = malloc(sizeof(char*) * cap);
		size_t i = o, end = o + n;
		while (i < end) {
			size_t j = i;
			while (j < end && d[j] != '\n' && d[j] != '\r') ++j; // line terminators: \n, \r\n, \r
			size_t a = i, z = j;
			while (a < z && d[a] <= ' ') ++a; // String.trim
			while (z > a && d[z - 1] <= ' ') --z;
			if (z > a) {
				if (out->counts[b] == cap) {
					cap *= 2;
					out->lists[b] = realloc(out->lists[b], sizeof(char*) * cap);
				}
				char* s = malloc(z - a + 1);
				memcpy(s, d + a, z - a);
				s[z - a] = '\0';
				out->lists[b][out->counts[b]++] = s;
			}
			if (j < end && d[j] == '\r' && j + 1 < end && d[j + 1] == '\n') ++j;
			i = j + 1;
		}
		o = end;
	}
	return true;
}

static int _internalStringLength(struct UprGen3* g, const char* s) {
	size_t len = 0;
	uint8_t* t = uprTranslateString(&g->text, s, &len);
	free(t);
	return (int) len;
}

static int _utf16Len(const char* s) {
	int n = 0;
	for (const unsigned char* p = (const unsigned char*) s; *p; ++p) {
		if ((*p & 0xC0) != 0x80) n += (*p >= 0xF0) ? 2 : 1;
	}
	return n;
}

// A tiny String->String map (HashMap lookups only; order never observed)
struct _Translation {
	char** keys;
	const char** vals;
	size_t n, cap;
};

static const char* _trGet(const struct _Translation* t, const char* k) {
	for (size_t i = 0; i < t->n; ++i) if (!strcmp(t->keys[i], k)) return t->vals[i];
	return NULL;
}

static void _trPut(struct _Translation* t, const char* k, const char* v) {
	for (size_t i = 0; i < t->n; ++i) {
		if (!strcmp(t->keys[i], k)) {
			t->vals[i] = v;
			return;
		}
	}
	if (t->n == t->cap) {
		t->cap = t->cap ? t->cap * 2 : 64;
		t->keys = realloc(t->keys, sizeof(char*) * t->cap);
		t->vals = realloc(t->vals, sizeof(char*) * t->cap);
	}
	t->keys[t->n] = strdup(k);
	t->vals[t->n] = v;
	++t->n;
}

static void _trClear(struct _Translation* t) {
	for (size_t i = 0; i < t->n; ++i) free(t->keys[i]);
	t->n = 0;
}

static void _trFree(struct _Translation* t) {
	_trClear(t);
	free(t->keys);
	free(t->vals);
}

bool uprRandomizeTrainerClassNames(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	struct _CustomNames cn;
	if (!_loadCustomNames(r, &cn)) {
		r->failed = true;
		r->failure = "customnames.rncn missing or invalid";
		return false;
	}
	char** current;
	int32_t numClasses;
	uprGen3TrainerClassNames(g, &current, &numClasses);
	size_t nDoubles = 0;
	const int32_t* doubles = uprEntryArray(&g->entry, "DoublesTrainerClasses", &nDoubles);
	int maxLength = uprEntryValue(&g->entry, "TrainerClassNameLength") - 1;
	struct _Translation tr = { 0 };
	const char** newNames = calloc((size_t) numClasses, sizeof(char*));
	for (int32_t i = 0; i < numClasses; ++i) {
		const char* name = current[i];
		const char* got = _trGet(&tr, name);
		if (got) {
			newNames[i] = got;
			continue;
		}
		int idx = (doubles && _intIn(doubles, (int) nDoubles, i)) ? 1 : 0;
		char** pickFrom = cn.lists[idx == 1 ? 3 : 1]; // fixedTrainerClassNamesLength() is false in Gen 3
		size_t pickN = cn.counts[idx == 1 ? 3 : 1];
		const char* changeTo = name;
		if (pickN > 0) {
			changeTo = pickFrom[uprCosmeticNextInt(r, (int32_t) pickN)];
			while (_utf16Len(changeTo) > maxLength) changeTo = pickFrom[uprCosmeticNextInt(r, (int32_t) pickN)];
		}
		_trPut(&tr, name, changeTo);
		newNames[i] = changeTo;
	}
	// Gen3RomHandler.setTrainerClassNames
	int32_t base = uprEntryValue(&g->entry, "TrainerClassNames");
	int32_t amount = uprEntryValue(&g->entry, "TrainerClassCount");
	int32_t length = uprEntryValue(&g->entry, "TrainerClassNameLength");
	for (int32_t i = 0; i < amount; ++i) uprWriteFixedLengthString(&g->text, &g->rom, newNames[i], base + i * length, length);
	free(newNames);
	_trFree(&tr);
	for (int32_t i = 0; i < numClasses; ++i) free(current[i]);
	free(current);
	_customNamesFree(&cn);
	return true;
}

bool uprRandomizeTrainerNames(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	struct _CustomNames cn;
	if (!_loadCustomNames(r, &cn)) {
		r->failed = true;
		r->failure = "customnames.rncn missing or invalid";
		return false;
	}
	// allTrainerNames[0/1]: names whose internal length is <= 10 (trainerNamesByLength is only used for SAME_LENGTH)
	struct UprPtrList all[2] = { { 0 }, { 0 } };
	for (int k = 0; k < 2; ++k) {
		int b = k == 0 ? 0 : 2;
		for (size_t i = 0; i < cn.counts[b]; ++i) {
			if (_internalStringLength(g, cn.lists[b][i]) <= 10) uprPtrListAdd(&all[k], cn.lists[b][i]);
		}
	}
	char** current;
	int32_t nCurrent;
	uprGen3TrainerNames(g, &current, &nCurrent);
	bool ok = true;
	if (nCurrent > 0) {
		static const char* const repeated[] = { "GRUNT", "EXECUTIVE", "SHADOW", "ADMIN", "GOON", "EMPLOYEE" };
		int maxLength = uprEntryValue(&g->entry, "TrainerNameLength") - 1; // TrainerNameMode.MAX_LENGTH
		struct _Translation tr = { 0 };
		const char** newNames = calloc((size_t) nCurrent, sizeof(char*));
		// maxSumOfTrainerNameLengths() is Integer.MAX_VALUE in Gen 3, so the retry loop always succeeds first time
		for (int32_t ti = 0; ti < nCurrent; ++ti) {
			const char* name = current[ti];
			char upper[64];
			snprintf(upper, sizeof(upper), "%s", name);
			for (char* c = upper; *c; ++c) if (*c >= 'a' && *c <= 'z') *c = (char) (*c - 'a' + 'A');
			bool isRepeated = false;
			for (int k = 0; k < 6; ++k) if (!strcmp(upper, repeated[k])) isRepeated = true;
			const char* got = _trGet(&tr, name);
			if (got && !isRepeated) {
				newNames[ti] = got;
				continue;
			}
			int idx = strchr(name, '&') ? 1 : 0;
			struct UprPtrList* pickFrom = &all[idx];
			int intStrLen = _internalStringLength(g, name);
			const char* changeTo = name;
			if (pickFrom->n > 0 && intStrLen > 0) {
				int innerTries = 0;
				changeTo = pickFrom->v[uprCosmeticNextInt(r, (int32_t) pickFrom->n)];
				int ctl = _internalStringLength(g, changeTo);
				while (ctl > maxLength) {
					++innerTries;
					if (innerTries == 100) {
						changeTo = name;
						break;
					}
					changeTo = pickFrom->v[uprCosmeticNextInt(r, (int32_t) pickFrom->n)];
					ctl = _internalStringLength(g, changeTo);
				}
			}
			_trPut(&tr, name, changeTo);
			newNames[ti] = changeTo;
		}
		// Gen3RomHandler.setTrainerNames
		int32_t base = uprEntryValue(&g->entry, "TrainerData");
		int32_t amount = uprEntryValue(&g->entry, "TrainerCount");
		int32_t entryLen = uprEntryValue(&g->entry, "TrainerEntrySize");
		int32_t nameLen = uprEntryValue(&g->entry, "TrainerNameLength");
		for (int32_t i = 1; i < amount; ++i) uprWriteFixedLengthString(&g->text, &g->rom, newNames[i - 1], base + i * entryLen + 4, nameLen);
		free(newNames);
		_trFree(&tr);
	}
	for (int32_t i = 0; i < nCurrent; ++i) free(current[i]);
	free(current);
	uprPtrListFree(&all[0]);
	uprPtrListFree(&all[1]);
	_customNamesFree(&cn);
	return ok;
}

// ---------------------------------------------------------------- step 21: randomizeStaticPokemon

static struct UprStaticEncounter* _staticClone(const struct UprStaticEncounter* old) {
	struct UprStaticEncounter* n = calloc(1, sizeof(*n));
	n->pkmn = old->pkmn;
	n->level = old->level;
	n->maxLevel = old->maxLevel;
	n->heldItem = old->heldItem;
	n->isEgg = old->isEgg;
	n->resetMoves = true;
	for (size_t i = 0; i < old->linkedEncounters.n; ++i) {
		const struct UprStaticEncounter* ol = old->linkedEncounters.v[i];
		struct UprStaticEncounter* nl = calloc(1, sizeof(*nl));
		nl->pkmn = ol->pkmn;
		nl->level = ol->level;
		nl->maxLevel = ol->maxLevel;
		nl->heldItem = ol->heldItem;
		nl->isEgg = ol->isEgg;
		nl->resetMoves = true;
		uprPtrListAdd(&n->linkedEncounters, nl);
	}
	return n;
}

static void _setStaticPokemonAndForme(struct UprStaticEncounter* se, struct UprPokemon* pk) {
	// Gen 3: no formes, no cosmetic forms (no RNG)
	se->pkmn = pk;
	se->forme = 0;
	for (size_t i = 0; i < se->linkedEncounters.n; ++i) {
		struct UprStaticEncounter* l = se->linkedEncounters.v[i];
		l->pkmn = pk;
		l->forme = 0;
	}
}

static struct UprPokemon* _removeAt(struct UprPtrList* l, size_t i) {
	struct UprPokemon* p = l->v[i];
	memmove(&l->v[i], &l->v[i + 1], sizeof(void*) * (l->n - i - 1));
	--l->n;
	return p;
}

static void _copyList(struct UprPtrList* dst, const struct UprPtrList* src) {
	dst->n = 0;
	for (size_t i = 0; i < src->n; ++i) uprPtrListAdd(dst, src->v[i]);
}

static int32_t _modLevel(int32_t level, int32_t mod) {
	int64_t v = uprJavaRound(level * (1 + mod / 100.0));
	return (int32_t) (v < 100 ? v : 100);
}

bool uprRandomizeStaticPokemon(struct UprRandomizer* r) {
	struct UprSettings* s = r->settings;
	struct UprGen3* g = r->rh;
	bool swapLegendaries = s->staticPokemonMod == UPR_SET_StaticPokemonMod_RANDOM_MATCHING;
	bool similarStrength = s->staticPokemonMod == UPR_SET_StaticPokemonMod_SIMILAR_STRENGTH;
	int32_t levelModifier = s->staticLevelModified ? s->staticLevelModifier : 0;
	if (similarStrength) {
		_unportedStep(r, "randomizeStaticPokemon: similar strength");
		return true;
	}
	if (s->correctStaticMusic) _unportedStep(r, "randomizeStaticPokemon: correctStaticMusic");
	struct UprPtrList current;
	uprGen3GetStaticPokemon(g, &current);
	struct UprPtrList replacements = { 0 };
	// banned: bannedForStaticPokemon / formes are empty in Gen 3; no megas, no restricted pools in Gen 3 statics
	if (swapLegendaries) {
		struct UprPtrList legLeft = { 0 }, nonLeft = { 0 }, legPool = { 0 }, nonPool = { 0 };
		_copyList(&legLeft, &r->onlyLegendaryList);
		_copyList(&nonLeft, &r->noLegendaryList);
		_copyList(&legPool, &legLeft);
		_copyList(&nonPool, &nonLeft);
		for (size_t i = 0; i < current.n; ++i) {
			struct UprStaticEncounter* old = current.v[i];
			struct UprStaticEncounter* ns = _staticClone(old);
			struct UprPokemon* np;
			if (uprIsLegendary(old->pkmn)) {
				np = _removeAt(&legLeft, (size_t) uprNextInt(r, (int32_t) legLeft.n));
				_setStaticPokemonAndForme(ns, np);
				if (legLeft.n == 0) _copyList(&legLeft, &legPool);
			} else { // ultraBeastList is empty in Gen 3
				np = _removeAt(&nonLeft, (size_t) uprNextInt(r, (int32_t) nonLeft.n));
				_setStaticPokemonAndForme(ns, np);
				if (nonLeft.n == 0) _copyList(&nonLeft, &nonPool);
			}
			uprPtrListAdd(&replacements, ns);
		}
		uprPtrListFree(&legLeft);
		uprPtrListFree(&nonLeft);
		uprPtrListFree(&legPool);
		uprPtrListFree(&nonPool);
	} else { // completely random
		struct UprPtrList left = { 0 }, pool = { 0 };
		_copyList(&left, &r->mainPokemonList); // allowStaticAltFormes: same list in Gen 3
		_copyList(&pool, &left);
		for (size_t i = 0; i < current.n; ++i) {
			struct UprStaticEncounter* old = current.v[i];
			struct UprStaticEncounter* ns = _staticClone(old);
			struct UprPokemon* np = _removeAt(&left, (size_t) uprNextInt(r, (int32_t) left.n));
			_removePtr(&left, np); // pokemonLeft.remove(newPK): already gone
			_setStaticPokemonAndForme(ns, np);
			if (left.n == 0) _copyList(&left, &pool);
			uprPtrListAdd(&replacements, ns);
		}
		uprPtrListFree(&left);
		uprPtrListFree(&pool);
	}
	if (levelModifier != 0) {
		for (size_t i = 0; i < replacements.n; ++i) {
			struct UprStaticEncounter* se = replacements.v[i];
			if (se->isEgg) continue;
			se->level = _modLevel(se->level, levelModifier);
			se->maxLevel = _modLevel(se->maxLevel, levelModifier);
			for (size_t k = 0; k < se->linkedEncounters.n; ++k) {
				struct UprStaticEncounter* l = se->linkedEncounters.v[k];
				if (l->isEgg) continue;
				l->level = _modLevel(l->level, levelModifier);
				l->maxLevel = _modLevel(l->maxLevel, levelModifier);
			}
		}
	}
	_attemptObedienceEvolutionPatches(r);
	uprGen3SetStaticPokemon(g, &replacements);
	uprGen3FreeStatics(&replacements);
	uprGen3FreeStatics(&current);
	return true;
}

// ---------------------------------------------------------------- steps 22-23: catch rates, area 1:1 encounters

void uprChangeCatchRates(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	int32_t level = r->settings->minimumCatchRateLevel;
	if (level == 5) {
		_unportedStep(r, "enableGuaranteedPokemonCatching");
		return;
	}
	int32_t normalMin, legendaryMin;
	switch (level) {
	case 2: normalMin = 128; legendaryMin = 64; break;
	case 3: normalMin = 200; legendaryMin = 100; break;
	case 4: normalMin = legendaryMin = 255; break;
	default: normalMin = 75; legendaryMin = 37; break;
	}
	for (size_t i = 0; i < g->pokemonList.n; ++i) {
		struct UprPokemon* p = g->pokemonList.v[i];
		if (!p) continue;
		int32_t min = uprIsLegendary(p) ? legendaryMin : normalMin;
		if (p->catchRate < min) p->catchRate = min;
	}
}

// AbstractRomHandler.pickEntirelyRandomPokemon (no formes in Gen 3): both lists are always drawn from
// banned: bannedForWildEncounters() (FRLG: Unown, which crashes the game outside Tanoby Ruins), or NULL
static struct UprPokemon* _pickEntirelyRandomPokemon(struct UprRandomizer* r, bool noLegendaries, const struct UprEncounterSet* area,
                                                     const struct UprPokemon* banned) {
	struct UprPokemon* nl = r->noLegendaryList.v[uprNextInt(r, (int32_t) r->noLegendaryList.n)];
	struct UprPokemon* any = r->mainPokemonList.v[uprNextInt(r, (int32_t) r->mainPokemonList.n)];
	struct UprPokemon* result = noLegendaries ? nl : any;
	while (result->actuallyCosmetic || result == banned || uprPtrListContains(&area->bannedPokemon, result)) {
		nl = r->noLegendaryList.v[uprNextInt(r, (int32_t) r->noLegendaryList.n)];
		any = r->mainPokemonList.v[uprNextInt(r, (int32_t) r->mainPokemonList.n)];
		result = noLegendaries ? nl : any;
	}
	return result;
}

static int _cmpPokemonNumber(const void* a, const void* b) {
	int32_t x = (*(struct UprPokemon* const*) a)->number, y = (*(struct UprPokemon* const*) b)->number;
	return (x > y) - (x < y);
}

bool uprArea1to1Encounters(struct UprRandomizer* r) {
	struct UprSettings* s = r->settings;
	struct UprGen3* g = r->rh;
	int32_t restriction = s->wildPokemonRestrictionMod;
	if (restriction != UPR_SET_WildPokemonRestrictionMod_NONE) {
		_unportedStep(r, "area1to1Encounters: catch-em-all / type-themed / similar-strength");
		return true;
	}
	bool noLegendaries = s->blockWildLegendaries;
	int32_t levelModifier = s->wildLevelsModified ? s->wildLevelModifier : 0;
	bool frlg = g->entry.romType == UPR_ROMTYPE_FRLG;
	const struct UprPokemon* banned = frlg ? g->pokes[UPR_Species_unown] : NULL;
	struct UprPtrList current;
	uprGen3GetEncounters(g, s->useTimeBasedEncounters, &current);
	struct UprPtrList scrambled = { 0 };
	for (size_t i = 0; i < current.n; ++i) uprPtrListAdd(&scrambled, current.v[i]);
	jshuffle(scrambled.v, scrambled.n, sizeof(void*), uprShuffleNextInt, r);
	struct UprPtrList inArea = { 0 }, mapFrom = { 0 }, mapTo = { 0 };
	for (size_t ai = 0; ai < scrambled.n; ++ai) {
		struct UprEncounterSet* area = scrambled.v[ai];
		inArea.n = 0; // TreeSet<Pokemon>: unique, ascending by number
		for (size_t k = 0; k < area->encounters.n; ++k) {
			struct UprEncounter* e = area->encounters.v[k];
			if (!uprPtrListContains(&inArea, e->pokemon)) uprPtrListAdd(&inArea, e->pokemon);
		}
		qsort(inArea.v, inArea.n, sizeof(void*), _cmpPokemonNumber);
		mapFrom.n = mapTo.n = 0;
		for (size_t k = 0; k < inArea.n; ++k) {
			struct UprPokemon* picked = _pickEntirelyRandomPokemon(r, noLegendaries, area, banned);
			while (uprPtrListContains(&mapTo, picked)) picked = _pickEntirelyRandomPokemon(r, noLegendaries, area, banned);
			uprPtrListAdd(&mapFrom, inArea.v[k]);
			uprPtrListAdd(&mapTo, picked);
		}
		for (size_t k = 0; k < area->encounters.n; ++k) {
			struct UprEncounter* e = area->encounters.v[k];
			for (size_t m = 0; m < mapFrom.n; ++m) {
				if (mapFrom.v[m] == e->pokemon) {
					e->pokemon = mapTo.v[m];
					break;
				}
			}
			e->formeNumber = 0; // setFormeForEncounter: no formes / cosmetic forms in Gen 3
		}
	}
	if (levelModifier != 0) {
		for (size_t i = 0; i < current.n; ++i) {
			struct UprEncounterSet* area = current.v[i];
			for (size_t k = 0; k < area->encounters.n; ++k) {
				struct UprEncounter* e = area->encounters.v[k];
				e->level = _modLevel(e->level, levelModifier);
				e->maxLevel = _modLevel(e->maxLevel, levelModifier);
			}
		}
	}
	_attemptObedienceEvolutionPatches(r);
	uprGen3SetEncounters(g, &current);
	uprPtrListFree(&inArea);
	uprPtrListFree(&mapFrom);
	uprPtrListFree(&mapTo);
	uprPtrListFree(&scrambled);
	uprGen3FreeEncounters(&current);
	return true;
}

// ---------------------------------------------------------------- step 24: randomizeIngameTrades

static bool _equalsIgnoreCaseAscii(const char* a, const char* b) {
	for (; *a && *b; ++a, ++b) {
		char x = *a, y = *b;
		if (x >= 'a' && x <= 'z') x = (char) (x - 'a' + 'A');
		if (y >= 'a' && y <= 'z') y = (char) (y - 'a' + 'A');
		if (x != y) return false;
	}
	return *a == *b;
}

void uprRandomizeIngameTrades(struct UprRandomizer* r) {
	struct UprSettings* s = r->settings;
	struct UprGen3* g = r->rh;
	bool randomizeRequest = s->inGameTradesMod == UPR_SET_InGameTradesMod_RANDOMIZE_GIVEN_AND_REQUESTED;
	if (s->randomizeInGameTradesNicknames || s->randomizeInGameTradesOTs) {
		_unportedStep(r, "randomizeIngameTrades: random nicknames / OTs");
		return;
	}
	struct UprPtrList trades;
	uprGen3GetIngameTrades(g, &trades);
	struct UprPtrList usedRequests = { 0 }, usedGivens = { 0 };
	for (size_t i = 0; i < trades.n; ++i) {
		struct UprIngameTrade* t = trades.v[i];
		struct UprPokemon* oldGiven = t->givenPokemon;
		struct UprPokemon* given = uprRandomPokemon(r);
		while (uprPtrListContains(&usedGivens, given)) given = uprRandomPokemon(r);
		uprPtrListAdd(&usedGivens, given);
		t->givenPokemon = given;
		if (oldGiven == t->requestedPokemon) {
			t->requestedPokemon = given;
		} else if (randomizeRequest && t->requestedPokemon) {
			struct UprPokemon* req = uprRandomPokemon(r);
			while (uprPtrListContains(&usedRequests, req) || req == given) req = uprRandomPokemon(r);
			uprPtrListAdd(&usedRequests, req);
			t->requestedPokemon = req;
		}
		if (_equalsIgnoreCaseAscii(t->nickname, oldGiven->name)) {
			free(t->nickname);
			t->nickname = strdup(given->name);
		}
		if (s->randomizeInGameTradesIVs) {
			for (int k = 0; k < 6; ++k) t->ivs[k] = uprNextInt(r, 32); // hasDVs() is false in Gen 3
		}
		if (s->randomizeInGameTradesItems) t->item = uprRandomItem(r, &g->allowedItems);
	}
	uprGen3SetIngameTrades(g, &trades);
	uprPtrListFree(&usedRequests);
	uprPtrListFree(&usedGivens);
	uprGen3FreeIngameTrades(&trades);
}

// ---------------------------------------------------------------- step 25: randomizeFieldItems

void uprRandomizeFieldItems(struct UprRandomizer* r) {
	struct UprSettings* s = r->settings;
	struct UprGen3* g = r->rh;
	if (s->fieldItemsMod == UPR_SET_FieldItemsMod_RANDOM_EVEN) {
		_unportedStep(r, "randomizeFieldItems: RANDOM_EVEN (item placement history)");
		return;
	}
	struct UprItemList possible;
	uprItemListCopy(&possible, s->banBadRandomFieldItems ? &g->nonBadItems : &g->allowedItems);
	struct UprIntList currentItems, currentTMs;
	uprGen3GetRegularFieldItems(g, &currentItems);
	uprGen3GetCurrentFieldTMs(g, &currentTMs);
	const int32_t* req;
	int nReq;
	if (g->entry.romType == UPR_ROMTYPE_FRLG) {
		req = UPR_Gen3Constants_frlgRequiredFieldTMs;
		nReq = UPR_Gen3Constants_frlgRequiredFieldTMs_LEN;
	} else if (g->entry.romType == UPR_ROMTYPE_EM) {
		req = UPR_Gen3Constants_eRequiredFieldTMs;
		nReq = UPR_Gen3Constants_eRequiredFieldTMs_LEN;
	} else {
		req = UPR_Gen3Constants_rsRequiredFieldTMs;
		nReq = UPR_Gen3Constants_rsRequiredFieldTMs_LEN;
	}
	struct UprIntList newItems = { 0 }, newTMs = { 0 };
	for (int i = 0; i < nReq; ++i) uprIntListAdd(&newTMs, req[i]);
	// getUniqueNoSellItems() is empty in Gen 3, so nothing is banned along the way
	for (size_t i = 0; i < currentItems.n; ++i) uprIntListAdd(&newItems, uprRandomNonTM(r, &possible));
	for (size_t i = (size_t) nReq; i < currentTMs.n; ++i) {
		for (;;) {
			int32_t tm = uprNextInt(r, C3(tmCount)) + 1;
			if (!_intListContains(&newTMs, tm)) {
				uprIntListAdd(&newTMs, tm);
				break;
			}
		}
	}
	jshuffle(newItems.v, newItems.n, sizeof(int32_t), uprShuffleNextInt, r);
	jshuffle(newTMs.v, newTMs.n, sizeof(int32_t), uprShuffleNextInt, r);
	uprGen3SetRegularFieldItems(g, &newItems);
	uprGen3SetFieldTMs(g, &newTMs);
	uprIntListFree(&newItems);
	uprIntListFree(&newTMs);
	uprIntListFree(&currentItems);
	uprIntListFree(&currentTMs);
	uprItemListFree(&possible);
}

// ---------------------------------------------------------------- step 26: randomizePickupItems

void uprRandomizePickupItems(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	const struct UprItemList* possible = r->settings->banBadRandomPickupItems ? &g->nonBadItems : &g->allowedItems;
	struct UprPtrList current;
	uprGen3GetPickupItems(g, &current);
	// Gen 3: randomItem (TMs allowed). Only the items are written back (Gen3RomHandler.setPickupItems).
	int32_t size = g->entry.romType == UPR_ROMTYPE_EM ? 2 : 4;
	int32_t* items = malloc(sizeof(int32_t) * (current.n ? current.n : 1));
	for (size_t i = 0; i < current.n; ++i) items[i] = uprRandomItem(r, possible);
	if (g->pickupItemsTableOffset > 0) {
		for (size_t i = 0; i < current.n; ++i) uprWriteWord(&g->rom, g->pickupItemsTableOffset + size * (int32_t) i, items[i]);
	}
	free(items);
	for (size_t i = 0; i < current.n; ++i) free(current.v[i]);
	uprPtrListFree(&current);
}

// ---------------------------------------------------------------- level-only steps (the official boost settings)

void uprOnlyChangeTrainerLevels(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	struct UprPtrList trainers;
	uprGen3GetTrainers(g, &trainers);
	for (size_t i = 0; i < trainers.n; ++i) _applyLevelModifier(trainers.v[i], r->settings->trainersLevelModifier);
	if (!uprGen3SetTrainers(g, &trainers, false)) {
		r->failed = true;
		r->failure = "ROM is full";
	}
	uprGen3FreeTrainers(&trainers);
}

void uprOnlyChangeWildLevels(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	int32_t mod = r->settings->wildLevelModifier;
	struct UprPtrList encs;
	uprGen3GetEncounters(g, true, &encs);
	if (mod != 0) {
		for (size_t i = 0; i < encs.n; ++i) {
			struct UprEncounterSet* area = encs.v[i];
			for (size_t k = 0; k < area->encounters.n; ++k) {
				struct UprEncounter* e = area->encounters.v[k];
				e->level = _modLevel(e->level, mod);
				e->maxLevel = _modLevel(e->maxLevel, mod);
			}
		}
		_attemptObedienceEvolutionPatches(r);
		uprGen3SetEncounters(g, &encs);
	}
	uprGen3FreeEncounters(&encs);
}

// AbstractRomHandler.applyMiscTweaks: available & selected, sorted by priority (stable; higher first).
void uprApplyMiscTweaks(struct UprRandomizer* r) {
	int32_t selected = r->settings->currentMiscTweaks;
	int32_t available = _miscTweaksAvailable(r->rh);
	const int32_t priorityFirst[] = { MT_BAN_LUCKY_EGG, MT_BAN_BIG_MANIAC_ITEMS }; // priority 1, in declaration order
	for (int i = 0; i < 2; ++i) {
		if ((available & priorityFirst[i]) && (selected & priorityFirst[i])) _applyMiscTweak(r, priorityFirst[i]);
	}
	for (int bit = 0; bit < 23; ++bit) {
		int32_t mt = 1 << bit;
		if (mt == MT_BAN_LUCKY_EGG || mt == MT_BAN_BIG_MANIAC_ITEMS) continue;
		if ((available & mt) && (selected & mt)) _applyMiscTweak(r, mt);
	}
}

// Gen3RomHandler.randomizeIntroPokemon, FRLG branch (intro sprites: first 255 only, due to size)
void uprRandomizeIntroPokemonFRLG(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	struct UprPokemon* pk = _randomPokemonLimited(r, 255, false);
	if (!pk) return;
	int32_t intro = g->pokedexToInternal[pk->number];
	int32_t frontSprites = uprEntryValue(&g->entry, "FrontSprites");
	int32_t palettes = uprEntryValue(&g->entry, "PokemonPalettes");
	g->rom.data[uprEntryValue(&g->entry, "IntroCryOffset")] = (uint8_t) intro;
	g->rom.data[uprEntryValue(&g->entry, "IntroOtherOffset")] = (uint8_t) intro;
	int32_t spriteBase = uprEntryValue(&g->entry, "IntroSpriteOffset");
	uprWritePointer(&g->rom, spriteBase, frontSprites + intro * 8);
	uprWritePointer(&g->rom, spriteBase + 4, palettes + intro * 8);
}

// Gen3RomHandler.randomizeIntroPokemon, Ruby/Sapphire branch: any Pokemon in 0-510 except Bulbasaur
void uprRandomizeIntroPokemonRS(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	int32_t intro = g->pokedexToInternal[uprRandomPokemon(r)->number];
	while (intro == 1 || intro > 510) intro = g->pokedexToInternal[uprRandomPokemon(r)->number];
	int32_t frontSprites = uprEntryValue(&g->entry, "PokemonFrontSprites");
	int32_t palettes = uprEntryValue(&g->entry, "PokemonNormalPalettes");
	int32_t cry = uprEntryValue(&g->entry, "IntroCryOffset");
	int32_t other = uprEntryValue(&g->entry, "IntroOtherOffset");
	uint8_t* rom = g->rom.data;
	if (intro > 255) {
		rom[cry] = 0xFF;
		rom[cry + 1] = C3(gbaSetRxOpcode) | C3(gbaR0);
		rom[cry + 2] = (uint8_t) (intro - 0xFF);
		rom[cry + 3] = C3(gbaAddRxOpcode) | C3(gbaR0);
		rom[other] = 0xFF;
		rom[other + 1] = C3(gbaSetRxOpcode) | C3(gbaR4);
		rom[other + 2] = (uint8_t) (intro - 0xFF);
		rom[other + 3] = C3(gbaAddRxOpcode) | C3(gbaR4);
	} else {
		rom[cry] = (uint8_t) intro;
		rom[cry + 1] = C3(gbaSetRxOpcode) | C3(gbaR0);
		uprWriteWord(&g->rom, cry + 2, C3(gbaNopOpcode));
		rom[other] = (uint8_t) intro;
		rom[other + 1] = C3(gbaSetRxOpcode) | C3(gbaR4);
		uprWriteWord(&g->rom, other + 2, C3(gbaNopOpcode));
	}
	uprWritePointer(&g->rom, uprEntryValue(&g->entry, "IntroSpriteOffset"), frontSprites + intro * 8);
	uprWritePointer(&g->rom, uprEntryValue(&g->entry, "IntroPaletteOffset"), palettes + intro * 8);
}
