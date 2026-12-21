/* ironmon-3ds: randomizer port: Gen3RomHandler. See upr-gen3.h. Method names follow the Java.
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

// ---------------------------------------------------------------- model helpers

void uprPtrListAdd(struct UprPtrList* l, void* p) {
	if (l->n == l->cap) {
		l->cap = l->cap ? l->cap * 2 : 8;
		l->v = realloc(l->v, sizeof(void*) * l->cap);
		if (!l->v) {
			abort();
		}
	}
	l->v[l->n++] = p;
}

void uprPtrListFree(struct UprPtrList* l) {
	free(l->v);
	memset(l, 0, sizeof(*l));
}

bool uprPtrListContains(const struct UprPtrList* l, const void* p) {
	for (size_t i = 0; i < l->n; ++i) {
		if (l->v[i] == p) {
			return true;
		}
	}
	return false;
}

static char* _dup(const char* s) {
	size_t n = strlen(s);
	char* r = malloc(n + 1);
	memcpy(r, s, n + 1);
	return r;
}

struct UprPokemon* uprPokemonNew(void) {
	struct UprPokemon* p = calloc(1, sizeof(*p));
	p->formeSuffix = _dup("");
	p->primaryType = p->secondaryType = -1;
	p->growthCurve = -1;
	return p;
}

struct UprMove* uprMoveNew(void) {
	struct UprMove* m = calloc(1, sizeof(*m));
	for (int i = 0; i < 3; ++i) {
		m->statChanges[i].type = UPR_STAT_CHANGE_TYPE_NONE;
	}
	m->statChangeMoveType = UPR_STAT_CHANGE_MOVE_TYPE_NONE_OR_UNKNOWN;
	m->statusMoveType = UPR_STATUS_MOVE_TYPE_NONE_OR_UNKNOWN;
	m->statusType = UPR_STATUS_TYPE_NONE;
	m->criticalChance = UPR_CRITICAL_CHANCE_NORMAL;
	m->type = -1;
	m->category = -1;
	m->hitCount = 1;
	return m;
}

static bool _listHas(const int32_t* list, size_t n, int32_t v) {
	for (size_t i = 0; i < n; ++i) {
		if (list[i] == v) {
			return true;
		}
	}
	return false;
}
#define CONTAINS(list, v) _listHas(list, list##_LEN, (v))

// Gen3Constants.typeTable[b]: -1 = null
static int32_t _type(uint8_t b) {
	return UPR_Gen3Constants_typeTable[b];
}

// ExpCurve.fromByte
static int32_t _expCurve(int8_t b) {
	switch (b) {
	case 0: return UPR_EXP_CURVE_MEDIUM_FAST;
	case 1: return UPR_EXP_CURVE_ERRATIC;
	case 2: return UPR_EXP_CURVE_FLUCTUATING;
	case 3: return UPR_EXP_CURVE_MEDIUM_SLOW;
	case 4: return UPR_EXP_CURVE_FAST;
	case 5: return UPR_EXP_CURVE_SLOW;
	}
	return -1;
}

// ---------------------------------------------------------------- ItemList

void uprItemListInit(struct UprItemList* l, int32_t highestIndex) {
	l->length = highestIndex + 1;
	l->items = calloc((size_t) l->length, sizeof(bool));
	l->tms = calloc((size_t) l->length, sizeof(bool));
	for (int32_t i = 1; i <= highestIndex; ++i) {
		l->items[i] = true;
	}
}

void uprItemListFromTables(struct UprItemList* l, const int32_t* items, const int32_t* tms, int32_t length) {
	l->length = length;
	l->items = calloc((size_t) length, sizeof(bool));
	l->tms = calloc((size_t) length, sizeof(bool));
	for (int32_t i = 0; i < length; ++i) {
		l->items[i] = items[i] != 0;
		l->tms[i] = tms[i] != 0;
	}
}

void uprItemListCopy(struct UprItemList* dst, const struct UprItemList* src) {
	uprItemListInit(dst, src->length - 1);
	memcpy(dst->items, src->items, sizeof(bool) * (size_t) src->length);
	memcpy(dst->tms, src->tms, sizeof(bool) * (size_t) src->length);
}

void uprItemListFree(struct UprItemList* l) {
	free(l->items);
	free(l->tms);
	memset(l, 0, sizeof(*l));
}

bool uprItemListIsTM(const struct UprItemList* l, int32_t index) {
	return index >= 0 && index < l->length && l->tms[index];
}

bool uprItemListIsAllowed(const struct UprItemList* l, int32_t index) {
	return index >= 0 && index < l->length && l->items[index]; // Java bounds-checks against tms.length (same length)
}

void uprItemListBanSingle(struct UprItemList* l, int32_t index) {
	l->items[index] = false;
}

// java.util.zip.CRC32
static int64_t _crc32(const uint8_t* data, size_t n) {
	static uint32_t table[256];
	static bool ready = false;
	if (!ready) {
		for (uint32_t i = 0; i < 256; ++i) {
			uint32_t c = i;
			for (int k = 0; k < 8; ++k) {
				c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
			}
			table[i] = c;
		}
		ready = true;
	}
	// slicing-by-4 (same CRC-32 as java.util.zip.CRC32, four bytes per step); t1..t3 built from table
	static uint32_t t1[256], t2[256], t3[256];
	static bool sliced = false;
	if (!sliced) {
		for (int i = 0; i < 256; ++i) {
			t1[i] = (table[i] >> 8) ^ table[table[i] & 0xFF];
			t2[i] = (t1[i] >> 8) ^ table[t1[i] & 0xFF];
			t3[i] = (t2[i] >> 8) ^ table[t2[i] & 0xFF];
		}
		sliced = true;
	}
	uint32_t crc = 0xFFFFFFFFu;
	size_t i = 0;
	for (; i + 4 <= n; i += 4) {
		crc ^= (uint32_t) data[i] | ((uint32_t) data[i + 1] << 8) | ((uint32_t) data[i + 2] << 16) | ((uint32_t) data[i + 3] << 24);
		crc = t3[crc & 0xFF] ^ t2[(crc >> 8) & 0xFF] ^ t1[(crc >> 16) & 0xFF] ^ table[crc >> 24];
	}
	for (; i < n; ++i) {
		crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
	}
	return (int64_t) (crc ^ 0xFFFFFFFFu);
}

// ---------------------------------------------------------------- detection

static bool _romCode(const struct UprRom* r, const char* code) {
	size_t n = strlen(code);
	return r->size >= 0xAC + n && !memcmp(r->data + 0xAC, code, n);
}

static bool _romName(const struct UprRom* r, const char* name) {
	size_t n = strlen(name);
	return r->size >= 0xA0 + n && !memcmp(r->data + 0xA0, name, n);
}

static bool _detectRomInner(struct UprGen3* g) {
	size_t size = g->rom.size;
	if (size != C3(size8M) && size != C3(size16M) && size != C3(size32M)) {
		return false;
	}
	if (_romName(&g->rom, C3(unofficialEmeraldROMName))) {
		g->rom.data[C3(romCodeOffset)] = 'B';
		g->rom.data[C3(romCodeOffset) + 1] = 'P';
		g->rom.data[C3(romCodeOffset) + 2] = 'E';
		g->rom.data[C3(romCodeOffset) + 3] = 'T';
		g->rom.data[C3(headerChecksumOffset)] = 0x66;
	}
	if (uprFind(&g->rom, C3(wildPokemonPointerPrefix)) == -1) {
		return false;
	}
	if (uprFind(&g->rom, C3(mapBanksPointerPrefix)) == -1) {
		return false;
	}
	struct UprIntList l = { 0 };
	uprFindMultiple(&g->rom, C3(pokedexOrderPointerPrefix), &l);
	size_t n = l.n;
	uprIntListFree(&l);
	if (n != 3) {
		return false;
	}
	for (size_t i = 0; i < g->roms.n; ++i) {
		if (_romCode(&g->rom, g->roms.e[i].romCode) && g->rom.data[C3(romVersionOffset)] == g->roms.e[i].version) {
			return true;
		}
	}
	return false;
}

// ---------------------------------------------------------------- loaders

static void _loadPokemonNames(struct UprGen3* g) {
	int32_t offs = uprEntryValue(&g->entry, "PokemonNames");
	int32_t nameLen = uprEntryValue(&g->entry, "PokemonNameLength");
	int32_t count = uprEntryValue(&g->entry, "PokemonCount");
	g->pokeNames = calloc((size_t) count + 1, sizeof(char*));
	for (int32_t i = 1; i <= count; ++i) {
		g->pokeNames[i] = uprReadString(&g->text, &g->rom, offs + i * nameLen, nameLen);
	}
}

static bool _matches(const struct UprRom* r, int32_t offset, const int32_t* sig, size_t n) {
	for (size_t i = 0; i < n; ++i) {
		if ((size_t) offset + i >= r->size) {
			return false;
		}
		if (r->data[offset + i] != (uint8_t) sig[i]) {
			return false;
		}
	}
	return true;
}

static void _asciiLower(char* s) {
	for (; *s; ++s) {
		if (*s >= 'A' && *s <= 'Z') {
			*s += 'a' - 'A';
		}
	}
}

static void _loadPokedex(struct UprGen3* g) {
	int32_t pdOffset = uprEntryValue(&g->entry, "PokedexOrder");
	int32_t n = uprEntryValue(&g->entry, "PokemonCount");
	int32_t maxPokedex = 0;
	g->internalToPokedex = calloc((size_t) n + 1, sizeof(int32_t));
	g->pokedexToInternal = calloc((size_t) n + 1, sizeof(int32_t));
	for (int32_t i = 1; i <= n; ++i) {
		int32_t dexEntry = uprReadWord(&g->rom, pdOffset + (i - 1) * 2);
		if (dexEntry != 0) {
			g->internalToPokedex[i] = dexEntry;
			if (g->pokedexToInternal[dexEntry] == 0) {
				g->pokedexToInternal[dexEntry] = i;
			}
			if (dexEntry > maxPokedex) {
				maxPokedex = dexEntry;
			}
		}
	}
	if (maxPokedex == C3(unhackedMaxPokedex)) {
		int32_t offs = uprEntryValue(&g->entry, "PokemonStats");
		int32_t usedSlots = 0;
		for (int32_t i = 0; i < C3(unhackedMaxPokedex) - C3(unhackedRealPokedex); ++i) {
			int32_t pokeSlot = C3(hoennPokesStart) + i;
			int32_t pokeOffs = offs + pokeSlot * C3(baseStatsEntrySize);
			char* lowerName = _dup(g->pokeNames[pokeSlot]); // ASCII lowering is enough for these comparisons
			_asciiLower(lowerName);
			if (!_matches(&g->rom, pokeOffs, C3(emptyPokemonSig), C3(emptyPokemonSig_LEN)) && !strstr(lowerName, "unused")
			    && strcmp(lowerName, "?") && strcmp(lowerName, "-")) {
				++usedSlots;
				g->pokedexToInternal[C3(unhackedRealPokedex) + usedSlots] = pokeSlot;
				g->internalToPokedex[pokeSlot] = C3(unhackedRealPokedex) + usedSlots;
			} else {
				g->internalToPokedex[pokeSlot] = 0;
			}
			free(lowerName);
		}
		for (int32_t i = usedSlots + 1; i <= C3(unhackedMaxPokedex) - C3(unhackedRealPokedex); ++i) {
			g->pokedexToInternal[C3(unhackedRealPokedex) + i] = 0;
		}
		if (usedSlots > 0) {
			g->isRomHack = true;
		}
		g->pokedexCount = C3(unhackedRealPokedex) + usedSlots;
	} else {
		g->isRomHack = true;
		g->pokedexCount = maxPokedex;
	}
}

static void _loadBasicPokeStats(struct UprGen3* g, struct UprPokemon* p, int32_t offset) {
	const uint8_t* d = g->rom.data;
	p->hp = d[offset + C3(bsHPOffset)];
	p->attack = d[offset + C3(bsAttackOffset)];
	p->defense = d[offset + C3(bsDefenseOffset)];
	p->speed = d[offset + C3(bsSpeedOffset)];
	p->spatk = d[offset + C3(bsSpAtkOffset)];
	p->spdef = d[offset + C3(bsSpDefOffset)];
	p->primaryType = _type(d[offset + C3(bsPrimaryTypeOffset)]);
	p->secondaryType = _type(d[offset + C3(bsSecondaryTypeOffset)]);
	if (p->secondaryType == p->primaryType) {
		p->secondaryType = -1;
	}
	p->catchRate = d[offset + C3(bsCatchRateOffset)];
	p->growthCurve = _expCurve((int8_t) d[offset + C3(bsGrowthCurveOffset)]);
	p->ability1 = d[offset + C3(bsAbility1Offset)];
	p->ability2 = d[offset + C3(bsAbility2Offset)];
	int32_t item1 = uprReadWord(&g->rom, offset + C3(bsCommonHeldItemOffset));
	int32_t item2 = uprReadWord(&g->rom, offset + C3(bsRareHeldItemOffset));
	if (item1 == item2) {
		p->guaranteedHeldItem = item1;
		p->commonHeldItem = 0;
		p->rareHeldItem = 0;
	} else {
		p->guaranteedHeldItem = 0;
		p->commonHeldItem = item1;
		p->rareHeldItem = item2;
	}
	p->darkGrassHeldItem = -1;
	p->genderRatio = d[offset + C3(bsGenderRatioOffset)];
}

static void _loadPokemonStats(struct UprGen3* g) {
	g->pokes = calloc((size_t) g->pokedexCount + 1, sizeof(struct UprPokemon*));
	int32_t n = uprEntryValue(&g->entry, "PokemonCount");
	g->numInternalPokes = n;
	g->pokesInternal = calloc((size_t) n + 1, sizeof(struct UprPokemon*));
	int32_t offs = uprEntryValue(&g->entry, "PokemonStats");
	for (int32_t i = 1; i <= n; ++i) {
		struct UprPokemon* pk = uprPokemonNew();
		pk->name = _dup(g->pokeNames[i]);
		pk->number = g->internalToPokedex[i];
		if (pk->number != 0) {
			g->pokes[pk->number] = pk;
		}
		g->pokesInternal[i] = pk;
		_loadBasicPokeStats(g, pk, offs + i * C3(baseStatsEntrySize));
	}
	if (g->entry.romType == UPR_ROMTYPE_FRLG || g->entry.romType == UPR_ROMTYPE_EM) {
		struct UprMapEntry* e = NULL;
		for (size_t i = 0; i < g->entry.strings.n; ++i) {
			if (!strcmp(g->entry.strings.e[i].key, "DeoxysStatPrefix")) {
				e = &g->entry.strings.e[i];
			}
		}
		const char* prefix = e ? e->string : NULL;
		int32_t offset = prefix ? uprFind(&g->rom, prefix) : -1;
		if (offset > 0) {
			offset += (int32_t) strlen(prefix) / 2;
			struct UprPokemon* deoxys = g->pokes[UPR_Species_deoxys];
			deoxys->hp = uprReadWord(&g->rom, offset);
			deoxys->attack = uprReadWord(&g->rom, offset + 2);
			deoxys->defense = uprReadWord(&g->rom, offset + 4);
			deoxys->speed = uprReadWord(&g->rom, offset + 6);
			deoxys->spatk = uprReadWord(&g->rom, offset + 8);
			deoxys->spdef = uprReadWord(&g->rom, offset + 10);
		}
	}
}

static void _constructPokemonList(struct UprGen3* g) {
	memset(&g->pokemonList, 0, sizeof(g->pokemonList));
	if (!g->isRomHack) {
		for (int32_t i = 0; i <= g->pokedexCount; ++i) {
			uprPtrListAdd(&g->pokemonList, g->pokes[i]); // Arrays.asList(pokes): index 0 is null
		}
	} else {
		uprPtrListAdd(&g->pokemonList, NULL);
		for (int32_t i = 1; i <= g->pokedexCount; ++i) {
			struct UprPokemon* pk = g->pokes[i];
			if (pk) {
				char* lowerName = _dup(pk->name);
				_asciiLower(lowerName);
				if (!strstr(lowerName, "unused") && strcmp(lowerName, "?")) {
					uprPtrListAdd(&g->pokemonList, pk);
				}
				free(lowerName);
			}
		}
	}
	g->numRealPokemon = (int32_t) g->pokemonList.n - 1;
}

// Evolution.equals: same from, to and type.
static bool _hasEvo(const struct UprPtrList* l, const struct UprEvolution* e) {
	for (size_t i = 0; i < l->n; ++i) {
		const struct UprEvolution* o = l->v[i];
		if (o->from == e->from && o->to == e->to && o->type == e->type) {
			return true;
		}
	}
	return false;
}

static void _populateEvolutions(struct UprGen3* g) {
	for (int32_t i = 0; i <= g->pokedexCount; ++i) {
		struct UprPokemon* p = g->pokes[i];
		if (p) {
			p->evolutionsFrom.n = 0;
			p->evolutionsTo.n = 0;
		}
	}
	int32_t baseOffset = uprEntryValue(&g->entry, "PokemonEvolutions");
	int32_t n = uprEntryValue(&g->entry, "PokemonCount");
	for (int32_t i = 1; i <= g->numRealPokemon; ++i) {
		struct UprPokemon* pk = g->pokemonList.v[i];
		int32_t idx = g->pokedexToInternal[pk->number];
		int32_t evoOffset = baseOffset + idx * 0x28;
		for (int32_t j = 0; j < 5; ++j) {
			int32_t method = uprReadWord(&g->rom, evoOffset + j * 8);
			int32_t evolvingTo = uprReadWord(&g->rom, evoOffset + j * 8 + 4);
			if (method >= 1 && method <= C3(evolutionMethodCount) && evolvingTo >= 1 && evolvingTo <= n) {
				int32_t extraInfo = uprReadWord(&g->rom, evoOffset + j * 8 + 2);
				struct UprEvolution* evo = calloc(1, sizeof(*evo));
				evo->from = pk;
				evo->to = g->pokesInternal[evolvingTo];
				evo->carryStats = true;
				evo->type = UPR_EVOLUTION_TYPE_FROM_GEN3[method];
				evo->extraInfo = extraInfo;
				evo->formeSuffix = _dup("");
				if (!_hasEvo(&pk->evolutionsFrom, evo)) {
					uprPtrListAdd(&pk->evolutionsFrom, evo);
					uprPtrListAdd(&g->pokesInternal[evolvingTo]->evolutionsTo, evo);
				} else {
					free(evo->formeSuffix);
					free(evo);
				}
			}
		}
		if (pk->evolutionsFrom.n > 1) {
			for (size_t k = 0; k < pk->evolutionsFrom.n; ++k) {
				struct UprEvolution* e = pk->evolutionsFrom.v[k];
				if (e->type != UPR_EVOLUTION_TYPE_LEVEL_CREATE_EXTRA) {
					e->carryStats = false;
				}
			}
		}
	}
}

static void _determineMapBankSizes(struct UprGen3* g) {
	int32_t mbpsOffset = uprEntryValue(&g->entry, "MapHeaders");
	struct UprIntList mapBankOffsets = { 0 };
	int32_t offset = mbpsOffset;
	int32_t romLen = (int32_t) g->rom.size;
	while (true) {
		bool valid = true;
		for (size_t i = 0; i < mapBankOffsets.n; ++i) {
			int32_t mbOffset = mapBankOffsets.v[i];
			if (mbpsOffset < mbOffset && offset >= mbOffset) {
				valid = false;
				break;
			}
		}
		if (!valid) {
			break;
		}
		int32_t newMBOffset = uprReadPointer(&g->rom, offset);
		if (newMBOffset < 0 || newMBOffset >= romLen) {
			break;
		}
		uprIntListAdd(&mapBankOffsets, newMBOffset);
		offset += 4;
	}
	int32_t bankCount = (int32_t) mapBankOffsets.n;
	int32_t* bankMapCounts = calloc((size_t) bankCount + 1, sizeof(int32_t));
	for (int32_t bank = 0; bank < bankCount; ++bank) {
		int32_t baseBankOffset = mapBankOffsets.v[bank];
		int32_t count = 0;
		offset = baseBankOffset;
		while (true) {
			bool valid = true;
			for (size_t i = 0; i < mapBankOffsets.n; ++i) {
				int32_t mbOffset = mapBankOffsets.v[i];
				if (baseBankOffset < mbOffset && offset >= mbOffset) {
					valid = false;
					break;
				}
			}
			if (!valid) {
				break;
			}
			if (baseBankOffset < mbpsOffset && offset >= mbpsOffset) {
				break;
			}
			int32_t newMapOffset = uprReadPointer(&g->rom, offset);
			if (newMapOffset < 0 || newMapOffset >= romLen) {
				break;
			}
			++count;
			offset += 4;
		}
		bankMapCounts[bank] = count;
	}
	uprEntryPut(&g->entry, "MapBankCount", bankCount);
	struct UprMapEntry* e = NULL;
	for (size_t i = 0; i < g->entry.arrayEntries.n; ++i) {
		if (!strcmp(g->entry.arrayEntries.e[i].key, "MapBankSizes")) {
			e = &g->entry.arrayEntries.e[i];
		}
	}
	if (!e) {
		struct UprMap* m = &g->entry.arrayEntries;
		m->e = realloc(m->e, sizeof(*m->e) * (m->n + 1));
		e = &m->e[m->n++];
		memset(e, 0, sizeof(*e));
		e->key = _dup("MapBankSizes");
	} else {
		free(e->array);
	}
	e->array = bankMapCounts;
	e->arrayLen = (size_t) bankCount;
	uprIntListFree(&mapBankOffsets);
}

void uprGen3PreprocessMaps(struct UprGen3* g) {
	if (g->mapLoadingDone) {
		return;
	}
	memset(&g->itemOffs, 0, sizeof(g->itemOffs));
	int32_t bankCount = uprEntryValue(&g->entry, "MapBankCount");
	size_t sizesLen;
	const int32_t* bankMapCounts = uprEntryArray(&g->entry, "MapBankSizes", &sizesLen);
	int32_t itemBall = uprEntryValue(&g->entry, "ItemBallPic");
	g->mapBankCount = bankCount;
	g->mapNames = calloc((size_t) bankCount + 1, sizeof(char**));
	int32_t mbpsOffset = uprEntryValue(&g->entry, "MapHeaders");
	int32_t mapLabels = uprEntryValue(&g->entry, "MapLabels");
	char* labelCache[256] = { 0 }; // Map<Integer, String> mapLabelsM (label is a byte)
	const int8_t* s = (const int8_t*) g->rom.data; // Java bytes are signed
	const uint8_t* u = g->rom.data;
	int32_t romLen = (int32_t) g->rom.size;
	for (int32_t bank = 0; bank < bankCount; ++bank) {
		int32_t bankOffset = uprReadPointer(&g->rom, mbpsOffset + bank * 4);
		g->mapNames[bank] = calloc((size_t) bankMapCounts[bank] + 1, sizeof(char*));
		for (int32_t map = 0; map < bankMapCounts[bank]; ++map) {
			int32_t mhOffset = uprReadPointer(&g->rom, bankOffset + map * 4);
			int32_t mapLabel = u[mhOffset + 0x14];
			if (labelCache[mapLabel]) {
				g->mapNames[bank][map] = labelCache[mapLabel];
			} else {
				if (g->entry.romType == UPR_ROMTYPE_FRLG) {
					g->mapNames[bank][map] = uprReadString(&g->text, &g->rom,
					    uprReadPointer(&g->rom, mapLabels + (mapLabel - C3(frlgMapLabelsStart)) * 4), -1);
				} else {
					g->mapNames[bank][map] = uprReadString(&g->text, &g->rom, uprReadPointer(&g->rom, mapLabels + mapLabel * 8 + 4), -1);
				}
				labelCache[mapLabel] = g->mapNames[bank][map];
			}
			int32_t eventOffset = uprReadPointer(&g->rom, mhOffset + 4);
			if (eventOffset >= 0 && eventOffset < romLen) {
				int32_t pCount = u[eventOffset];
				int32_t spCount = u[eventOffset + 3];
				if (pCount > 0) {
					int32_t peopleOffset = uprReadPointer(&g->rom, eventOffset + 4);
					for (int32_t p = 0; p < pCount; ++p) {
						int32_t pSprite = s[peopleOffset + p * 24 + 1];
						if (pSprite == itemBall && uprReadPointer(&g->rom, peopleOffset + p * 24 + 16) >= 0) {
							int32_t so = uprReadPointer(&g->rom, peopleOffset + p * 24 + 16);
							if (s[so] == 0x1A && s[so + 1] == 0x00 && u[so + 2] == 0x80 && s[so + 5] == 0x1A && s[so + 6] == 0x01
							    && u[so + 7] == 0x80 && s[so + 10] == 0x09 && (s[so + 11] == 0x00 || s[so + 11] == 0x01)) {
								uprIntListAdd(&g->itemOffs, so + 3);
							}
						}
					}
					for (size_t k = 0; k < g->entry.nTmmt; ++k) {
						struct UprTmmtText* tte = &g->entry.tmmt[k];
						if (tte->mapBank == bank && tte->mapNumber == map) {
							int32_t scriptOffset = uprReadPointer(&g->rom, peopleOffset + (tte->personNum - 1) * 24 + 16);
							if (scriptOffset >= 0) {
								if (g->entry.romType == UPR_ROMTYPE_FRLG && tte->isMoveTutor
								    && (tte->number == 5 || (tte->number >= 8 && tte->number <= 11))) {
									scriptOffset = uprReadPointer(&g->rom, scriptOffset + 1);
								} else if (g->entry.romType == UPR_ROMTYPE_FRLG && tte->isMoveTutor && tte->number == 7) {
									scriptOffset = uprReadPointer(&g->rom, scriptOffset + 0x1F);
								}
								int32_t lookAt = scriptOffset + tte->offsetInScript;
								if (lookAt >= 0 && lookAt < romLen - 2) {
									if (s[lookAt + 3] == 0x08 || s[lookAt + 3] == 0x09) {
										tte->actualOffset = lookAt;
									}
								}
							}
						}
					}
				}
				if (spCount > 0) {
					int32_t signpostsOffset = uprReadPointer(&g->rom, eventOffset + 16);
					for (int32_t sp = 0; sp < spCount; ++sp) {
						int32_t spType = s[signpostsOffset + sp * 12 + 5];
						if (spType >= 5 && spType <= 7) {
							int32_t itemHere = uprReadWord(&g->rom, signpostsOffset + sp * 12 + 8);
							if (itemHere != 0) {
								uprIntListAdd(&g->itemOffs, signpostsOffset + sp * 12 + 8);
							}
						}
					}
				}
			}
		}
	}
	g->mapLoadingDone = true;
}

static void _loadAbilityNames(struct UprGen3* g) {
	int32_t nameoffs = uprEntryValue(&g->entry, "AbilityNames");
	int32_t namelen = uprEntryValue(&g->entry, "AbilityNameLength");
	g->abilityNames = calloc((size_t) C3(highestAbilityIndex) + 1, sizeof(char*));
	for (int32_t i = 0; i <= C3(highestAbilityIndex); ++i) {
		g->abilityNames[i] = uprReadString(&g->text, &g->rom, nameoffs + namelen * i, namelen);
	}
}

static void _loadItemNames(struct UprGen3* g) {
	int32_t nameoffs = uprEntryValue(&g->entry, "ItemData");
	int32_t structlen = uprEntryValue(&g->entry, "ItemEntrySize");
	int32_t maxcount = uprEntryValue(&g->entry, "ItemCount");
	g->itemNameCount = maxcount + 1;
	g->itemNames = calloc((size_t) maxcount + 1, sizeof(char*));
	for (int32_t i = 0; i <= maxcount; ++i) {
		g->itemNames[i] = uprReadString(&g->text, &g->rom, nameoffs + structlen * i, -1);
	}
}

static void _statChange(struct UprMove* m, int slot, int32_t type, int32_t stages) {
	m->statChanges[slot].type = type;
	m->statChanges[slot].stages = stages;
}

static void _loadStatChangesFromEffect(struct UprMove* m, int32_t chance) {
	switch (m->effectIndex) {
	case C3(noDamageAtkPlusOneEffect): case C3(noDamageDefPlusOneEffect): case C3(noDamageSpAtkPlusOneEffect):
	case C3(noDamageEvasionPlusOneEffect): case C3(noDamageAtkMinusOneEffect): case C3(noDamageDefMinusOneEffect):
	case C3(noDamageSpeMinusOneEffect): case C3(noDamageAccuracyMinusOneEffect): case C3(noDamageEvasionMinusOneEffect):
	case C3(noDamageAtkPlusTwoEffect): case C3(noDamageDefPlusTwoEffect): case C3(noDamageSpePlusTwoEffect):
	case C3(noDamageSpAtkPlusTwoEffect): case C3(noDamageSpDefPlusTwoEffect): case C3(noDamageAtkMinusTwoEffect):
	case C3(noDamageDefMinusTwoEffect): case C3(noDamageSpeMinusTwoEffect): case C3(noDamageSpDefMinusTwoEffect):
	case C3(minimizeEffect): case C3(swaggerEffect): case C3(defenseCurlEffect): case C3(flatterEffect):
	case C3(chargeEffect): case C3(noDamageAtkAndDefMinusOneEffect): case C3(noDamageDefAndSpDefPlusOneEffect):
	case C3(noDamageAtkAndDefPlusOneEffect): case C3(noDamageSpAtkAndSpDefPlusOneEffect):
	case C3(noDamageAtkAndSpePlusOneEffect):
		m->statChangeMoveType = m->target == 16 ? UPR_STAT_CHANGE_MOVE_TYPE_NO_DAMAGE_USER : UPR_STAT_CHANGE_MOVE_TYPE_NO_DAMAGE_TARGET;
		break;
	case C3(damageAtkMinusOneEffect): case C3(damageDefMinusOneEffect): case C3(damageSpeMinusOneEffect):
	case C3(damageSpAtkMinusOneEffect): case C3(damageSpDefMinusOneEffect): case C3(damageAccuracyMinusOneEffect):
		m->statChangeMoveType = UPR_STAT_CHANGE_MOVE_TYPE_DAMAGE_TARGET;
		break;
	case C3(damageUserDefPlusOneEffect): case C3(damageUserAtkPlusOneEffect): case C3(damageUserAllPlusOneEffect):
	case C3(damageUserAtkAndDefMinusOneEffect): case C3(damageUserSpAtkMinusTwoEffect):
		m->statChangeMoveType = UPR_STAT_CHANGE_MOVE_TYPE_DAMAGE_USER;
		break;
	default:
		return;
	}
#define T(x) UPR_STAT_CHANGE_TYPE_##x
	switch (m->effectIndex) {
	case C3(noDamageAtkPlusOneEffect): case C3(damageUserAtkPlusOneEffect): _statChange(m, 0, T(ATTACK), 1); break;
	case C3(noDamageDefPlusOneEffect): case C3(damageUserDefPlusOneEffect): case C3(defenseCurlEffect):
		_statChange(m, 0, T(DEFENSE), 1); break;
	case C3(noDamageSpAtkPlusOneEffect): case C3(flatterEffect): _statChange(m, 0, T(SPECIAL_ATTACK), 1); break;
	case C3(noDamageEvasionPlusOneEffect): case C3(minimizeEffect): _statChange(m, 0, T(EVASION), 1); break;
	case C3(noDamageAtkMinusOneEffect): case C3(damageAtkMinusOneEffect): _statChange(m, 0, T(ATTACK), -1); break;
	case C3(noDamageDefMinusOneEffect): case C3(damageDefMinusOneEffect): _statChange(m, 0, T(DEFENSE), -1); break;
	case C3(noDamageSpeMinusOneEffect): case C3(damageSpeMinusOneEffect): _statChange(m, 0, T(SPEED), -1); break;
	case C3(noDamageAccuracyMinusOneEffect): case C3(damageAccuracyMinusOneEffect): _statChange(m, 0, T(ACCURACY), -1); break;
	case C3(noDamageEvasionMinusOneEffect): _statChange(m, 0, T(EVASION), -1); break;
	case C3(noDamageAtkPlusTwoEffect): case C3(swaggerEffect): _statChange(m, 0, T(ATTACK), 2); break;
	case C3(noDamageDefPlusTwoEffect): _statChange(m, 0, T(DEFENSE), 2); break;
	case C3(noDamageSpePlusTwoEffect): _statChange(m, 0, T(SPEED), 2); break;
	case C3(noDamageSpAtkPlusTwoEffect): _statChange(m, 0, T(SPECIAL_ATTACK), 2); break;
	case C3(noDamageSpDefPlusTwoEffect): _statChange(m, 0, T(SPECIAL_DEFENSE), 2); break;
	case C3(noDamageAtkMinusTwoEffect): _statChange(m, 0, T(ATTACK), -2); break;
	case C3(noDamageDefMinusTwoEffect): _statChange(m, 0, T(DEFENSE), -2); break;
	case C3(noDamageSpeMinusTwoEffect): _statChange(m, 0, T(SPEED), -2); break;
	case C3(noDamageSpDefMinusTwoEffect): _statChange(m, 0, T(SPECIAL_DEFENSE), -2); break;
	case C3(damageSpAtkMinusOneEffect): _statChange(m, 0, T(SPECIAL_ATTACK), -1); break;
	case C3(damageSpDefMinusOneEffect): _statChange(m, 0, T(SPECIAL_DEFENSE), -1); break;
	case C3(damageUserAllPlusOneEffect): _statChange(m, 0, T(ALL), 1); break;
	case C3(chargeEffect): _statChange(m, 0, T(SPECIAL_DEFENSE), 1); break;
	case C3(damageUserAtkAndDefMinusOneEffect): case C3(noDamageAtkAndDefMinusOneEffect):
		_statChange(m, 0, T(ATTACK), -1);
		_statChange(m, 1, T(DEFENSE), -1);
		break;
	case C3(damageUserSpAtkMinusTwoEffect): _statChange(m, 0, T(SPECIAL_ATTACK), -2); break;
	case C3(noDamageDefAndSpDefPlusOneEffect):
		_statChange(m, 0, T(DEFENSE), 1);
		_statChange(m, 1, T(SPECIAL_DEFENSE), 1);
		break;
	case C3(noDamageAtkAndDefPlusOneEffect):
		_statChange(m, 0, T(ATTACK), 1);
		_statChange(m, 1, T(DEFENSE), 1);
		break;
	case C3(noDamageSpAtkAndSpDefPlusOneEffect):
		_statChange(m, 0, T(SPECIAL_ATTACK), 1);
		_statChange(m, 1, T(SPECIAL_DEFENSE), 1);
		break;
	case C3(noDamageAtkAndSpePlusOneEffect):
		_statChange(m, 0, T(ATTACK), 1);
		_statChange(m, 1, T(SPEED), 1);
		break;
	}
	if (m->statChangeMoveType == UPR_STAT_CHANGE_MOVE_TYPE_DAMAGE_TARGET || m->statChangeMoveType == UPR_STAT_CHANGE_MOVE_TYPE_DAMAGE_USER) {
		for (int i = 0; i < 3; ++i) {
			if (m->statChanges[i].type != T(NONE)) {
				m->statChanges[i].percentChance = chance;
				if (m->statChanges[i].percentChance == 0.0) {
					m->statChanges[i].percentChance = 100.0;
				}
			}
		}
	}
#undef T
}

static void _loadStatusFromEffect(struct UprMove* m, int32_t chance) {
	if (m->number == UPR_Moves_bounce) {
		m->statusMoveType = UPR_STATUS_MOVE_TYPE_DAMAGE;
		m->statusType = UPR_STATUS_TYPE_PARALYZE;
		m->statusPercentChance = chance;
		return;
	}
	switch (m->effectIndex) {
	case C3(noDamageSleepEffect): case C3(toxicEffect): case C3(noDamageConfusionEffect): case C3(noDamagePoisonEffect):
	case C3(noDamageParalyzeEffect): case C3(noDamageBurnEffect): case C3(swaggerEffect): case C3(flatterEffect):
	case C3(teeterDanceEffect):
		m->statusMoveType = UPR_STATUS_MOVE_TYPE_NO_DAMAGE;
		break;
	case C3(damagePoisonEffect): case C3(damageBurnEffect): case C3(damageFreezeEffect): case C3(damageParalyzeEffect):
	case C3(damageConfusionEffect): case C3(twineedleEffect): case C3(damageBurnAndThawUserEffect): case C3(thunderEffect):
	case C3(blazeKickEffect): case C3(poisonFangEffect): case C3(poisonTailEffect):
		m->statusMoveType = UPR_STATUS_MOVE_TYPE_DAMAGE;
		break;
	default:
		return;
	}
#define S(x) UPR_STATUS_TYPE_##x
	switch (m->effectIndex) {
	case C3(noDamageSleepEffect): m->statusType = S(SLEEP); break;
	case C3(damagePoisonEffect): case C3(noDamagePoisonEffect): case C3(twineedleEffect): case C3(poisonTailEffect):
		m->statusType = S(POISON); break;
	case C3(damageBurnEffect): case C3(damageBurnAndThawUserEffect): case C3(noDamageBurnEffect): case C3(blazeKickEffect):
		m->statusType = S(BURN); break;
	case C3(damageFreezeEffect): m->statusType = S(FREEZE); break;
	case C3(damageParalyzeEffect): case C3(noDamageParalyzeEffect): case C3(thunderEffect): m->statusType = S(PARALYZE); break;
	case C3(toxicEffect): case C3(poisonFangEffect): m->statusType = S(TOXIC_POISON); break;
	case C3(noDamageConfusionEffect): case C3(damageConfusionEffect): case C3(swaggerEffect): case C3(flatterEffect):
	case C3(teeterDanceEffect):
		m->statusType = S(CONFUSION); break;
	}
#undef S
	if (m->statusMoveType == UPR_STATUS_MOVE_TYPE_DAMAGE) {
		m->statusPercentChance = chance;
		if (m->statusPercentChance == 0.0) {
			m->statusPercentChance = 100.0;
		}
	}
}

static void _loadMiscMoveInfoFromEffect(struct UprMove* m, int32_t chance) {
	switch (m->effectIndex) {
	case C3(increasedCritEffect): case C3(blazeKickEffect): case C3(poisonTailEffect):
		m->criticalChance = UPR_CRITICAL_CHANCE_INCREASED;
		break;
	case C3(futureSightAndDoomDesireEffect): case C3(spitUpEffect):
		m->criticalChance = UPR_CRITICAL_CHANCE_NONE;
		// The Java has no break here, so these also get a flinch chance. Kept on purpose.
		__attribute__((fallthrough));
	case C3(flinchEffect): case C3(snoreEffect): case C3(twisterEffect): case C3(flinchWithMinimizeBonusEffect):
	case C3(fakeOutEffect):
		m->flinchPercentChance = chance;
		break;
	case C3(damageAbsorbEffect): case C3(dreamEaterEffect):
		m->absorbPercent = 50;
		break;
	case C3(damageRecoil25PercentEffect):
		m->recoilPercent = 25;
		break;
	case C3(damageRecoil33PercentEffect):
		m->recoilPercent = 33;
		break;
	case C3(bindingEffect): case C3(trappingEffect):
		m->isTrapMove = true;
		break;
	case C3(razorWindEffect): case C3(skullBashEffect): case C3(solarbeamEffect): case C3(semiInvulnerableEffect):
		m->isChargeMove = true;
		break;
	case C3(rechargeEffect):
		m->isRechargeMove = true;
		break;
	case C3(skyAttackEffect):
		m->criticalChance = UPR_CRITICAL_CHANCE_INCREASED;
		m->flinchPercentChance = chance;
		m->isChargeMove = true;
		break;
	}
}

static void _loadMoves(struct UprGen3* g) {
	int32_t moveCount = uprEntryValue(&g->entry, "MoveCount");
	g->moveCount = moveCount;
	g->moves = calloc((size_t) moveCount + 1, sizeof(struct UprMove*));
	int32_t offs = uprEntryValue(&g->entry, "MoveData");
	int32_t nameoffs = uprEntryValue(&g->entry, "MoveNames");
	int32_t namelen = uprEntryValue(&g->entry, "MoveNameLength");
	const uint8_t* d = g->rom.data;
	for (int32_t i = 1; i <= moveCount; ++i) {
		struct UprMove* m = uprMoveNew();
		g->moves[i] = m;
		int32_t o = offs + i * 0xC;
		m->name = uprReadString(&g->text, &g->rom, nameoffs + i * namelen, namelen);
		m->number = i;
		m->internalId = i;
		m->effectIndex = d[o];
		m->hitratio = d[o + 3];
		m->power = d[o + 1];
		m->pp = d[o + 4];
		m->type = _type((uint8_t) (int8_t) d[o + 2]); // Java indexes typeTable with a signed byte; >= 0x80 would throw
		m->target = d[o + 6];
		m->category = CONTAINS(UPR_GBConstants_physicalTypes, m->type) ? UPR_MOVE_CATEGORY_PHYSICAL : UPR_MOVE_CATEGORY_SPECIAL;
		if (m->power == 0 && !CONTAINS(UPR_GlobalConstants_noPowerNonStatusMoves, i)) {
			m->category = UPR_MOVE_CATEGORY_STATUS;
		}
		m->priority = (int8_t) d[o + 7];
		int32_t flags = d[o + 8];
		m->makesContact = (flags & 1) != 0;
		m->isSoundMove = CONTAINS(UPR_Gen3Constants_soundMoves, m->number);
		if (i == UPR_Moves_swift) {
			g->perfectAccuracy = (int32_t) m->hitratio;
		}
		if (CONTAINS(UPR_GlobalConstants_normalMultihitMoves, i)) {
			m->hitCount = 3;
		} else if (CONTAINS(UPR_GlobalConstants_doubleHitMoves, i)) {
			m->hitCount = 2;
		} else if (i == UPR_Moves_tripleKick) {
			m->hitCount = 2.71;
		}
		int32_t chance = d[o + 5];
		_loadStatChangesFromEffect(m, chance);
		_loadStatusFromEffect(m, chance);
		_loadMiscMoveInfoFromEffect(m, chance);
	}
}

// ---------------------------------------------------------------- load

// Gen3RomHandler.findPointerPrefixAndSuffix: offset of a pointer sitting between prefix and suffix bytes, or -1
static int _hexBytes(const char* hex, uint8_t* out, int max) {
	int n = (int) strlen(hex);
	if (n % 2) return -1;
	n /= 2;
	if (n > max) return -1;
	for (int i = 0; i < n; ++i) {
		unsigned v;
		if (sscanf(hex + i * 2, "%2x", &v) != 1) return -1;
		out[i] = (uint8_t) v;
	}
	return n;
}

static int32_t _findPointerPrefixAndSuffix(struct UprGen3* g, const char* prefix, const char* suffix) {
	uint8_t pre[64], suf[64];
	int np = _hexBytes(prefix, pre, (int) sizeof(pre)), ns = _hexBytes(suffix, suf, (int) sizeof(suf));
	if (np < 0 || ns < 0) return -1;
	const uint8_t* rom = g->rom.data;
	int32_t len = (int32_t) g->rom.size;
	struct UprIntList offs = { 0 };
	int32_t found = -1;
	if (np >= ns) { // prefix first
		uprSearch(rom, 0, len, pre, np, &offs);
		for (size_t k = 0; k < offs.n && found < 0; ++k) {
			int32_t prefOffset = offs.v[k];
			if (prefOffset + 4 + ns > len) continue;
			int32_t ptrOffset = prefOffset + np;
			int32_t pv = uprReadPointer(&g->rom, ptrOffset);
			if (pv < 0 || pv >= len) continue;
			if (!memcmp(rom + ptrOffset + 4, suf, (size_t) ns)) found = ptrOffset;
		}
	} else { // suffix first
		uprSearch(rom, 0, len, suf, ns, &offs);
		for (size_t k = 0; k < offs.n && found < 0; ++k) {
			int32_t suffOffset = offs.v[k];
			if (suffOffset - 4 - np < 0) continue;
			int32_t ptrOffset = suffOffset - 4;
			int32_t pv = uprReadPointer(&g->rom, ptrOffset);
			if (pv < 0 || pv >= len) continue;
			if (!memcmp(rom + ptrOffset - np, pre, (size_t) np)) found = ptrOffset;
		}
	}
	uprIntListFree(&offs);
	return found;
}

bool uprGen3Load(struct UprGen3* g, uint8_t* data, size_t size, const char* iniText, const char* tblText,
                 void (*log)(const char*)) {
	memset(g, 0, sizeof(*g));
	g->log = log;
	g->rom.data = data;
	g->rom.size = size;
	uprParseGen3Offsets(iniText, &g->roms, log);
	if (!_detectRomInner(g)) {
		return false;
	}
	g->originalCRC32 = _crc32(g->rom.data, g->rom.size); // originalRom = copy after detectRom
	// loadedRom()
	for (size_t i = 0; i < g->roms.n; ++i) {
		if (_romCode(&g->rom, g->roms.e[i].romCode) && g->rom.data[0xBC] == g->roms.e[i].version) {
			uprRomEntryCopy(&g->entry, &g->roms.e[i]);
			break;
		}
	}
	g->isRomHack = false;
	struct UprIntList pdo = { 0 };
	uprFindMultiple(&g->rom, C3(pokedexOrderPointerPrefix), &pdo);
	uprEntryPut(&g->entry, "PokedexOrder", uprReadPointer(&g->rom, pdo.v[1] + 16));
	uprIntListFree(&pdo);
	if (g->entry.romType == UPR_ROMTYPE_RUBY || g->entry.romType == UPR_ROMTYPE_SAPP) {
		// Ruby/Sapphire: these three are found by code patterns; the other tables come from the offsets ini
		int32_t baseNomOffset = uprFind(&g->rom, C3(rsPokemonNamesPointerSuffix));
		uprEntryPut(&g->entry, "PokemonNames", uprReadPointer(&g->rom, baseNomOffset - 4));
		uprEntryPut(&g->entry, "FrontSprites", uprReadPointer(&g->rom, _findPointerPrefixAndSuffix(g, C3(rsFrontSpritesPointerPrefix),
		                                                                                         C3(rsFrontSpritesPointerSuffix))));
		uprEntryPut(&g->entry, "PokemonPalettes", uprReadPointer(&g->rom, _findPointerPrefixAndSuffix(g, C3(rsPokemonPalettesPointerPrefix),
		                                                                                            C3(rsPokemonPalettesPointerSuffix))));
	} else {
	uprEntryPut(&g->entry, "PokemonNames", uprReadPointer(&g->rom, C3(efrlgPokemonNamesPointer)));
	uprEntryPut(&g->entry, "MoveNames", uprReadPointer(&g->rom, C3(efrlgMoveNamesPointer)));
	uprEntryPut(&g->entry, "AbilityNames", uprReadPointer(&g->rom, C3(efrlgAbilityNamesPointer)));
	uprEntryPut(&g->entry, "ItemData", uprReadPointer(&g->rom, C3(efrlgItemDataPointer)));
	uprEntryPut(&g->entry, "MoveData", uprReadPointer(&g->rom, C3(efrlgMoveDataPointer)));
	uprEntryPut(&g->entry, "PokemonStats", uprReadPointer(&g->rom, C3(efrlgPokemonStatsPointer)));
	uprEntryPut(&g->entry, "FrontSprites", uprReadPointer(&g->rom, C3(efrlgFrontSpritesPointer)));
	uprEntryPut(&g->entry, "PokemonPalettes", uprReadPointer(&g->rom, C3(efrlgPokemonPalettesPointer)));
	uprEntryPut(&g->entry, "MoveTutorCompatibility",
	            uprEntryValue(&g->entry, "MoveTutorData") + uprEntryValue(&g->entry, "MoveTutorMoves") * 2);
	}
	uprLoadTextTable(&g->text, tblText);
	if (!strcmp(g->entry.romCode, "BPRE") && g->entry.version == 0) {
		return false; // basicBPRE10HackSupport not ported yet (FireRed 1.0 hacks)
	}
	_loadPokemonNames(g);
	_loadPokedex(g);
	_loadPokemonStats(g);
	_constructPokemonList(g);
	_populateEvolutions(g);
	_loadMoves(g);
	struct UprIntList l = { 0 };
	uprFindMultiple(&g->rom, C3(wildPokemonPointerPrefix), &l);
	uprEntryPut(&g->entry, "WildPokemon", uprReadPointer(&g->rom, l.v[0] + 12));
	uprIntListFree(&l);
	uprFindMultiple(&g->rom, C3(mapBanksPointerPrefix), &l);
	uprEntryPut(&g->entry, "MapHeaders", uprReadPointer(&g->rom, l.v[0] + 12));
	uprIntListFree(&l);
	_determineMapBankSizes(g);
	if (g->entry.romType == UPR_ROMTYPE_FRLG) {
		uprEntryPut(&g->entry, "MapLabels", uprReadPointer(&g->rom, uprFind(&g->rom, C3(frlgMapLabelsPointerPrefix)) + 12));
	} else {
		uprEntryPut(&g->entry, "MapLabels", uprReadPointer(&g->rom, uprFind(&g->rom, C3(rseMapLabelsPointerPrefix)) + 12));
	}
	g->mapLoadingDone = false;
	_loadAbilityNames(g);
	_loadItemNames(g);
	struct UprItemList base;
	uprItemListFromTables(&base, UPR_Gen3Constants_allowedItems_items, UPR_Gen3Constants_allowedItems_tms,
	                      UPR_Gen3Constants_allowedItems_items_LEN);
	uprItemListCopy(&g->allowedItems, &base);
	uprItemListFree(&base);
	if (g->entry.romType == UPR_ROMTYPE_FRLG) {
		uprItemListFromTables(&base, UPR_Gen3Constants_nonBadItemsFRLG_items, UPR_Gen3Constants_nonBadItemsFRLG_tms,
		                      UPR_Gen3Constants_nonBadItemsFRLG_items_LEN);
	} else {
		uprItemListFromTables(&base, UPR_Gen3Constants_nonBadItemsRSE_items, UPR_Gen3Constants_nonBadItemsRSE_tms,
		                      UPR_Gen3Constants_nonBadItemsRSE_items_LEN);
	}
	uprItemListCopy(&g->nonBadItems, &base);
	uprItemListFree(&base);
	// FileFunctions.getCRC32(rom): loadedRom only reads the ROM since originalCRC32 was taken (checked: none of the
	// loaders above write to it), so it is the same value; a second 16 MB pass costs seconds on a 3DS.
	g->actualCRC32 = g->originalCRC32;
	return true;
}

void uprGen3Free(struct UprGen3* g) {
	(void) g; // freed with the process for now; full cleanup lands with the 3DS integration (stage f)
}
