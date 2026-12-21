/* ironmon-3ds: randomizer port: randomization steps. See upr-steps.c.
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds. GPL-3.0-or-later.
 */
#ifndef IRONMON_UPR_STEPS_H
#define IRONMON_UPR_STEPS_H

#include "upr-randomizer.h"

void _unportedStep(struct UprRandomizer*, const char* step); // reported by the runner; run not comparable
int32_t uprRandomNonTM(struct UprRandomizer*, const struct UprItemList*);
int32_t uprRandomItem(struct UprRandomizer*, const struct UprItemList*);

void uprApplyMiscTweaks(struct UprRandomizer*);        // step 1
void uprStandardizeEXPCurves(struct UprRandomizer*);   // step 2
void uprRandomizeWildHeldItems(struct UprRandomizer*); // step 3
bool uprRandomizeEvolutions(struct UprRandomizer*);    // step 4 (false = RandomizationException)
int32_t uprShuffleNextInt(void* r, int32_t bound);     // Collections.shuffle(list, this.random) adapter
int32_t uprBstForPowerLevels(const struct UprPokemon*);
int64_t uprJavaRound(double);                          // Math.round(double)
void uprRandomizePokemonStats(struct UprRandomizer*);  // step 5
void uprRandomizeAbilities(struct UprRandomizer*);     // step 6
void uprRemoveImpossibleEvolutions(struct UprRandomizer*); // step 7
void uprRemoveTimeBasedEvolutions(struct UprRandomizer*);  // step 8
struct UprPokemon* uprRandom2EvosPokemon(struct UprRandomizer*);
void uprRandomizeStarters(struct UprRandomizer*, bool twoEvos); // step 9
void uprRandomizeStarterHeldItems(struct UprRandomizer*);      // step 10
void uprRandomizeMovesLearnt(struct UprRandomizer*);           // step 11 (with randomizeEggMoves)
void uprRandomizeEggMoves(struct UprRandomizer*);
void uprRandomizeTMMoves(struct UprRandomizer*);          // step 12
void uprRandomizeTMHMCompatibility(struct UprRandomizer*); // step 13
void uprFullHMCompatibility(struct UprRandomizer*);        // step 14
void uprCopyTMCompatibilityToCosmeticFormes(struct UprRandomizer*);
bool uprTrainerIsBoss(const struct UprTrainer*);
bool uprTrainerIsImportant(const struct UprTrainer*);
bool uprTrainerSkipImportant(const struct UprTrainer*);
struct UprTrainerPokemon* uprTrainerPokemonCopy(const struct UprTrainerPokemon*);
void uprAddTrainerPokemon(struct UprRandomizer*); // step 15
void uprRandomizeTrainerPokes(struct UprRandomizer*); // step 16
bool uprRivalCarriesStarter(struct UprRandomizer*);   // step 17 (false = RandomizationException)
void uprForceFullyEvolvedTrainerPokes(struct UprRandomizer*); // step 18
bool uprRandomizeTrainerClassNames(struct UprRandomizer*); // step 19 (false: customnames.rncn missing/invalid)
bool uprRandomizeTrainerNames(struct UprRandomizer*);      // step 20
bool uprRandomizeStaticPokemon(struct UprRandomizer*);     // step 21
void uprChangeCatchRates(struct UprRandomizer*);           // step 22
bool uprArea1to1Encounters(struct UprRandomizer*);         // step 23
void uprRandomizeIngameTrades(struct UprRandomizer*);      // step 24
void uprRandomizeFieldItems(struct UprRandomizer*);        // step 25
void uprRandomizePickupItems(struct UprRandomizer*);       // step 26
void uprOnlyChangeTrainerLevels(struct UprRandomizer*);    // boost path
void uprOnlyChangeWildLevels(struct UprRandomizer*);       // boost path
int32_t uprMiscTweaksAvailable(struct UprGen3*);           // Gen3RomHandler.miscTweaksAvailable
int32_t uprGetRandomAbilitySlot(struct UprRandomizer*, const struct UprPokemon*);

void uprRandomizeIntroPokemonFRLG(struct UprRandomizer*);
void uprRandomizeIntroPokemonRS(struct UprRandomizer*);

#endif
