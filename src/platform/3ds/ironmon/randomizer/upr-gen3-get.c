/* ironmon-3ds: randomizer port: Gen3RomHandler getters (trainers, encounters, statics, movesets, TMs, trades, items).
 * Like the Java, each call reads the ROM again and returns fresh objects.
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds.
 * This program is free software: you can redistribute it and/or modify it under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. This program is distributed WITHOUT ANY WARRANTY; see <https://www.gnu.org/licenses/>.
 */
#include "upr-alloc.h" // first: tracked allocations (see upr-alloc.h)
#include "upr-gen3.h"
#include "upr-constants.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define C3(name) UPR_Gen3Constants_##name

static char* _dup(const char* s) {
	size_t n = strlen(s);
	char* r = malloc(n + 1);
	memcpy(r, s, n + 1);
	return r;
}

static char* _concat3(const char* a, const char* b, const char* c) {
	size_t na = strlen(a), nb = strlen(b), nc = strlen(c);
	char* r = malloc(na + nb + nc + 1);
	memcpy(r, a, na);
	memcpy(r + na, b, nb);
	memcpy(r + na + nb, c, nc + 1);
	return r;
}

static const int32_t* _array(const struct UprRomEntry* re, const char* key, size_t* n) {
	return uprEntryArray(re, key, n);
}

struct UprTrainerPokemon* uprTrainerPokemonNew(void) {
	struct UprTrainerPokemon* p = calloc(1, sizeof(*p));
	p->formeSuffix = _dup("");
	return p;
}

// ---------------------------------------------------------------- IPS (FileFunctions.applyPatch)

bool uprApplyPatch(struct UprGen3* g, const char* patchName) {
	char name[160];
	snprintf(name, sizeof(name), "patches/%s.ips", patchName);
	size_t len = 0;
	const uint8_t* patch = g->loadData ? g->loadData(name, &len) : NULL;
	if (!patch || len < 8 || memcmp(patch, "PATCH", 5)) {
		if (g->log) g->log("[randomizer] missing or invalid IPS patch");
		return false;
	}
	size_t offset = 5;
	while (offset + 2 < len) {
		int32_t writeOffset = (patch[offset] << 16) | (patch[offset + 1] << 8) | patch[offset + 2];
		if (writeOffset == 0x454f46) {
			return true;
		}
		offset += 3;
		if (offset + 1 >= len) return false;
		int32_t size = (patch[offset] << 8) | patch[offset + 1];
		offset += 2;
		if (size == 0) {
			if (offset + 1 >= len) return false;
			int32_t rleSize = (patch[offset] << 8) | patch[offset + 1];
			if ((size_t) writeOffset + (size_t) rleSize > g->rom.size) return false;
			offset += 2;
			if (offset >= len) return false;
			uint8_t rleByte = patch[offset++];
			memset(g->rom.data + writeOffset, rleByte, (size_t) rleSize);
		} else {
			if (offset + (size_t) size > len) return false;
			if ((size_t) writeOffset + (size_t) size > g->rom.size) return false;
			memcpy(g->rom.data + writeOffset, patch + offset, (size_t) size);
			offset += (size_t) size;
		}
	}
	return false; // improperly terminated
}

// ---------------------------------------------------------------- trainers

void uprGen3TrainerClassNames(struct UprGen3* g, char*** out, int32_t* count) {
	int32_t baseOffset = uprEntryValue(&g->entry, "TrainerClassNames");
	int32_t amount = uprEntryValue(&g->entry, "TrainerClassCount");
	int32_t length = uprEntryValue(&g->entry, "TrainerClassNameLength");
	*out = calloc((size_t) amount + 1, sizeof(char*));
	for (int32_t i = 0; i < amount; ++i) {
		(*out)[i] = uprReadString(&g->text, &g->rom, baseOffset + i * length, -1);
	}
	*count = amount;
}

static struct UprTrainer* _trainerNew(void) {
	struct UprTrainer* t = calloc(1, sizeof(*t));
	t->multiBattleStatus = UPR_MULTI_NEVER;
	t->forceStarterPosition = -1;
	return t;
}

// Gen3Constants.trainerTagsRS, generated from the Java source: common, then Ruby-only / Sapphire-only
static const struct { int num; const char* tag; } UPR_TRAINER_TAGS_RS[] = {
	{ 320, "GYM1" },
	{ 321, "GYM1" },
	{ 426, "GYM2" },
	{ 425, "GYM2" },
	{ 179, "GYM2" },
	{ 191, "GYM3" },
	{ 323, "GYM3" },
	{ 194, "GYM3" },
	{ 649, "GYM3" },
	{ 201, "GYM4" },
	{ 648, "GYM4" },
	{ 203, "GYM4" },
	{ 650, "GYM4" },
	{ 205, "GYM4" },
	{ 71, "GYM5" },
	{ 89, "GYM5" },
	{ 73, "GYM5" },
	{ 90, "GYM5" },
	{ 72, "GYM5" },
	{ 91, "GYM5" },
	{ 74, "GYM5" },
	{ 401, "GYM6" },
	{ 655, "GYM6" },
	{ 654, "GYM6" },
	{ 404, "GYM6" },
	{ 233, "GYM7" },
	{ 234, "GYM7" },
	{ 235, "GYM7" },
	{ 244, "GYM7" },
	{ 245, "GYM7" },
	{ 246, "GYM7" },
	{ 130, "GYM8" },
	{ 614, "GYM8" },
	{ 131, "GYM8" },
	{ 301, "GYM8" },
	{ 129, "GYM8" },
	{ 116, "GYM8" },
	{ 128, "GYM8" },
	{ 613, "GYM8" },
	{ 265, "GYM1-LEADER" },
	{ 266, "GYM2-LEADER" },
	{ 267, "GYM3-LEADER" },
	{ 268, "GYM4-LEADER" },
	{ 269, "GYM5-LEADER" },
	{ 270, "GYM6-LEADER" },
	{ 271, "GYM7-LEADER" },
	{ 272, "GYM8-LEADER" },
	{ 261, "ELITE1" },
	{ 262, "ELITE2" },
	{ 263, "ELITE3" },
	{ 264, "ELITE4" },
	{ 335, "CHAMPION" },
	{ 520, "RIVAL1-2" },
	{ 523, "RIVAL1-0" },
	{ 526, "RIVAL1-1" },
	{ 521, "RIVAL2-2" },
	{ 524, "RIVAL2-0" },
	{ 527, "RIVAL2-1" },
	{ 522, "RIVAL3-2" },
	{ 525, "RIVAL3-0" },
	{ 528, "RIVAL3-1" },
	{ 661, "RIVAL4-2" },
	{ 662, "RIVAL4-0" },
	{ 663, "RIVAL4-1" },
	{ 529, "RIVAL1-2" },
	{ 532, "RIVAL1-0" },
	{ 535, "RIVAL1-1" },
	{ 530, "RIVAL2-2" },
	{ 533, "RIVAL2-0" },
	{ 536, "RIVAL2-1" },
	{ 531, "RIVAL3-2" },
	{ 534, "RIVAL3-0" },
	{ 537, "RIVAL3-1" },
	{ 664, "RIVAL4-2" },
	{ 665, "RIVAL4-0" },
	{ 666, "RIVAL4-1" },
	{ 519, "THEMED:WALLY-STRONG" },
	{ 656, "THEMED:WALLY-STRONG" },
	{ 657, "THEMED:WALLY-STRONG" },
	{ 658, "THEMED:WALLY-STRONG" },
	{ 659, "THEMED:WALLY-STRONG" },
	{ 660, "THEMED:WALLY-STRONG" }
};
static const struct { int num; const char* tag; } UPR_TRAINER_TAGS_RUBY[] = {
	{ 601, "THEMED:MAXIE-LEADER" },
	{ 602, "THEMED:MAXIE-LEADER" },
	{ 599, "THEMED:COURTNEY-STRONG" },
	{ 600, "THEMED:COURTNEY-STRONG" },
	{ 596, "THEMED:TABITHA-STRONG" },
	{ 597, "THEMED:TABITHA-STRONG" }
};
static const struct { int num; const char* tag; } UPR_TRAINER_TAGS_SAPP[] = {
	{ 35, "THEMED:ARCHIE-LEADER" },
	{ 34, "THEMED:ARCHIE-LEADER" },
	{ 30, "THEMED:MATT-STRONG" },
	{ 31, "THEMED:MATT-STRONG" },
	{ 32, "THEMED:SHELLY-STRONG" },
	{ 33, "THEMED:SHELLY-STRONG" }
};

// Gen3Constants.trainerTagsFRLG, generated from the Java source: { trainer number (1-based), tag }
static const struct { int num; const char* tag; } UPR_TRAINER_TAGS_FRLG[] = {
	{ 142, "GYM1" },
	{ 234, "GYM2" },
	{ 150, "GYM2" },
	{ 220, "GYM3" },
	{ 141, "GYM3" },
	{ 423, "GYM3" },
	{ 266, "GYM4" },
	{ 132, "GYM4" },
	{ 265, "GYM4" },
	{ 160, "GYM4" },
	{ 402, "GYM4" },
	{ 267, "GYM4" },
	{ 133, "GYM4" },
	{ 293, "GYM5" },
	{ 292, "GYM5" },
	{ 288, "GYM5" },
	{ 295, "GYM5" },
	{ 294, "GYM5" },
	{ 289, "GYM5" },
	{ 282, "GYM6" },
	{ 281, "GYM6" },
	{ 463, "GYM6" },
	{ 283, "GYM6" },
	{ 462, "GYM6" },
	{ 464, "GYM6" },
	{ 280, "GYM6" },
	{ 213, "GYM7" },
	{ 177, "GYM7" },
	{ 178, "GYM7" },
	{ 214, "GYM7" },
	{ 179, "GYM7" },
	{ 215, "GYM7" },
	{ 180, "GYM7" },
	{ 297, "GYM8" },
	{ 323, "GYM8" },
	{ 392, "GYM8" },
	{ 400, "GYM8" },
	{ 322, "GYM8" },
	{ 296, "GYM8" },
	{ 401, "GYM8" },
	{ 324, "GYM8" },
	{ 414, "GYM1-LEADER" },
	{ 415, "GYM2-LEADER" },
	{ 416, "GYM3-LEADER" },
	{ 417, "GYM4-LEADER" },
	{ 418, "GYM5-LEADER" },
	{ 420, "GYM6-LEADER" },
	{ 419, "GYM7-LEADER" },
	{ 350, "GYM8-LEADER" },
	{ 348, "GIO1-LEADER" },
	{ 349, "GIO2-LEADER" },
	{ 410, "ELITE1-1" },
	{ 411, "ELITE2-1" },
	{ 412, "ELITE3-1" },
	{ 413, "ELITE4-1" },
	{ 735, "ELITE1-2" },
	{ 736, "ELITE2-2" },
	{ 737, "ELITE3-2" },
	{ 738, "ELITE4-2" },
	{ 328, "RIVAL1-0" },
	{ 326, "RIVAL1-1" },
	{ 327, "RIVAL1-2" },
	{ 331, "RIVAL2-0" },
	{ 329, "RIVAL2-1" },
	{ 330, "RIVAL2-2" },
	{ 334, "RIVAL3-0" },
	{ 332, "RIVAL3-1" },
	{ 333, "RIVAL3-2" },
	{ 428, "RIVAL4-0" },
	{ 426, "RIVAL4-1" },
	{ 427, "RIVAL4-2" },
	{ 431, "RIVAL5-0" },
	{ 429, "RIVAL5-1" },
	{ 430, "RIVAL5-2" },
	{ 434, "RIVAL6-0" },
	{ 432, "RIVAL6-1" },
	{ 433, "RIVAL6-2" },
	{ 437, "RIVAL7-0" },
	{ 435, "RIVAL7-1" },
	{ 436, "RIVAL7-2" },
	{ 440, "RIVAL8-0" },
	{ 438, "RIVAL8-1" },
	{ 439, "RIVAL8-2" },
	{ 741, "RIVAL9-0" },
	{ 739, "RIVAL9-1" },
	{ 740, "RIVAL9-2" }
};
#define UPR_TRAINER_TAGS_FRLG_LEN ((int) (sizeof(UPR_TRAINER_TAGS_FRLG) / sizeof(UPR_TRAINER_TAGS_FRLG[0])))

void uprGen3GetTrainers(struct UprGen3* g, struct UprPtrList* out) {
	memset(out, 0, sizeof(*out));
	int32_t baseOffset = uprEntryValue(&g->entry, "TrainerData");
	int32_t amount = uprEntryValue(&g->entry, "TrainerCount");
	int32_t entryLen = uprEntryValue(&g->entry, "TrainerEntrySize");
	char** tcnames;
	int32_t tcCount;
	uprGen3TrainerClassNames(g, &tcnames, &tcCount);
	const uint8_t* u = g->rom.data;
	const int8_t* s = (const int8_t*) g->rom.data;
	for (int32_t i = 1; i < amount; ++i) {
		int32_t trOffset = baseOffset + i * entryLen;
		struct UprTrainer* tr = _trainerNew();
		tr->offset = trOffset;
		tr->index = i;
		int32_t trainerclass = u[trOffset + 1];
		tr->trainerclass = (u[trOffset + 2] & 0x80) > 0 ? 1 : 0;
		int32_t pokeDataType = u[trOffset];
		int32_t numPokes = u[trOffset + (entryLen - 8)];
		int32_t ptr = uprReadPointer(&g->rom, trOffset + (entryLen - 4));
		tr->poketype = pokeDataType;
		tr->name = uprReadString(&g->text, &g->rom, trOffset + 4, -1);
		tr->fullDisplayName = _concat3(tcnames[trainerclass], " ", tr->name);
		int32_t stride = (pokeDataType == 1 || pokeDataType == 3) ? 16 : 8;
		if (pokeDataType >= 0 && pokeDataType <= 3) {
			for (int32_t poke = 0; poke < numPokes; ++poke) {
				int32_t o = ptr + poke * stride;
				struct UprTrainerPokemon* tp = uprTrainerPokemonNew();
				tp->IVs = ((uprReadWord(&g->rom, o) & 0xFF) * 31) / 255;
				tp->level = uprReadWord(&g->rom, o + 2);
				tp->pokemon = g->pokesInternal[uprReadWord(&g->rom, o + 4)];
				if (pokeDataType == 2) {
					tp->heldItem = uprReadWord(&g->rom, o + 6);
				} else if (pokeDataType == 1) {
					for (int m = 0; m < 4; ++m) tp->moves[m] = uprReadWord(&g->rom, o + 6 + m * 2);
				} else if (pokeDataType == 3) {
					tp->heldItem = uprReadWord(&g->rom, o + 6);
					for (int m = 0; m < 4; ++m) tp->moves[m] = uprReadWord(&g->rom, o + 8 + m * 2);
				}
				uprPtrListAdd(&tr->pokemon, tp);
			}
		}
		uprPtrListAdd(out, tr);
	}
	if (g->entry.romType == UPR_ROMTYPE_EM) {
		int32_t mossdeep = uprEntryValue(&g->entry, "MossdeepStevenTeamOffset");
		struct UprTrainer* st = _trainerNew();
		st->offset = mossdeep;
		st->index = amount;
		st->poketype = 1;
		struct UprTrainer* meteor = out->v[C3(emMeteorFallsStevenIndex) - 1];
		st->trainerclass = meteor->trainerclass;
		st->name = _dup(meteor->name);
		st->fullDisplayName = _dup(meteor->fullDisplayName);
		for (int i = 0; i < 3; ++i) {
			int32_t o = mossdeep + i * 20;
			struct UprTrainerPokemon* tp = uprTrainerPokemonNew();
			tp->pokemon = g->pokesInternal[uprReadWord(&g->rom, o)];
			tp->IVs = s[o + 2];
			tp->level = s[o + 3];
			for (int m = 0; m < 4; ++m) tp->moves[m] = uprReadWord(&g->rom, o + 12 + m * 2);
			uprPtrListAdd(&st->pokemon, tp);
		}
		uprPtrListAdd(out, st);
		// Gen3Constants.trainerTagsE + setMultiBattleStatusEm (tables recorded from the jar)
		for (int k = 0; k < UPR_TRAINER_TAGS_EM_LEN; ++k) {
			if ((size_t) UPR_TRAINER_TAGS_EM[k].pos < out->n) {
				((struct UprTrainer*) out->v[UPR_TRAINER_TAGS_EM[k].pos])->tag = UPR_TRAINER_TAGS_EM[k].tag;
			}
		}
		for (int k = 0; k < UPR_TRAINER_MULTI_EM_LEN; ++k) {
			if ((size_t) UPR_TRAINER_MULTI_EM[k].pos < out->n) {
				((struct UprTrainer*) out->v[UPR_TRAINER_MULTI_EM[k].pos])->multiBattleStatus = UPR_TRAINER_MULTI_EM[k].status;
			}
		}
	}
#define TAG_ALL(tbl) \
	for (size_t k = 0; k < sizeof(tbl) / sizeof(tbl[0]); ++k) { \
		if ((size_t) (tbl[k].num - 1) < out->n) ((struct UprTrainer*) out->v[tbl[k].num - 1])->tag = tbl[k].tag; \
	}
	if (g->entry.romType == UPR_ROMTYPE_RUBY || g->entry.romType == UPR_ROMTYPE_SAPP) {
		TAG_ALL(UPR_TRAINER_TAGS_RS)
		if (g->entry.romType == UPR_ROMTYPE_RUBY) {
			TAG_ALL(UPR_TRAINER_TAGS_RUBY)
		} else {
			TAG_ALL(UPR_TRAINER_TAGS_SAPP)
		}
	}
#undef TAG_ALL
	if (g->entry.romType == UPR_ROMTYPE_FRLG) {
		for (int k = 0; k < UPR_TRAINER_TAGS_FRLG_LEN; ++k) {
			if ((size_t) (UPR_TRAINER_TAGS_FRLG[k].num - 1) < out->n) {
				((struct UprTrainer*) out->v[UPR_TRAINER_TAGS_FRLG[k].num - 1])->tag = UPR_TRAINER_TAGS_FRLG[k].tag;
			}
		}
	}
	for (int32_t i = 0; i < tcCount; ++i) free(tcnames[i]);
	free(tcnames);
}

void uprGen3TrainerNames(struct UprGen3* g, char*** out, int32_t* count) {
	int32_t baseOffset = uprEntryValue(&g->entry, "TrainerData");
	int32_t amount = uprEntryValue(&g->entry, "TrainerCount");
	int32_t entryLen = uprEntryValue(&g->entry, "TrainerEntrySize");
	*out = calloc((size_t) amount + 1, sizeof(char*));
	*count = 0;
	for (int32_t i = 1; i < amount; ++i) {
		(*out)[(*count)++] = uprReadString(&g->text, &g->rom, baseOffset + i * entryLen + 4, -1);
	}
}

// ---------------------------------------------------------------- wild encounters

static bool _hasBattleTrappingAbility(const struct UprPokemon* p) {
	if (!p) return false;
	for (int i = 0; i < UPR_GlobalConstants_battleTrappingAbilities_LEN; ++i) {
		if (UPR_GlobalConstants_battleTrappingAbilities[i] == p->ability1 || UPR_GlobalConstants_battleTrappingAbilities[i] == p->ability2) {
			return true;
		}
	}
	return false;
}

static struct UprEncounterSet* _readWildArea(struct UprGen3* g, int32_t offset, int32_t num, char* name) {
	struct UprEncounterSet* es = calloc(1, sizeof(*es));
	const int8_t* s = (const int8_t*) g->rom.data;
	es->rate = s[offset];
	es->displayName = name;
	int32_t dataOffset = uprReadPointer(&g->rom, offset + 4);
	for (int32_t i = 0; i < num; ++i) {
		struct UprEncounter* e = calloc(1, sizeof(*e));
		e->level = s[dataOffset + i * 4];
		e->maxLevel = s[dataOffset + i * 4 + 1];
		e->pokemon = g->pokesInternal[uprReadWord(&g->rom, dataOffset + i * 4 + 2)];
		uprPtrListAdd(&es->encounters, e);
	}
	return es;
}

static bool _seen(const struct UprIntList* l, int32_t v) {
	for (size_t i = 0; i < l->n; ++i) if (l->v[i] == v) return true;
	return false;
}

void uprGen3GetEncounters(struct UprGen3* g, bool useTimeOfDay, struct UprPtrList* out) {
	(void) useTimeOfDay;
	memset(out, 0, sizeof(*out));
	uprGen3PreprocessMaps(g);
	int32_t offs = uprEntryValue(&g->entry, "WildPokemon");
	struct UprIntList seen = { 0 }; // TreeSet<Integer>: only contains/add are used
	const uint8_t* u = g->rom.data;
	int32_t romLen = (int32_t) g->rom.size;
	static const char* const SUFFIX[4] = { " Grass/Cave", " Surfing", " Rock Smash", " Fishing" };
	const int32_t SLOTS[4] = { C3(grassSlots), C3(surfingSlots), C3(rockSmashSlots), C3(fishingSlots) };
	while (true) {
		int32_t bank = u[offs], map = u[offs + 1];
		if (bank == 0xFF && map == 0xFF) {
			break;
		}
		const char* mapName = g->mapNames[bank][map];
		for (int k = 0; k < 4; ++k) {
			int32_t p = uprReadPointer(&g->rom, offs + 4 + k * 4);
			if (p >= 0 && p < romLen && u[p] != 0 && !_seen(&seen, uprReadPointer(&g->rom, p + 4))) {
				uprPtrListAdd(out, _readWildArea(g, p, SLOTS[k], _concat3(mapName, SUFFIX[k], "")));
				uprIntListAdd(&seen, uprReadPointer(&g->rom, p + 4));
			}
		}
		offs += 20;
	}
	size_t nBanned;
	const int32_t* banned = _array(&g->entry, "BattleTrappersBanned", &nBanned);
	if (banned) {
		struct UprPtrList trappers = { 0 };
		for (size_t i = 0; i < g->pokemonList.n; ++i) {
			struct UprPokemon* p = g->pokemonList.v[i];
			if (_hasBattleTrappingAbility(p) && !uprPtrListContains(&trappers, p)) {
				uprPtrListAdd(&trappers, p);
			}
		}
		for (size_t a = 0; a < nBanned; ++a) {
			struct UprEncounterSet* es = out->v[banned[a]];
			for (size_t i = 0; i < trappers.n; ++i) {
				if (!uprPtrListContains(&es->bannedPokemon, trappers.v[i])) {
					uprPtrListAdd(&es->bannedPokemon, trappers.v[i]);
				}
			}
		}
		uprPtrListFree(&trappers);
	}
	uprIntListFree(&seen);
}

// ---------------------------------------------------------------- static Pokemon

static struct UprStaticEncounter* _staticNew(void) {
	return calloc(1, sizeof(struct UprStaticEncounter));
}

// StaticPokemon.getPokemon / getLevel
static struct UprPokemon* _spPokemon(struct UprGen3* g, const struct UprStaticPokemon* sp) {
	return g->pokesInternal[uprReadWord(&g->rom, sp->species[0])];
}
static int32_t _spLevel(struct UprGen3* g, const struct UprStaticPokemon* sp, size_t i) {
	if (sp->nLevel <= i) return 1;
	return (int8_t) g->rom.data[sp->level[i]];
}

// Gen3RomHandler.applyRubyRoamerPatch: makes Ruby's roaming Latios a real species constant the randomizer can change
static void _applyRubyRoamerPatch(struct UprGen3* g) {
	uint8_t* r = g->rom.data;
	int32_t offset = uprEntryValue(&g->entry, "FindMapsWithMonFunctionStartOffset");
	r[offset + 22] = 0x57; // ldr r2, [pc, #0x15C]: the second use of 0x2000000
	uprWriteLong(&g->rom, offset + 128, g->pokedexToInternal[UPR_Species_latios]);
	r[offset + 12] = 0x00;
	r[offset + 13] = 0x00;
	r[offset + 14] = 0x1C;
	r[offset + 15] = 0x48;
	offset = uprEntryValue(&g->entry, "CreateInitialRoamerMonFunctionStartOffset");
	r[offset + 182] = 0x00;
	r[offset + 183] = 0xBD; // pop { pc }
	uprWriteLong(&g->rom, offset + 184, g->pokedexToInternal[UPR_Species_latios]);
	r[offset + 10] = 0x00;
	r[offset + 11] = 0x00;
	r[offset + 12] = 0x2A;
	r[offset + 13] = 0x4E;
}

static void _applyEmeraldRoamerPatch(struct UprGen3* g) {
	int32_t offset = uprEntryValue(&g->entry, "CreateInitialRoamerMonFunctionStartOffset");
	uint8_t* r = g->rom.data;
	r[offset + 14] = 0x41;
	uprWriteLong(&g->rom, offset + 28, g->pokedexToInternal[UPR_Species_latios]);
	r[offset + 8] = 0x00;
	r[offset + 9] = 0x28;
	r[offset + 10] = 0x04;
	r[offset + 11] = 0x4B;
	r[offset + 48] = 0x1A;
	r[offset + 49] = 0x46;
	r[offset + 50] = 0x00;
	r[offset + 51] = 0x00;
}

void uprGen3GetStaticPokemon(struct UprGen3* g, struct UprPtrList* out) {
	memset(out, 0, sizeof(*out));
	size_t nEgg = 0;
	const int32_t* eggs = _array(&g->entry, "StaticEggPokemonOffsets", &nEgg);
	for (size_t i = 0; i < g->entry.nStatic; ++i) {
		struct UprStaticEncounter* se = _staticNew();
		se->pkmn = _spPokemon(g, &g->entry.staticPokemon[i]);
		se->level = _spLevel(g, &g->entry.staticPokemon[i], 0);
		for (size_t k = 0; eggs && k < nEgg; ++k) {
			if (eggs[k] == (int32_t) i) se->isEgg = true;
		}
		uprPtrListAdd(out, se);
	}
	if (uprEntryTweak(&g->entry, "StaticFirstBattleTweak")) {
		int32_t speciesOffset = uprEntryValue(&g->entry, "StaticFirstBattleSpeciesOffset");
		int32_t species = uprReadWord(&g->rom, speciesOffset);
		if (species == 0xFFFF) {
			uprApplyPatch(g, uprEntryTweak(&g->entry, "StaticFirstBattleTweak"));
			species = uprReadWord(&g->rom, speciesOffset);
		}
		struct UprStaticEncounter* se = _staticNew();
		se->pkmn = g->pokesInternal[species];
		se->level = (int8_t) g->rom.data[uprEntryValue(&g->entry, "StaticFirstBattleLevelOffset")];
		uprPtrListAdd(out, se);
	} else if (uprEntryTweak(&g->entry, "GhostMarowakTweak")) {
		size_t n;
		const int32_t* so = _array(&g->entry, "GhostMarowakSpeciesOffsets", &n);
		int32_t species = uprReadWord(&g->rom, so[0]);
		if (species == 0xFFFF) {
			uprApplyPatch(g, uprEntryTweak(&g->entry, "GhostMarowakTweak"));
			species = uprReadWord(&g->rom, so[0]);
		}
		const int32_t* lo = _array(&g->entry, "GhostMarowakLevelOffsets", &n);
		struct UprStaticEncounter* se = _staticNew();
		se->pkmn = g->pokesInternal[species];
		se->level = (int8_t) g->rom.data[lo[0]];
		uprPtrListAdd(out, se);
	}
	// getRoamers
	if (g->entry.romType == UPR_ROMTYPE_RUBY || g->entry.romType == UPR_ROMTYPE_SAPP) {
		if (g->entry.romType == UPR_ROMTYPE_RUBY && uprReadWord(&g->rom, g->entry.roamingPokemon[0].species[0]) == 0) {
			_applyRubyRoamerPatch(g); // before the patch the species offset points at the low bytes of 0x2000000
		}
		struct UprStaticEncounter* se = _staticNew();
		se->pkmn = _spPokemon(g, &g->entry.roamingPokemon[0]);
		se->level = _spLevel(g, &g->entry.roamingPokemon[0], 0);
		uprPtrListAdd(out, se);
	} else if (g->entry.romType == UPR_ROMTYPE_FRLG && uprEntryTweak(&g->entry, "RoamingPokemonTweak")) {
		if (uprReadWord(&g->rom, g->entry.roamingPokemon[0].species[0]) == 0xFFFF) {
			uprApplyPatch(g, uprEntryTweak(&g->entry, "RoamingPokemonTweak"));
		}
		for (size_t i = 0; i < g->entry.nRoaming; ++i) {
			struct UprStaticEncounter* se = _staticNew();
			se->pkmn = _spPokemon(g, &g->entry.roamingPokemon[i]);
			se->level = _spLevel(g, &g->entry.roamingPokemon[i], 0);
			uprPtrListAdd(out, se);
		}
	} else if (g->entry.romType == UPR_ROMTYPE_EM) {
		int32_t first = uprReadWord(&g->rom, g->entry.roamingPokemon[0].species[0]);
		if (first >= g->numInternalPokes + 1) { // pokesInternal.length
			_applyEmeraldRoamerPatch(g);
		}
		size_t n;
		const int32_t* southern = _array(&g->entry, "StaticSouthernIslandOffsets", &n);
		for (size_t i = 0; i < g->entry.nRoaming; ++i) {
			struct UprStaticEncounter* se = _staticNew();
			se->pkmn = _spPokemon(g, &g->entry.roamingPokemon[i]);
			se->level = _spLevel(g, &g->entry.roamingPokemon[i], 0);
			struct UprStaticEncounter* island = out->v[southern[i]];
			uprPtrListAdd(&island->linkedEncounters, se);
		}
	}
}

// ---------------------------------------------------------------- starters, movesets, TMs, tutors

void uprGen3GetStarters(struct UprGen3* g, struct UprPokemon* out[3]) {
	int32_t base = uprEntryValue(&g->entry, "StarterPokemon");
	bool rse = g->entry.romType != UPR_ROMTYPE_FRLG;
	out[0] = g->pokesInternal[uprReadWord(&g->rom, base)];
	out[1] = g->pokesInternal[uprReadWord(&g->rom, base + (rse ? C3(rseStarter2Offset) : C3(frlgStarter2Offset)))];
	out[2] = g->pokesInternal[uprReadWord(&g->rom, base + (rse ? C3(rseStarter3Offset) : C3(frlgStarter3Offset)))];
}

void uprGen3GetStarterHeldItems(struct UprGen3* g, struct UprIntList* out) {
	memset(out, 0, sizeof(*out));
	if (g->entry.romType == UPR_ROMTYPE_FRLG) {
		uprIntListAdd(out, uprReadWord(&g->rom, uprEntryValue(&g->entry, "StarterPokemon") + C3(frlgStarterItemsOffset)));
	} else {
		int32_t base = uprEntryValue(&g->entry, "StarterItems");
		int32_t i1 = g->rom.data[base], i2 = g->rom.data[base + 2];
		uprIntListAdd(out, i2 == 0 ? i1 : i2 + 0xFF);
	}
}

// getMovesLearnt: TreeMap<dex number, List<MoveLearnt>> -> movesets[number] (number 1..pokedexCount)
void uprGen3GetMovesLearnt(struct UprGen3* g, struct UprMovesets* out) {
	out->count = g->pokedexCount + 1;
	out->list = calloc((size_t) out->count, sizeof(*out->list));
	int32_t base = uprEntryValue(&g->entry, "PokemonMovesets");
	const uint8_t* u = g->rom.data;
	for (int32_t i = 1; i <= g->numRealPokemon; ++i) {
		struct UprPokemon* p = g->pokemonList.v[i];
		int32_t loc = uprReadPointer(&g->rom, base + g->pokedexToInternal[p->number] * 4);
		struct UprMoveLearntList* ml = &out->list[p->number];
		ml->present = true;
		while (u[loc] != 0xFF || u[loc + 1] != 0xFF) {
			int32_t move = u[loc];
			int32_t level = (u[loc + 1] & 0xFE) >> 1;
			if (u[loc + 1] & 0x01) move += 0x100;
			if (ml->n == ml->cap) {
				ml->cap = ml->cap ? ml->cap * 2 : 8;
				ml->v = realloc(ml->v, sizeof(*ml->v) * ml->cap);
			}
			ml->v[ml->n].move = move;
			ml->v[ml->n].level = level;
			++ml->n;
			loc += 2;
		}
	}
}

// getEggMoves: TreeMap<dex number, List<Integer>>
void uprGen3GetEggMoves(struct UprGen3* g, struct UprIntListMap* out) {
	out->count = g->pokedexCount + 1;
	out->list = calloc((size_t) out->count, sizeof(*out->list));
	out->present = calloc((size_t) out->count, sizeof(bool));
	int32_t offset = uprEntryValue(&g->entry, "EggMoves");
	int32_t currentSpecies = 0;
	struct UprIntList current = { 0 };
	int32_t val = uprReadWord(&g->rom, offset);
	while (val != 0xFFFF) {
		if (val > 20000) {
			if (current.n > 0) {
				int32_t dex = g->internalToPokedex[currentSpecies];
				uprIntListFree(&out->list[dex]);
				out->list[dex] = current;
				out->present[dex] = true;
			} else {
				uprIntListFree(&current);
			}
			currentSpecies = val - 20000;
			memset(&current, 0, sizeof(current));
		} else {
			uprIntListAdd(&current, val);
		}
		offset += 2;
		val = uprReadWord(&g->rom, offset);
	}
	if (current.n > 0) {
		int32_t dex = g->internalToPokedex[currentSpecies];
		uprIntListFree(&out->list[dex]);
		out->list[dex] = current;
		out->present[dex] = true;
	}
}

void uprGen3GetTMMoves(struct UprGen3* g, struct UprIntList* out) {
	memset(out, 0, sizeof(*out));
	int32_t offset = uprEntryValue(&g->entry, "TmMoves");
	for (int32_t i = 1; i <= C3(tmCount); ++i) {
		uprIntListAdd(out, uprReadWord(&g->rom, offset + (i - 1) * 2));
	}
}

// getTMHMCompatibility: TreeMap<Pokemon (by number), boolean[tmCount + hmCount + 1]> -> compat[number]
void uprGen3GetTMHMCompatibility(struct UprGen3* g, struct UprCompat* out) {
	out->width = C3(tmCount) + C3(hmCount) + 1;
	out->count = g->pokedexCount + 1;
	out->flags = calloc((size_t) out->count, sizeof(bool*));
	int32_t offset = uprEntryValue(&g->entry, "PokemonTMHMCompat");
	for (int32_t i = 1; i <= g->numRealPokemon; ++i) {
		struct UprPokemon* p = g->pokemonList.v[i];
		int32_t co = offset + g->pokedexToInternal[p->number] * 8;
		bool* flags = calloc((size_t) out->width, sizeof(bool));
		for (int j = 0; j < 8; ++j) {
			int32_t b = g->rom.data[co + j];
			for (int k = 0; k < 8 && (j * 8 + 1 + k) < out->width; ++k) {
				flags[j * 8 + 1 + k] = ((b >> k) & 1) == 1;
			}
		}
		out->flags[p->number] = flags;
	}
}

bool uprGen3HasMoveTutors(const struct UprGen3* g) {
	return g->entry.romType == UPR_ROMTYPE_EM || g->entry.romType == UPR_ROMTYPE_FRLG;
}

void uprGen3GetMoveTutorMoves(struct UprGen3* g, struct UprIntList* out) {
	memset(out, 0, sizeof(*out));
	if (!uprGen3HasMoveTutors(g)) return;
	int32_t moveCount = uprEntryValue(&g->entry, "MoveTutorMoves");
	int32_t offset = uprEntryValue(&g->entry, "MoveTutorData");
	for (int32_t i = 0; i < moveCount; ++i) {
		uprIntListAdd(out, uprReadWord(&g->rom, offset + i * 2));
	}
}

// ---------------------------------------------------------------- trades, items

void uprGen3GetIngameTrades(struct UprGen3* g, struct UprPtrList* out) {
	memset(out, 0, sizeof(*out));
	int32_t tableOffset = uprEntryValue(&g->entry, "TradeTableOffset");
	int32_t tableSize = uprEntryValue(&g->entry, "TradeTableSize");
	size_t nUnused = 0;
	const int32_t* unused = _array(&g->entry, "TradesUnused", &nUnused);
	size_t unusedOffset = 0;
	for (int32_t entry = 0; entry < tableSize; ++entry) {
		if (unusedOffset < nUnused && unused[unusedOffset] == entry) {
			++unusedOffset;
			continue;
		}
		struct UprIngameTrade* t = calloc(1, sizeof(*t));
		int32_t o = tableOffset + entry * 60;
		t->nickname = uprReadString(&g->text, &g->rom, o, -1);
		t->givenPokemon = g->pokesInternal[uprReadWord(&g->rom, o + 12)];
		for (int i = 0; i < 6; ++i) t->ivs[i] = g->rom.data[o + 14 + i];
		t->otId = uprReadWord(&g->rom, o + 24);
		t->item = uprReadWord(&g->rom, o + 40);
		t->otName = uprReadString(&g->text, &g->rom, o + 43, -1);
		t->requestedPokemon = g->pokesInternal[uprReadWord(&g->rom, o + 56)];
		uprPtrListAdd(out, t);
	}
}

static bool _baseAllowed(int32_t item) { // Gen3Constants.allowedItems (the static list, not the handler's copy)
	return item >= 0 && item < UPR_Gen3Constants_allowedItems_tms_LEN && UPR_Gen3Constants_allowedItems_items[item];
}
static bool _baseTM(int32_t item) {
	return item >= 0 && item < UPR_Gen3Constants_allowedItems_tms_LEN && UPR_Gen3Constants_allowedItems_tms[item];
}

void uprGen3GetRegularFieldItems(struct UprGen3* g, struct UprIntList* out) {
	memset(out, 0, sizeof(*out));
	uprGen3PreprocessMaps(g);
	for (size_t i = 0; i < g->itemOffs.n; ++i) {
		int32_t item = uprReadWord(&g->rom, g->itemOffs.v[i]);
		if (_baseAllowed(item) && !_baseTM(item)) uprIntListAdd(out, item);
	}
}

void uprGen3GetCurrentFieldTMs(struct UprGen3* g, struct UprIntList* out) {
	memset(out, 0, sizeof(*out));
	uprGen3PreprocessMaps(g);
	for (size_t i = 0; i < g->itemOffs.n; ++i) {
		int32_t item = uprReadWord(&g->rom, g->itemOffs.v[i]);
		if (_baseTM(item)) {
			int32_t tm = item - C3(tmItemOffset) + 1;
			bool have = false;
			for (size_t k = 0; k < out->n; ++k) if (out->v[k] == tm) have = true;
			if (!have) uprIntListAdd(out, tm);
		}
	}
}

void uprGen3GetPickupItems(struct UprGen3* g, struct UprPtrList* out) {
	memset(out, 0, sizeof(*out));
	int32_t count = uprEntryValue(&g->entry, "PickupItemCount");
	int32_t size = g->entry.romType == UPR_ROMTYPE_EM ? 2 : 4;
	if (g->pickupItemsTableOffset == 0) {
		int32_t offset = uprFind(&g->rom, uprEntryString(&g->entry, "PickupTableStartLocator"));
		if (offset > 0) g->pickupItemsTableOffset = offset;
	}
	if (g->pickupItemsTableOffset > 0) {
		for (int32_t i = 0; i < count; ++i) {
			struct UprPickupItem* p = calloc(1, sizeof(*p));
			p->item = uprReadWord(&g->rom, g->pickupItemsTableOffset + size * i);
			uprPtrListAdd(out, p);
		}
	}
	if (out->n > 0) {
#define PROB(i, lr) ((struct UprPickupItem*) out->v[(i)])->probabilities[(lr)]
		for (int lr = 0; lr < 10; ++lr) {
			if (g->entry.romType == UPR_ROMTYPE_RUBY || g->entry.romType == UPR_ROMTYPE_SAPP) {
				PROB(0, lr) = 30;
				PROB(7, lr) = 5;
				PROB(8, lr) = 4;
				PROB(9, lr) = 1;
				for (int i = 1; i < 7; ++i) PROB(i, lr) = 10;
			} else if (g->entry.romType == UPR_ROMTYPE_FRLG) {
				PROB(0, lr) = 15;
				for (int i = 1; i < 7; ++i) PROB(i, lr) = 10;
				for (int i = 7; i < 11; ++i) PROB(i, lr) = 5;
				for (int i = 11; i < 16; ++i) PROB(i, lr) = 1;
			} else {
				int common = lr, rare = 18 + lr;
				PROB(common, lr) = 30;
				for (int i = 1; i < 7; ++i) PROB(common + i, lr) = 10;
				PROB(common + 7, lr) = 4;
				PROB(common + 8, lr) = 4;
				PROB(rare, lr) = 1;
				PROB(rare + 1, lr) = 1;
			}
		}
#undef PROB
	}
}
