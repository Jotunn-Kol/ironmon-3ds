/* ironmon-3ds: randomizer port: Gen3RomHandler save phase (savingRom: Pokemon names + stats + Deoxys + evolutions,
 * moves).
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds.
 * This program is free software: you can redistribute it and/or modify it under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. This program is distributed WITHOUT ANY WARRANTY; see <https://www.gnu.org/licenses/>.
 */
#include "upr-alloc.h" // first: tracked allocations (see upr-alloc.h)
#include "upr-gen3.h"
#include "upr-constants.h"

#include <math.h>
#include <string.h>

#define C3(name) UPR_Gen3Constants_##name

// Gen3Constants.typeToByte
uint8_t uprGen3TypeToByte(int32_t type) {
	if (type < 0) {
		return 0x09;
	}
	for (int b = 0; b < UPR_Gen3Constants_typeTable_LEN; ++b) {
		if (UPR_Gen3Constants_typeTable[b] == type) {
			return (uint8_t) b;
		}
	}
	return 0;
}

// ExpCurve.toByte
static uint8_t _expToByte(int32_t curve) {
	switch (curve) {
	case UPR_EXP_CURVE_SLOW: return 5;
	case UPR_EXP_CURVE_MEDIUM_SLOW: return 3;
	case UPR_EXP_CURVE_MEDIUM_FAST: return 0;
	case UPR_EXP_CURVE_FAST: return 4;
	case UPR_EXP_CURVE_ERRATIC: return 1;
	case UPR_EXP_CURVE_FLUCTUATING: return 2;
	}
	return 0;
}

static void _saveBasicPokeStats(struct UprGen3* g, const struct UprPokemon* p, int32_t offset) {
	uint8_t* r = g->rom.data;
	r[offset + C3(bsHPOffset)] = (uint8_t) p->hp;
	r[offset + C3(bsAttackOffset)] = (uint8_t) p->attack;
	r[offset + C3(bsDefenseOffset)] = (uint8_t) p->defense;
	r[offset + C3(bsSpeedOffset)] = (uint8_t) p->speed;
	r[offset + C3(bsSpAtkOffset)] = (uint8_t) p->spatk;
	r[offset + C3(bsSpDefOffset)] = (uint8_t) p->spdef;
	r[offset + C3(bsPrimaryTypeOffset)] = uprGen3TypeToByte(p->primaryType);
	if (p->secondaryType < 0) {
		r[offset + C3(bsSecondaryTypeOffset)] = r[offset + C3(bsPrimaryTypeOffset)];
	} else {
		r[offset + C3(bsSecondaryTypeOffset)] = uprGen3TypeToByte(p->secondaryType);
	}
	r[offset + C3(bsCatchRateOffset)] = (uint8_t) p->catchRate;
	r[offset + C3(bsGrowthCurveOffset)] = _expToByte(p->growthCurve);
	r[offset + C3(bsAbility1Offset)] = (uint8_t) p->ability1;
	r[offset + C3(bsAbility2Offset)] = (uint8_t) (p->ability2 == 0 ? p->ability1 : p->ability2);
	if (p->guaranteedHeldItem > 0) {
		uprWriteWord(&g->rom, offset + C3(bsCommonHeldItemOffset), p->guaranteedHeldItem);
		uprWriteWord(&g->rom, offset + C3(bsRareHeldItemOffset), p->guaranteedHeldItem);
	} else {
		uprWriteWord(&g->rom, offset + C3(bsCommonHeldItemOffset), p->commonHeldItem);
		uprWriteWord(&g->rom, offset + C3(bsRareHeldItemOffset), p->rareHeldItem);
	}
	r[offset + C3(bsGenderRatioOffset)] = (uint8_t) p->genderRatio;
}

static void _writeEvolutions(struct UprGen3* g) {
	int32_t baseOffset = uprEntryValue(&g->entry, "PokemonEvolutions");
	for (int32_t i = 1; i <= g->numRealPokemon; ++i) {
		struct UprPokemon* pk = g->pokemonList.v[i];
		int32_t evoOffset = baseOffset + g->pokedexToInternal[pk->number] * 0x28;
		int evosWritten = 0;
		for (size_t k = 0; k < pk->evolutionsFrom.n; ++k) {
			struct UprEvolution* evo = pk->evolutionsFrom.v[k];
			uprWriteWord(&g->rom, evoOffset, UPR_EVOLUTION_TYPE_TO_GEN3[evo->type]);
			uprWriteWord(&g->rom, evoOffset + 2, evo->extraInfo);
			uprWriteWord(&g->rom, evoOffset + 4, g->pokedexToInternal[evo->to->number]);
			uprWriteWord(&g->rom, evoOffset + 6, 0);
			evoOffset += 8;
			if (++evosWritten == 5) {
				break;
			}
		}
		while (evosWritten < 5) {
			uprWriteWord(&g->rom, evoOffset, 0);
			uprWriteWord(&g->rom, evoOffset + 2, 0);
			uprWriteWord(&g->rom, evoOffset + 4, 0);
			uprWriteWord(&g->rom, evoOffset + 6, 0);
			evoOffset += 8;
			++evosWritten;
		}
	}
}

static void _savePokemonStats(struct UprGen3* g) {
	int32_t offs = uprEntryValue(&g->entry, "PokemonNames");
	int32_t nameLen = uprEntryValue(&g->entry, "PokemonNameLength");
	int32_t offs2 = uprEntryValue(&g->entry, "PokemonStats");
	int32_t n = uprEntryValue(&g->entry, "PokemonCount");
	for (int32_t i = 1; i <= n; ++i) {
		struct UprPokemon* pk = g->pokesInternal[i];
		uprWriteFixedLengthString(&g->text, &g->rom, pk->name, offs + i * nameLen, nameLen);
		_saveBasicPokeStats(g, pk, offs2 + i * C3(baseStatsEntrySize));
	}
	if (g->entry.romType == UPR_ROMTYPE_FRLG || g->entry.romType == UPR_ROMTYPE_EM) {
		const char* prefix = NULL;
		for (size_t i = 0; i < g->entry.strings.n; ++i) {
			if (!strcmp(g->entry.strings.e[i].key, "DeoxysStatPrefix")) prefix = g->entry.strings.e[i].string;
		}
		int32_t offset = prefix ? uprFind(&g->rom, prefix) : -1;
		if (offset > 0) {
			offset += (int32_t) strlen(prefix) / 2;
			struct UprPokemon* d = g->pokes[UPR_Species_deoxys];
			uprWriteWord(&g->rom, offset, d->hp);
			uprWriteWord(&g->rom, offset + 2, d->attack);
			uprWriteWord(&g->rom, offset + 4, d->defense);
			uprWriteWord(&g->rom, offset + 6, d->speed);
			uprWriteWord(&g->rom, offset + 8, d->spatk);
			uprWriteWord(&g->rom, offset + 10, d->spdef);
		}
	}
	_writeEvolutions(g);
}

static void _saveMoves(struct UprGen3* g) {
	int32_t moveCount = uprEntryValue(&g->entry, "MoveCount");
	int32_t offs = uprEntryValue(&g->entry, "MoveData");
	uint8_t* r = g->rom.data;
	for (int32_t i = 1; i <= moveCount; ++i) {
		struct UprMove* m = g->moves[i];
		r[offs + i * 0xC] = (uint8_t) m->effectIndex;
		r[offs + i * 0xC + 1] = (uint8_t) m->power;
		r[offs + i * 0xC + 2] = uprGen3TypeToByte(m->type);
		int32_t hitratio = (int32_t) floor(m->hitratio + 0.5); // Math.round
		if (hitratio < 0) hitratio = 0;
		if (hitratio > 100) hitratio = 100;
		r[offs + i * 0xC + 3] = (uint8_t) hitratio;
		r[offs + i * 0xC + 4] = (uint8_t) m->pp;
	}
}

void uprGen3SavingRom(struct UprGen3* g) {
	_savePokemonStats(g);
	_saveMoves(g);
}

// randomizeIntroPokemon, Emerald branch (the caller draws the Pokemon: AbstractRomHandler.randomPokemon()).
void uprGen3SetIntroPokemonEm(struct UprGen3* g, const struct UprPokemon* p) {
	int32_t introPokemon = g->pokedexToInternal[p->number];
	uprWriteWord(&g->rom, uprEntryValue(&g->entry, "IntroSpriteOffset"), introPokemon);
	uprWriteWord(&g->rom, uprEntryValue(&g->entry, "IntroCryOffset"), introPokemon);
}
