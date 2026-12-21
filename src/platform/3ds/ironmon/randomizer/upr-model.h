/* ironmon-3ds: randomizer port: data model (pokemon/Pokemon.java, Move.java, Evolution.java, ...).
 * Enum fields hold the Java ordinals from upr-constants.h; -1 = null.
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds.
 * This program is free software: you can redistribute it and/or modify it under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. This program is distributed WITHOUT ANY WARRANTY; see <https://www.gnu.org/licenses/>.
 */
#ifndef IRONMON_UPR_MODEL_H
#define IRONMON_UPR_MODEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Java List<T> of object references.
struct UprPtrList {
	void** v;
	size_t n, cap;
};
void uprPtrListAdd(struct UprPtrList*, void*);
void uprPtrListFree(struct UprPtrList*);
bool uprPtrListContains(const struct UprPtrList*, const void*);

struct UprPokemon;

struct UprEvolution {
	struct UprPokemon* from;
	struct UprPokemon* to;
	bool carryStats;
	int32_t type; // UprEvolutionType
	int32_t extraInfo;
	int32_t forme;
	char* formeSuffix;
	int32_t level;
};

struct UprPokemon {
	char* name;
	int32_t number;
	char* formeSuffix;
	struct UprPokemon* baseForme;
	int32_t formeNumber, cosmeticForms, formeSpriteIndex;
	bool actuallyCosmetic;
	int32_t primaryType, secondaryType; // UprType, -1 = null
	int32_t hp, attack, defense, spatk, spdef, speed, special;
	int32_t ability1, ability2, ability3;
	int32_t catchRate, expYield;
	int32_t guaranteedHeldItem, commonHeldItem, rareHeldItem, darkGrassHeldItem;
	int32_t genderRatio;
	int32_t frontSpritePointer, picDimensions;
	int32_t callRate;
	int32_t growthCurve; // UprExpCurve, -1 = null
	struct UprPtrList evolutionsFrom, evolutionsTo; // of struct UprEvolution* (shared between both ends)
	bool temporaryFlag;
};

struct UprStatChange {
	int32_t type; // UprStatChangeType
	int32_t stages;
	double percentChance;
};

struct UprMove {
	char* name;
	int32_t number, internalId, power, pp;
	double hitratio;
	int32_t type;     // UprType
	int32_t category; // UprMoveCategory
	int32_t statChangeMoveType;
	struct UprStatChange statChanges[3];
	int32_t statusMoveType, statusType, criticalChance;
	double statusPercentChance, flinchPercentChance;
	int32_t recoilPercent, absorbPercent, priority;
	bool makesContact, isChargeMove, isRechargeMove, isPunchMove, isSoundMove, isTrapMove;
	int32_t effectIndex, target;
	double hitCount;
};

// pokemon/ItemList.java: allowed items + which are TMs, indexed by item id.
struct UprItemList {
	bool* items;
	bool* tms;
	int32_t length; // items.length (highestIndex + 1)
};
void uprItemListInit(struct UprItemList*, int32_t highestIndex);
void uprItemListFromTables(struct UprItemList*, const int32_t* items, const int32_t* tms, int32_t length);
void uprItemListCopy(struct UprItemList* dst, const struct UprItemList* src);
void uprItemListFree(struct UprItemList*);
bool uprItemListIsTM(const struct UprItemList*, int32_t index);
bool uprItemListIsAllowed(const struct UprItemList*, int32_t index);
void uprItemListBanSingle(struct UprItemList*, int32_t index);

struct UprTrainerPokemon {
	struct UprPokemon* pokemon;
	int32_t level;
	int32_t moves[4];
	int32_t heldItem;
	bool hasMegaStone, hasZCrystal;
	int32_t abilitySlot, forme;
	char* formeSuffix;
	int32_t forcedGenderFlag;
	int8_t nature, hpEVs, atkEVs, defEVs, spatkEVs, spdefEVs, speedEVs;
	int32_t IVs, strength;
	bool resetMoves;
};

enum { UPR_MULTI_NEVER = 0, UPR_MULTI_POTENTIAL = 1, UPR_MULTI_ALWAYS = 2 }; // Trainer.MultiBattleStatus

struct UprTrainer {
	int32_t offset, index;
	struct UprPtrList pokemon; // of struct UprTrainerPokemon*
	const char* tag;           // NULL = none (points at a constant)
	bool importantTrainer;
	int32_t poketype;
	char* name;
	int32_t trainerclass;
	char* fullDisplayName;
	int32_t multiBattleStatus;
	int32_t forceStarterPosition;
	bool requiresUniqueHeldItems;
};

struct UprEncounter {
	int32_t level, maxLevel;
	struct UprPokemon* pokemon;
	int32_t formeNumber;
	bool isSOS;
};

struct UprEncounterSet {
	int32_t rate;
	struct UprPtrList encounters;    // of struct UprEncounter*
	struct UprPtrList bannedPokemon; // Set<Pokemon>: no duplicates, used for lookups only
	char* displayName;
	int32_t offset;
};

struct UprStaticEncounter {
	struct UprPokemon* pkmn;
	int32_t forme, level, maxLevel, heldItem;
	bool isEgg, resetMoves, restrictedPool;
	struct UprPtrList restrictedList;   // of struct UprPokemon*
	struct UprPtrList linkedEncounters; // of struct UprStaticEncounter*
};

struct UprMoveLearnt {
	int32_t move, level;
};

struct UprIngameTrade {
	int32_t id;
	struct UprPokemon* requestedPokemon;
	struct UprPokemon* givenPokemon;
	char* nickname;
	char* otName;
	int32_t otId;
	int32_t ivs[6];
	int32_t item;
};

struct UprPickupItem {
	int32_t item;
	int32_t probabilities[10];
};

struct UprTrainerPokemon* uprTrainerPokemonNew(void);
struct UprPokemon* uprPokemonNew(void);
struct UprMove* uprMoveNew(void);

#endif
