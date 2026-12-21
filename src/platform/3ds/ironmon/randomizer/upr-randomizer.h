/* ironmon-3ds: randomizer port: Randomizer.randomize() (orchestration, log, check value) and the shared
 * AbstractRomHandler state (Pokemon pools, random source).
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds.
 * This program is free software: you can redistribute it and/or modify it under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. This program is distributed WITHOUT ANY WARRANTY; see <https://www.gnu.org/licenses/>.
 */
#ifndef IRONMON_UPR_RANDOMIZER_H
#define IRONMON_UPR_RANDOMIZER_H

#include "jrandom.h"
#include "upr-gen3.h"
#include "upr-settings.h"

struct UprLog {
	char* s;
	size_t n, cap;
};

// pokemon/EvolutionUpdate.java; sets of these are TreeSets ordered by (from.number, to.number), first one kept.
struct UprEvolutionUpdate {
	struct UprPokemon *from, *to;
	int32_t type; // UprEvolutionType
	char extraInfo[48];
	bool condensed, additional;
};
struct UprEvoUpdateSet {
	struct UprEvolutionUpdate* v;
	size_t n, cap;
};

struct UprRandomizer {
	struct UprSettings* settings;
	struct UprGen3* rh;
	struct UprLog log;
	const char* romFileName; // file name printed in the ROM diagnostics (Paths.get(loadedFN).getFileName())
	// RandomSource
	struct JRandom source, cosmetic;
	int64_t calls, cosmeticCalls;
	// AbstractRomHandler pools (setPokemonPool)
	bool restrictionsSet;
	struct UprPtrList mainPokemonList, mainPokemonListInclFormes, altFormesList, megaEvolutionsList;
	struct UprPtrList noLegendaryList, noLegendaryListInclFormes, onlyLegendaryList, onlyLegendaryListInclFormes;
	struct UprPtrList noLegendaryAltsList, onlyLegendaryAltsList, ultraBeastList;
	// steps the port does not have yet but the settings ask for (the run is then not comparable)
	const char* unported[32];
	int nUnported;
	struct UprPtrList alreadyPicked; // AbstractRomHandler.alreadyPicked (List<Pokemon>, lives for the whole run)
	struct UprEvoUpdateSet impossibleEvolutionUpdates, timeBasedEvolutionUpdates, easierEvolutionUpdates;
	bool havePatchedObedience;
	struct UprPtrList pickedStarters; // AbstractRomHandler.pickedStarters
	struct UprPtrList twoEvoPokes;    // AbstractRomHandler.twoEvoPokes (built on first use)
	bool twoEvoPokesBuilt;
	struct UprPtrList cachedAllList;    // AbstractRomHandler.cachedAllList (set by randomizeTrainerPokes)
	struct UprPtrList bannedList;       // AbstractRomHandler.bannedList
	struct UprPtrList usedAsUniqueList; // AbstractRomHandler.usedAsUniqueList
	int32_t fullyEvolvedRandomSeed;     // -1 until first fullyEvolve()
	bool fullyEvolvedSeedSet;
	bool failed;                     // a step threw RandomizationException in the Java
	const char* failure;
};

// Applies the same cut as tools/oracle/SeededCut.java: every Kaizo step after k is switched off. k >= 26: none.
void uprSettingsCut(struct UprSettings*, int k);

// Randomizer.randomize(filename, log, seed). The ROM in r->rh is modified in place (saveRomFile = savingRom; the
// caller writes the bytes). Returns the check value.
int32_t uprRandomize(struct UprRandomizer* r, int64_t seed);

bool uprIsLegendary(const struct UprPokemon*);
bool uprIsUltraBeast(const struct UprPokemon*);
struct UprPokemon* uprRandomPokemon(struct UprRandomizer*);

// RandomSource (counts calls like the Java)
int32_t uprNextInt(struct UprRandomizer*, int32_t bound);
int32_t uprCosmeticNextInt(struct UprRandomizer*, int32_t bound); // this.cosmeticRandom
double uprNextDouble(struct UprRandomizer*);

#endif
