/* ironmon-3ds: randomizer port: Gen3RomHandler (load phase so far).
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds.
 * This program is free software: you can redistribute it and/or modify it under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. This program is distributed WITHOUT ANY WARRANTY; see <https://www.gnu.org/licenses/>.
 */
#ifndef IRONMON_UPR_GEN3_H
#define IRONMON_UPR_GEN3_H

#include "upr-gen3-base.h"
#include "upr-model.h"

struct UprGen3 {
	struct UprRom rom;
	struct UprRomEntryList roms; // all of gen3_offsets.ini
	struct UprRomEntry entry;     // the matching entry, cloned (romEntry)
	struct UprText text;
	bool isRomHack;
	char** pokeNames; // [1..PokemonCount]
	int32_t* internalToPokedex;
	int32_t* pokedexToInternal;
	int32_t pokedexCount;
	struct UprPokemon** pokes;         // [0..pokedexCount], by National Dex number
	struct UprPokemon** pokesInternal; // [0..PokemonCount], by internal index
	int32_t numInternalPokes;
	struct UprPtrList pokemonList; // List<Pokemon>, element 0 is NULL
	int32_t numRealPokemon;
	struct UprMove** moves; // [0..MoveCount]
	int32_t moveCount;
	int32_t perfectAccuracy;
	char** abilityNames; // [0..highestAbilityIndex]
	char** itemNames;    // [0..ItemCount]
	int32_t itemNameCount;
	struct UprItemList allowedItems, nonBadItems;
	int64_t actualCRC32;
	// preprocessMaps (lazy, like the Java's mapLoadingDone)
	bool mapLoadingDone;
	struct UprIntList itemOffs;
	char*** mapNames; // [bank][map]
	int32_t mapBankCount;
	int32_t pickupItemsTableOffset;
	int64_t originalCRC32; // FileFunctions.getCRC32(originalRom): after detectRom, before loadedRom
	void (*log)(const char*);
	// Data files (IPS patches etc.) by relative name, e.g. "patches/instant_text/em_instant_text.ips". NULL = none.
	const uint8_t* (*loadData)(const char* name, size_t* size);
};

// getMovesLearnt / getEggMoves / getTMHMCompatibility results, indexed by National Dex number (TreeMap order).
struct UprMoveLearntList {
	bool present;
	struct UprMoveLearnt* v;
	size_t n, cap;
};
struct UprMovesets {
	struct UprMoveLearntList* list; // [0..count)
	int32_t count;
};
struct UprIntListMap {
	struct UprIntList* list;
	bool* present;
	int32_t count;
};
struct UprCompat {
	bool** flags; // flags[number] = bool[width] or NULL
	int32_t count, width;
};

bool uprApplyPatch(struct UprGen3*, const char* patchName); // FileFunctions.applyPatch(rom, name): "<name>.ips"
void uprGen3TrainerClassNames(struct UprGen3*, char*** out, int32_t* count);
void uprGen3TrainerNames(struct UprGen3*, char*** out, int32_t* count);
void uprGen3GetTrainers(struct UprGen3*, struct UprPtrList* out);         // of struct UprTrainer*
void uprGen3GetEncounters(struct UprGen3*, bool useTimeOfDay, struct UprPtrList* out); // of struct UprEncounterSet*
void uprGen3GetStaticPokemon(struct UprGen3*, struct UprPtrList* out);    // of struct UprStaticEncounter*
void uprGen3GetStarters(struct UprGen3*, struct UprPokemon* out[3]);
void uprGen3GetStarterHeldItems(struct UprGen3*, struct UprIntList* out);
void uprGen3GetMovesLearnt(struct UprGen3*, struct UprMovesets* out);
void uprGen3GetEggMoves(struct UprGen3*, struct UprIntListMap* out);
void uprGen3GetTMMoves(struct UprGen3*, struct UprIntList* out);
void uprGen3GetTMHMCompatibility(struct UprGen3*, struct UprCompat* out);
bool uprGen3HasMoveTutors(const struct UprGen3*);
void uprGen3GetMoveTutorMoves(struct UprGen3*, struct UprIntList* out);
void uprGen3GetIngameTrades(struct UprGen3*, struct UprPtrList* out);     // of struct UprIngameTrade*
void uprGen3GetRegularFieldItems(struct UprGen3*, struct UprIntList* out);
void uprGen3GetCurrentFieldTMs(struct UprGen3*, struct UprIntList* out);
void uprGen3GetPickupItems(struct UprGen3*, struct UprPtrList* out);      // of struct UprPickupItem*

// ---- setters that rewrite text (upr-gen3-set.c)
bool uprGen3SetTMMoves(struct UprGen3*, const int32_t* moveIndexes); // false: "Couldn't insert ..." early return
void uprGen3SetTMHMCompatibility(struct UprGen3*, const struct UprCompat*);
void uprCompatFree(struct UprCompat*);
// Gen3RomHandler.setTrainers; false = "ROM is full" (RandomizerIOException)
bool uprGen3SetTrainers(struct UprGen3*, const struct UprPtrList* trainers, bool doubleBattleMode);
void uprGen3FreeTrainers(struct UprPtrList*);
bool uprGen3SetStaticPokemon(struct UprGen3*, const struct UprPtrList* statics); // attempts obedience patches itself
void uprGen3FreeStatics(struct UprPtrList*);
void uprGen3SetEncounters(struct UprGen3*, const struct UprPtrList* sets); // obedience patches: caller
void uprGen3FreeEncounters(struct UprPtrList*);
void uprGen3SetIngameTrades(struct UprGen3*, const struct UprPtrList* trades);
void uprGen3FreeIngameTrades(struct UprPtrList*);
void uprGen3SetRegularFieldItems(struct UprGen3*, const struct UprIntList* items);
void uprGen3SetFieldTMs(struct UprGen3*, const struct UprIntList* tms);
// RomFunctions.getMovesAtLevel(pkmn, movesets, level, emptyValue)
void uprGetMovesAtLevel(const struct UprMovesets*, int32_t pkmn, int32_t level, int32_t emptyValue, int32_t out[4]);

// ---- save phase (upr-gen3-save.c)
uint8_t uprGen3TypeToByte(int32_t type);
void uprGen3SavingRom(struct UprGen3*); // savePokemonStats + saveMoves
void uprGen3SetIntroPokemonEm(struct UprGen3*, const struct UprPokemon*);

// preprocessMaps(): item ball / hidden item offsets, map names, TM/tutor text offsets. Runs once.
void uprGen3PreprocessMaps(struct UprGen3*);

// detectRom + loadRom (loadedRom). data is used in place (not copied). iniText / tblText: gen3_offsets.ini and the
// table file it names (gba_english.tbl for Emerald). False if the ROM is not a supported Gen 3 game.
bool uprGen3Load(struct UprGen3*, uint8_t* data, size_t size, const char* iniText, const char* tblText,
                 void (*log)(const char*));
void uprGen3Free(struct UprGen3*);

#endif
