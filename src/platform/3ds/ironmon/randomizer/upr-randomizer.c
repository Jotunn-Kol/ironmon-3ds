/* ironmon-3ds: randomizer port: Randomizer.randomize() and shared AbstractRomHandler state. See upr-randomizer.h.
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds.
 * This program is free software: you can redistribute it and/or modify it under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. This program is distributed WITHOUT ANY WARRANTY; see <https://www.gnu.org/licenses/>.
 */
#include "upr-alloc.h" // first: tracked allocations (see upr-alloc.h)
#include "upr-randomizer.h"
#include "upr-steps.h"
#include "upr-constants.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NEWLINE "\n" // System.lineSeparator() on the oracle (Linux) and on the 3DS
#define SET(e, v) UPR_SET_##e##_##v

// ---------------------------------------------------------------- log (PrintStream)

static void _logRaw(struct UprLog* l, const char* s, size_t n) {
	if (l->n + n + 1 > l->cap) {
		size_t c = l->cap ? l->cap * 2 : 65536;
		while (c < l->n + n + 1) c *= 2;
		l->s = realloc(l->s, c);
		l->cap = c;
	}
	memcpy(l->s + l->n, s, n);
	l->n += n;
	l->s[l->n] = '\0';
}

static void _printf(struct UprLog* l, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
static void _printf(struct UprLog* l, const char* fmt, ...) {
	char buf[4096];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n > 0) _logRaw(l, buf, (size_t) n < sizeof(buf) ? (size_t) n : sizeof(buf) - 1);
}

static void _print(struct UprLog* l, const char* s) {
	_logRaw(l, s, strlen(s));
}

// UTF-16 length of a UTF-8 string (Java String.length(), for %-Ns padding)
static int _jlen(const char* s) {
	int n = 0;
	for (const unsigned char* p = (const unsigned char*) s; *p; ++p) {
		if ((*p & 0xC0) != 0x80) n += (*p >= 0xF0) ? 2 : 1;
	}
	return n;
}

// String.format("%-Ns", s) / ("%Ns", s): pad with spaces to N Java characters
static void _padRight(struct UprLog* l, const char* s, int width) {
	_print(l, s);
	for (int n = _jlen(s); n < width; ++n) _logRaw(l, " ", 1);
}

static void _println(struct UprLog* l, const char* s) {
	_logRaw(l, s, strlen(s));
	_logRaw(l, NEWLINE, strlen(NEWLINE));
}

// ---------------------------------------------------------------- RandomSource

int32_t uprNextInt(struct UprRandomizer* r, int32_t bound) {
	++r->calls;
	return jrandomNextIntBound(&r->source, bound);
}

int32_t uprCosmeticNextInt(struct UprRandomizer* r, int32_t bound) {
	++r->cosmeticCalls;
	return jrandomNextIntBound(&r->cosmetic, bound);
}

double uprNextDouble(struct UprRandomizer* r) {
	++r->calls;
	return jrandomNextDouble(&r->source);
}

static void _seed(struct UprRandomizer* r, int64_t seed) {
	jrandomSetSeed(&r->source, seed);
	jrandomSetSeed(&r->cosmetic, seed);
	r->calls = r->cosmeticCalls = 0;
}

// Randomizer.addToCV: rotate left 3, xor
static int32_t _cv(int32_t cv, int32_t value) {
	uint32_t u = (uint32_t) cv;
	u = (u << 3) | (u >> 29);
	return (int32_t) (u ^ (uint32_t) value);
}

static void _unported(struct UprRandomizer* r, const char* step) {
	if (r->nUnported < 32) r->unported[r->nUnported++] = step;
}

void _unportedStep(struct UprRandomizer* r, const char* step) {
	_unported(r, step);
}

// ---------------------------------------------------------------- AbstractRomHandler: pools

static bool _in(const int32_t* list, int n, int32_t v) {
	for (int i = 0; i < n; ++i) if (list[i] == v) return true;
	return false;
}

bool uprIsLegendary(const struct UprPokemon* p) { // Gen 3: no formes
	return _in(UPR_Pokemon_legendaries, UPR_Pokemon_legendaries_LEN, p->number);
}

bool uprIsUltraBeast(const struct UprPokemon* p) {
	return _in(UPR_Pokemon_ultraBeasts, UPR_Pokemon_ultraBeasts_LEN, p->number);
}

static void _setPokemonPool(struct UprRandomizer* r) {
	struct UprGen3* g = r->rh;
	if (r->settings->limitPokemon && r->settings->currentRestrictions > 0) {
		_unported(r, "setPokemonPool with generation restrictions");
	}
	r->restrictionsSet = true;
	memset(&r->mainPokemonList, 0, sizeof(r->mainPokemonList));
	for (size_t i = 0; i < g->pokemonList.n; ++i) { // allPokemonWithoutNull
		if (g->pokemonList.v[i]) uprPtrListAdd(&r->mainPokemonList, g->pokemonList.v[i]);
	}
	memset(&r->mainPokemonListInclFormes, 0, sizeof(r->mainPokemonListInclFormes)); // Gen 3: same Pokemon, no formes
	for (size_t i = 0; i < r->mainPokemonList.n; ++i) uprPtrListAdd(&r->mainPokemonListInclFormes, r->mainPokemonList.v[i]);
	memset(&r->altFormesList, 0, sizeof(r->altFormesList));
	memset(&r->megaEvolutionsList, 0, sizeof(r->megaEvolutionsList));
	struct UprPtrList* lists[] = { &r->noLegendaryList, &r->noLegendaryListInclFormes, &r->onlyLegendaryList,
		                           &r->onlyLegendaryListInclFormes, &r->noLegendaryAltsList, &r->onlyLegendaryAltsList,
		                           &r->ultraBeastList };
	for (size_t i = 0; i < sizeof(lists) / sizeof(*lists); ++i) memset(lists[i], 0, sizeof(*lists[i]));
	for (size_t i = 0; i < r->mainPokemonList.n; ++i) {
		struct UprPokemon* p = r->mainPokemonList.v[i];
		if (uprIsLegendary(p)) uprPtrListAdd(&r->onlyLegendaryList, p);
		else if (uprIsUltraBeast(p)) uprPtrListAdd(&r->ultraBeastList, p);
		else uprPtrListAdd(&r->noLegendaryList, p);
	}
	for (size_t i = 0; i < r->mainPokemonListInclFormes.n; ++i) {
		struct UprPokemon* p = r->mainPokemonListInclFormes.v[i];
		if (uprIsLegendary(p)) uprPtrListAdd(&r->onlyLegendaryListInclFormes, p);
		else if (!uprPtrListContains(&r->ultraBeastList, p)) uprPtrListAdd(&r->noLegendaryListInclFormes, p);
	}
}

struct UprPokemon* uprRandomPokemon(struct UprRandomizer* r) {
	return r->mainPokemonList.v[uprNextInt(r, (int32_t) r->mainPokemonList.n)];
}

// ---------------------------------------------------------------- step cut (SeededCut.java)

void uprSettingsCut(struct UprSettings* s, int k) {
	if (k < 1) s->currentMiscTweaks = 0;
	if (k < 2) s->standardizeEXPCurves = false;
	if (k < 3) s->randomizeWildPokemonHeldItems = false;
	if (k < 4) s->evolutionsMod = SET(EvolutionsMod, UNCHANGED);
	if (k < 5) s->baseStatisticsMod = SET(BaseStatisticsMod, UNCHANGED);
	if (k < 6) s->abilitiesMod = SET(AbilitiesMod, UNCHANGED);
	if (k < 7) s->changeImpossibleEvolutions = false;
	if (k < 8) s->removeTimeBasedEvolutions = false;
	if (k < 9) s->startersMod = SET(StartersMod, UNCHANGED);
	if (k < 10) s->randomizeStartersHeldItems = false;
	if (k < 11) s->movesetsMod = SET(MovesetsMod, UNCHANGED);
	if (k < 12) s->tmsMod = SET(TMsMod, UNCHANGED);
	if (k < 13) s->tmsHmsCompatibilityMod = SET(TMsHMsCompatibilityMod, UNCHANGED);
	if (k < 14) s->fullHMCompat = false;
	if (k < 15) s->additionalBossTrainerPokemon = 0;
	if (k < 16) {
		s->trainersMod = SET(TrainersMod, UNCHANGED);
		s->trainersLevelModified = false;
	}
	if (k < 17) s->rivalCarriesStarterThroughout = false;
	if (k < 18) s->trainersForceFullyEvolved = false;
	if (k < 19) s->randomizeTrainerClassNames = false;
	if (k < 20) s->randomizeTrainerNames = false;
	if (k < 21) s->staticPokemonMod = SET(StaticPokemonMod, UNCHANGED);
	if (k < 22) s->useMinimumCatchRate = false;
	if (k < 23) {
		s->wildPokemonMod = SET(WildPokemonMod, UNCHANGED);
		s->wildLevelsModified = false;
	}
	if (k < 24) s->inGameTradesMod = SET(InGameTradesMod, UNCHANGED);
	if (k < 25) s->fieldItemsMod = SET(FieldItemsMod, UNCHANGED);
	if (k < 26) s->pickupItemsMod = SET(PickupItemsMod, UNCHANGED);
}

// ---------------------------------------------------------------- log sections

static const char* const TYPE_NAMES_LOG[] = { // Type.toString() = name()
#define X(n) #n,
	X(NORMAL) X(FIGHTING) X(FLYING) X(GRASS) X(WATER) X(FIRE) X(ROCK) X(GROUND) X(PSYCHIC) X(BUG) X(DRAGON) X(ELECTRIC)
	X(GHOST) X(POISON) X(ICE) X(STEEL) X(DARK) X(FAIRY) X(GAS) X(WOOD) X(ABNORMAL) X(WIND) X(SOUND) X(LIGHT) X(TRI)
#undef X
};

static const char* _typeName(int32_t t) {
	return t >= 0 && t < UPR_TYPE_COUNT ? UPR_TYPE_NAMES[t] : "???";
}

// Randomizer.logEvolutionChanges
static void _logEvolutionChanges(struct UprRandomizer* r) {
	struct UprLog* log = &r->log;
	struct UprGen3* g = r->rh;
	_println(log, "--Randomized Evolutions--");
	for (size_t k = 0; k < g->pokemonList.n; ++k) {
		struct UprPokemon* p = g->pokemonList.v[k];
		if (!p || p->actuallyCosmetic) continue;
		size_t numEvos = p->evolutionsFrom.n;
		if (numEvos == 0) continue;
		char evoStr[512];
		size_t n = 0;
		for (size_t i = 0; i < numEvos; ++i) {
			struct UprEvolution* e = p->evolutionsFrom.v[i];
			const char* sep = i == 0 ? "" : (i == numEvos - 1 ? " and " : ", ");
			n += (size_t) snprintf(evoStr + n, sizeof(evoStr) - n, "%s%s%s", sep, e->to->name, e->formeSuffix ? e->formeSuffix : "");
		}
		_padRight(log, p->name, 15);
		_print(log, " -> ");
		_padRight(log, evoStr, 15);
		_println(log, "");
	}
	_println(log, "");
}

// EvolutionUpdate.toString (LEVEL not condensed, STONE, HAPPINESS: the kinds Gen 3 steps create)
static void _logEvoUpdate(struct UprLog* log, const struct UprEvolutionUpdate* u) {
	if (u->type == UPR_EVOLUTION_TYPE_LEVEL && !u->condensed) {
		_padRight(log, u->from->name, 15);
		_print(log, " -> ");
		_padRight(log, u->to->name, 15);
		_printf(log, " at level %s", u->extraInfo);
	} else if (u->type == UPR_EVOLUTION_TYPE_STONE) {
		_padRight(log, u->from->name, 15);
		_print(log, " -> ");
		_padRight(log, u->to->name, 15);
		_printf(log, " using a %s", u->extraInfo);
	} else if (u->type == UPR_EVOLUTION_TYPE_HAPPINESS) {
		_padRight(log, u->from->name, 15);
		_print(log, " -> ");
		_padRight(log, u->to->name, 15);
		_print(log, " by reaching high happiness");
	}
}

// Randomizer.logUpdatedEvolutions
static void _logUpdatedEvolutions(struct UprRandomizer* r, const struct UprEvoUpdateSet* updated, const struct UprEvoUpdateSet* other) {
	struct UprLog* log = &r->log;
	for (size_t i = 0; i < updated->n; ++i) {
		const struct UprEvolutionUpdate* u = &updated->v[i];
		bool inOther = false;
		for (size_t k = 0; other && k < other->n; ++k) { // TreeSet.contains: by (from.number, to.number)
			if (other->v[k].from->number == u->from->number && other->v[k].to->number == u->to->number) inOther = true;
		}
		_logEvoUpdate(log, u);
		if (inOther) _print(log, " (Overwritten by \"Make Evolutions Easier\", see below)");
		_println(log, "");
	}
	_println(log, "");
}

// String.format("%Ns", s): pad on the left to N Java characters
static void _padLeft(struct UprLog* l, const char* s, int width) {
	for (int n = _jlen(s); n < width; ++n) _logRaw(l, " ", 1);
	_print(l, s);
}

// Randomizer.logTMHMCompatibility + logCompatibility(includeTMNumber = true)
static void _logTMHMCompatibility(struct UprRandomizer* r) {
	struct UprLog* log = &r->log;
	struct UprGen3* g = r->rh;
	_println(log, "--TM Compatibility--");
	struct UprCompat compat;
	uprGen3GetTMHMCompatibility(g, &compat);
	struct UprIntList list;
	uprGen3GetTMMoves(g, &list);
	for (int i = 0; i < UPR_Gen3Constants_hmMoves_LEN; ++i) uprIntListAdd(&list, UPR_Gen3Constants_hmMoves[i]);
	int tmCount = UPR_Gen3Constants_tmCount;
	for (int32_t num = 0; num < compat.count; ++num) {
		bool* flags = compat.flags[num];
		if (!flags) continue;
		struct UprPokemon* p = g->pokes[num];
		if (p->actuallyCosmetic) continue;
		char nm[128];
		snprintf(nm, sizeof(nm), "%s ", p->name);
		_printf(log, "%3d ", (int) p->number);
		_padRight(log, nm, 14);
		for (int32_t i = 1; i < compat.width; ++i) {
			const char* moveName = g->moves[list.v[i - 1]]->name;
			if (!moveName[0]) moveName = "(BLANK)";
			int len = _jlen(moveName);
			if (flags[i]) {
				if (i <= tmCount) _printf(log, "|TM%02d ", (int) i);
				else _printf(log, "|HM%02d ", (int) (i - tmCount));
				_padLeft(log, moveName, len);
				_print(log, " ");
			} else {
				_print(log, "| ");
				_padLeft(log, "-", len + 4);
				_print(log, " ");
			}
		}
		_println(log, "|");
	}
	_println(log, "");
	uprIntListFree(&list);
	uprCompatFree(&compat);
}

// Randomizer.maybeLogTrainerChanges (logTrainerMovesets false: betterTrainerMovesets is not ported)
static void _maybeLogTrainerChanges(struct UprRandomizer* r, char** originalNames, size_t nNames, bool namesChanged) {
	struct UprLog* log = &r->log;
	struct UprGen3* g = r->rh;
	_println(log, "--Trainers Pokemon--");
	struct UprPtrList trainers;
	uprGen3GetTrainers(g, &trainers);
	for (size_t i = 0; i < trainers.n; ++i) {
		struct UprTrainer* t = trainers.v[i];
		_printf(log, "#%d ", (int) t->index);
		const char* orig = (size_t) t->index < nNames ? originalNames[t->index] : "";
		const char* cur = t->fullDisplayName ? t->fullDisplayName : t->name ? t->name : "";
		if (cur[0]) {
			if (namesChanged) _printf(log, "(%s => %s)", orig, cur);
			else _printf(log, "(%s)", cur);
		}
		if (t->offset != 0) _printf(log, "@%X", (unsigned) t->offset);
		_print(log, " - ");
		for (size_t k = 0; k < t->pokemon.n; ++k) {
			struct UprTrainerPokemon* tp = t->pokemon.v[k];
			if (k) _print(log, ", ");
			_print(log, tp->pokemon->name);
			_print(log, tp->formeSuffix ? tp->formeSuffix : "");
			if (tp->heldItem != 0) _printf(log, "@%s", g->itemNames[tp->heldItem]);
			_printf(log, " Lv%d", (int) tp->level);
		}
		_println(log, "");
	}
	_println(log, "");
	uprGen3FreeTrainers(&trainers);
}

// StaticEncounter.toString(printLevel)
static void _staticToString(struct UprLog* sb, const struct UprStaticEncounter* se, bool printLevel) {
	if (se->isEgg) {
		_printf(sb, "%s (egg)", se->pkmn->name);
		return;
	}
	if (!printLevel) {
		_print(sb, se->pkmn->name);
		return;
	}
	_printf(sb, "%s, Lv%d", se->pkmn->name, (int) se->level);
	if (se->maxLevel > 0) _printf(sb, "-%d", (int) se->maxLevel);
	bool showLinked = false;
	for (size_t i = 0; i < se->linkedEncounters.n; ++i) {
		if (se->level != ((struct UprStaticEncounter*) se->linkedEncounters.v[i])->level) showLinked = true;
	}
	if (showLinked) {
		for (size_t i = 0; i < se->linkedEncounters.n; ++i) {
			_printf(sb, " / Lv%d", (int) ((struct UprStaticEncounter*) se->linkedEncounters.v[i])->level);
		}
	}
}

// Randomizer.logStaticPokemon
static int32_t _logStaticPokemon(struct UprRandomizer* r, int32_t checkValue, const struct UprPtrList* oldStatics) {
	struct UprLog* log = &r->log;
	struct UprGen3* g = r->rh;
	bool printLevel = r->settings->staticLevelModified;
	struct UprPtrList newStatics;
	uprGen3GetStaticPokemon(g, &newStatics);
	_println(log, "--Static Pokemon--");
	char** seenKeys = calloc(oldStatics->n + 1, sizeof(char*));
	int* seenCounts = calloc(oldStatics->n + 1, sizeof(int));
	size_t nSeen = 0;
	for (size_t i = 0; i < oldStatics->n; ++i) {
		const struct UprStaticEncounter* oldP = oldStatics->v[i];
		const struct UprStaticEncounter* newP = newStatics.v[i];
		checkValue = _cv(checkValue, newP->pkmn->number);
		struct UprLog os = { 0 };
		_staticToString(&os, oldP, printLevel);
		_print(log, os.s);
		size_t k = 0;
		for (; k < nSeen; ++k) if (!strcmp(seenKeys[k], os.s)) break;
		if (k < nSeen) {
			_printf(log, "(%d)", ++seenCounts[k]);
			free(os.s);
		} else {
			seenKeys[nSeen] = os.s;
			seenCounts[nSeen++] = 1;
		}
		_print(log, " => ");
		struct UprLog ns = { 0 };
		_staticToString(&ns, newP, printLevel);
		_println(log, ns.s);
		free(ns.s);
	}
	_println(log, "");
	for (size_t k = 0; k < nSeen; ++k) free(seenKeys[k]);
	free(seenKeys);
	free(seenCounts);
	uprGen3FreeStatics(&newStatics);
	return checkValue;
}

// Randomizer.logWildPokemonChanges (non-Gen 1, non-Gen 7 branch)
static void _logWildPokemonChanges(struct UprRandomizer* r) {
	struct UprLog* log = &r->log;
	struct UprSettings* s = r->settings;
	struct UprGen3* g = r->rh;
	_println(log, "--Wild Pokemon--");
	bool useTimeBased = s->useTimeBasedEncounters || (s->wildPokemonMod == SET(WildPokemonMod, UNCHANGED) && s->wildLevelsModified);
	struct UprPtrList encs;
	uprGen3GetEncounters(g, useTimeBased, &encs);
	for (size_t i = 0; i < encs.n; ++i) {
		struct UprEncounterSet* es = encs.v[i];
		_printf(log, "Set #%d ", (int) i + 1);
		if (es->displayName) _printf(log, "- %s ", es->displayName);
		_printf(log, "(rate=%d)", (int) es->rate);
		_println(log, "");
		for (size_t k = 0; k < es->encounters.n; ++k) {
			struct UprEncounter* e = es->encounters.v[k];
			char sb[96];
			if (e->maxLevel > 0 && e->maxLevel != e->level) {
				snprintf(sb, sizeof(sb), "%s Lvs %d-%d", e->pokemon->name, (int) e->level, (int) e->maxLevel);
			} else {
				snprintf(sb, sizeof(sb), "%s Lv%d", e->pokemon->name, (int) e->level);
			}
			_padRight(log, sb, 25);
			struct UprPokemon* p = e->pokemon;
			_printf(log, "HP %-3d ATK %-3d DEF %-3d SPATK %-3d SPDEF %-3d SPEED %-3d", (int) p->hp, (int) p->attack, (int) p->defense,
			        (int) p->spatk, (int) p->spdef, (int) p->speed);
			_println(log, "");
		}
		_println(log, "");
	}
	_println(log, "");
	uprGen3FreeEncounters(&encs);
}

// Randomizer.logPickupItems
static void _logPickupItems(struct UprRandomizer* r) {
	struct UprLog* log = &r->log;
	struct UprGen3* g = r->rh;
	struct UprPtrList items;
	uprGen3GetPickupItems(g, &items);
	_println(log, "--Pickup Items--");
	for (int lr = 0; lr < 10; ++lr) {
		_printf(log, "Level %d-%d" NEWLINE, lr * 10 + 1, (lr + 1) * 10);
		// TreeMap<probability, names> printed in descending key order; insertion order within a key
		int32_t probs[64];
		int nProbs = 0;
		for (size_t i = 0; i < items.n; ++i) {
			int32_t p = ((struct UprPickupItem*) items.v[i])->probabilities[lr];
			if (p <= 0) continue;
			bool have = false;
			for (int k = 0; k < nProbs; ++k) if (probs[k] == p) have = true;
			if (!have && nProbs < 64) probs[nProbs++] = p;
		}
		for (int a = 0; a < nProbs; ++a) { // sort descending
			for (int b = a + 1; b < nProbs; ++b) {
				if (probs[b] > probs[a]) {
					int32_t t = probs[a];
					probs[a] = probs[b];
					probs[b] = t;
				}
			}
		}
		for (int k = 0; k < nProbs; ++k) {
			_printf(log, "%d%%: ", (int) probs[k]);
			bool first = true;
			for (size_t i = 0; i < items.n; ++i) {
				struct UprPickupItem* p = items.v[i];
				if (p->probabilities[lr] != probs[k]) continue;
				if (!first) _print(log, ", ");
				_print(log, g->itemNames[p->item]);
				first = false;
			}
			_println(log, "");
		}
		_println(log, "");
	}
	_println(log, "");
	for (size_t i = 0; i < items.n; ++i) free(items.v[i]);
	uprPtrListFree(&items);
}

static int _strcmpp(const void* a, const void* b) {
	return strcmp(*(char* const*) a, *(char* const*) b); // UTF-8 byte order == UTF-16 order for BMP text
}

// Randomizer.logMovesetChanges (non-Gen 1 branch)
static void _logMovesetChanges(struct UprRandomizer* r) {
	struct UprLog* log = &r->log;
	struct UprGen3* g = r->rh;
	_println(log, "--Pokemon Movesets--");
	struct UprMovesets ms;
	uprGen3GetMovesLearnt(g, &ms);
	struct UprIntListMap em;
	uprGen3GetEggMoves(g, &em);
	char** strs = calloc(g->pokemonList.n, sizeof(char*));
	size_t nStrs = 0;
	int i = 1;
	for (size_t k = 0; k < g->pokemonList.n; ++k) {
		struct UprPokemon* p = g->pokemonList.v[k];
		if (!p || p->actuallyCosmetic) continue;
		struct UprLog sb = { 0 };
		_printf(&sb, "%03d %s", i, p->name);
		_print(&sb, " -> "); // the Java appends this before evolutionsFrom.get(0) throws, so it stays
		if (p->evolutionsFrom.n > 0) {
			_print(&sb, ((struct UprEvolution*) p->evolutionsFrom.v[0])->to->name);
		} else {
			_print(&sb, " (no evolution)");
		}
		_print(&sb, NEWLINE);
		_printf(&sb, "HP  %-3d" NEWLINE "ATK %-3d" NEWLINE "DEF %-3d" NEWLINE "SPA %-3d" NEWLINE "SPD %-3d" NEWLINE "SPE %-3d" NEWLINE,
		        (int) p->hp, (int) p->attack, (int) p->defense, (int) p->spatk, (int) p->spdef, (int) p->speed);
		++i;
		struct UprMoveLearntList* data = &ms.list[p->number];
		for (size_t m = 0; m < data->n; ++m) {
			struct UprMoveLearnt* ml = &data->v[m];
			const char* name = g->moves[ml->move] ? g->moves[ml->move]->name : NULL;
			if (!name) {
				_printf(&sb, "invalid move at level%d", (int) ml->level);
			} else if (ml->level == 0) {
				_printf(&sb, "Learned upon evolution: %s" NEWLINE, name);
			} else {
				_printf(&sb, "Level %-2d: %s" NEWLINE, (int) ml->level, name);
			}
		}
		if (p->number < em.count && em.present[p->number] && em.list[p->number].n != 0) {
			_print(&sb, "Egg Moves:" NEWLINE);
			for (size_t m = 0; m < em.list[p->number].n; ++m) {
				_printf(&sb, " - %s" NEWLINE, g->moves[em.list[p->number].v[m]]->name);
			}
		}
		strs[nStrs++] = strdup(sb.s);
		free(sb.s);
	}
	qsort(strs, nStrs, sizeof(char*), _strcmpp);
	for (size_t k = 0; k < nStrs; ++k) {
		_println(log, strs[k]);
		free(strs[k]);
	}
	free(strs);
	_println(log, "");
	for (int32_t n = 0; n < ms.count; ++n) free(ms.list[n].v);
	free(ms.list);
	for (int32_t n = 0; n < em.count; ++n) uprIntListFree(&em.list[n]);
	free(em.list);
	free(em.present);
}

// Randomizer.logPokemonTraitChanges (Gen 3 branch)
static void _logPokemonTraitChanges(struct UprRandomizer* r) {
	struct UprLog* log = &r->log;
	struct UprGen3* g = r->rh;
	(void) TYPE_NAMES_LOG;
	_println(log, "--Pokemon Base Stats & Types--");
	_print(log, "NUM|NAME      |TYPE             |  HP| ATK| DEF|SATK|SDEF| SPD");
	for (int i = 0; i < 2; ++i) _printf(log, "|ABILITY%d    ", i + 1);
	_print(log, "|ITEM");
	_println(log, "");
	int i = 0;
	for (size_t k = 0; k < g->pokemonList.n; ++k) {
		struct UprPokemon* p = g->pokemonList.v[k];
		if (!p || p->actuallyCosmetic) continue;
		++i;
		char type[64];
		snprintf(type, sizeof(type), "%s", p->primaryType < 0 ? "???" : _typeName(p->primaryType));
		if (p->secondaryType >= 0) {
			size_t n = strlen(type);
			snprintf(type + n, sizeof(type) - n, "/%s", _typeName(p->secondaryType));
		}
		_printf(log, "%3d|", i);
		_padRight(log, p->name, 13);
		_print(log, "|");
		_padRight(log, type, 17);
		_printf(log, "|%4d|%4d|%4d|%4d|%4d|%4d", (int) p->hp, (int) p->attack, (int) p->defense, (int) p->spatk, (int) p->spdef, (int) p->speed);
		_print(log, "|");
		_padRight(log, g->abilityNames[p->ability1], 12);
		_print(log, "|");
		_padRight(log, p->ability1 == p->ability2 ? "--" : g->abilityNames[p->ability2], 12);
		_print(log, "|");
		if (p->guaranteedHeldItem > 0) {
			_printf(log, "%s (100%%)", g->itemNames[p->guaranteedHeldItem]);
		} else {
			int itemCount = 0;
			if (p->commonHeldItem > 0) {
				++itemCount;
				_printf(log, "%s (common)", g->itemNames[p->commonHeldItem]);
			}
			if (p->rareHeldItem > 0) {
				if (itemCount > 0) _print(log, ", ");
				++itemCount;
				_printf(log, "%s (rare)", g->itemNames[p->rareHeldItem]);
			}
			if (p->darkGrassHeldItem > 0) {
				if (itemCount > 0) _print(log, ", ");
				_printf(log, "%s (dark grass only)", g->itemNames[p->darkGrassHeldItem]);
			}
		}
		_println(log, "");
	}
	_println(log, "");
}

// ---------------------------------------------------------------- Randomizer.randomize

int32_t uprRandomize(struct UprRandomizer* r, int64_t seed) {
	struct UprSettings* s = r->settings;
	struct UprGen3* g = r->rh;
	struct UprLog* log = &r->log;
	_seed(r, seed);
	int32_t checkValue = 0;
	char settingsString[512];
	uprSettingsToString(s, settingsString, sizeof(settingsString));
	_println(log, "Randomizer Version: 4.6.1");
	_printf(log, "Random Seed: %lld" NEWLINE, (long long) seed);
	_printf(log, "Settings String: 322%s" NEWLINE, settingsString);
	_println(log, "");

	bool movesUpdated = false, movesChanged = false, movesetsChanged = false, pokemonTraitsChanged = false;
	bool startersChanged = false, evolutionsChanged = false, trainersChanged = false, trainerMovesetsChanged = false;
	bool staticsChanged = false, wildsChanged = false, tmMovesChanged = false, moveTutorMovesChanged = false;
	bool tradesChanged = false, tmsHmsCompatChanged = false, tutorCompatChanged = false, shopsChanged = false;
	(void) trainerMovesetsChanged;
	(void) tutorCompatChanged;

	_setPokemonPool(r);
	if (s->limitPokemon) _unported(r, "removeEvosForPokemonPool");
	if (s->updateMoves) _unported(r, "updateMoves");
	if (s->randomizeMovePowers || s->randomizeMoveAccuracies || s->randomizeMovePPs || s->randomizeMoveTypes) {
		_unported(r, "move data randomization");
		movesChanged = true;
	}
	if (s->currentMiscTweaks != 0) uprApplyMiscTweaks(r); // NO_MISC_TWEAKS = 0
	if (s->updateBaseStats) _unported(r, "updatePokemonStats");
	if (s->standardizeEXPCurves) uprStandardizeEXPCurves(r);
	if (s->typesMod != SET(TypesMod, UNCHANGED)) _unported(r, "randomizePokemonTypes");
	if (s->randomizeWildPokemonHeldItems) {
		uprRandomizeWildHeldItems(r);
		pokemonTraitsChanged = true;
	}
	if (s->evolutionsMod == SET(EvolutionsMod, RANDOM)) {
		if (!uprRandomizeEvolutions(r)) return 0;
		evolutionsChanged = true;
	} else if (s->evolutionsMod == SET(EvolutionsMod, RANDOM_EVERY_LEVEL)) {
		_unported(r, "randomizeEvolutionsEveryLevel");
		evolutionsChanged = true;
	}
	if (evolutionsChanged) {
		_logEvolutionChanges(r);
	}
	if (s->baseStatisticsMod == SET(BaseStatisticsMod, SHUFFLE)) {
		_unported(r, "shufflePokemonStats");
		pokemonTraitsChanged = true;
	} else if (s->baseStatisticsMod == SET(BaseStatisticsMod, RANDOM)) {
		uprRandomizePokemonStats(r);
		pokemonTraitsChanged = true;
	}
	if (s->abilitiesMod == SET(AbilitiesMod, RANDOMIZE)) {
		uprRandomizeAbilities(r);
		pokemonTraitsChanged = true;
	}
	if (pokemonTraitsChanged) {
		_logPokemonTraitChanges(r);
	} else {
		_println(log, "Pokemon base stats & type: unchanged" NEWLINE);
	}
	for (size_t i = 0; i < g->pokemonList.n; ++i) {
		struct UprPokemon* p = g->pokemonList.v[i];
		if (!p) continue;
		int32_t vals[] = { p->hp, p->attack, p->defense, p->speed, p->spatk, p->spdef, p->ability1, p->ability2, p->ability3 };
		for (size_t k = 0; k < 9; ++k) checkValue = _cv(checkValue, vals[k]);
	}
	if (s->changeImpossibleEvolutions) uprRemoveImpossibleEvolutions(r);
	if (s->makeEvolutionsEasier) _unported(r, "makeEvolutionsEasier");
	if (s->removeTimeBasedEvolutions) uprRemoveTimeBasedEvolutions(r);
	if (s->changeImpossibleEvolutions) {
		_println(log, "--Removing Impossible Evolutions--");
		_logUpdatedEvolutions(r, &r->impossibleEvolutionUpdates, &r->easierEvolutionUpdates);
	}
	if (s->makeEvolutionsEasier) _unported(r, "log makeEvolutionsEasier");
	if (s->removeTimeBasedEvolutions) {
		_println(log, "--Removing Timed-Based Evolutions--");
		_logUpdatedEvolutions(r, &r->timeBasedEvolutionUpdates, NULL);
	}
	if (s->startersMod == SET(StartersMod, CUSTOM)) {
		_unported(r, "customStarters");
		startersChanged = true;
	} else if (s->startersMod == SET(StartersMod, COMPLETELY_RANDOM)) {
		uprRandomizeStarters(r, false);
		startersChanged = true;
	} else if (s->startersMod == SET(StartersMod, RANDOM_WITH_TWO_EVOLUTIONS)) {
		uprRandomizeStarters(r, true);
		startersChanged = true;
	}
	if (s->randomizeStartersHeldItems) uprRandomizeStarterHeldItems(r);
	if (startersChanged) { // Randomizer.logStarters
		if (s->startersMod == SET(StartersMod, CUSTOM)) _println(log, "--Custom Starters--");
		else if (s->startersMod == SET(StartersMod, COMPLETELY_RANDOM)) _println(log, "--Random Starters--");
		else if (s->startersMod == SET(StartersMod, RANDOM_WITH_TWO_EVOLUTIONS)) _println(log, "--Random 2-Evolution Starters--");
		for (size_t i = 0; i < r->pickedStarters.n; ++i) {
			_printf(log, "Set starter %d to %s", (int) i + 1, ((struct UprPokemon*) r->pickedStarters.v[i])->name);
			_println(log, "");
		}
		_println(log, "");
	}
	if (movesChanged) {
		_unported(r, "logMoveChanges");
	} else if (!movesUpdated) {
		_println(log, "Move Data: Unchanged." NEWLINE);
	}
	if (s->movesetsMod != SET(MovesetsMod, UNCHANGED) && s->movesetsMod != SET(MovesetsMod, METRONOME_ONLY)) {
		uprRandomizeMovesLearnt(r);
		if (r->failed) return 0;
		uprRandomizeEggMoves(r);
		movesetsChanged = true;
	}
	if (s->reorderDamagingMoves) _unported(r, "orderDamagingMovesByDamage");
	if (movesetsChanged) {
		_logMovesetChanges(r);
	} else if (s->movesetsMod == SET(MovesetsMod, METRONOME_ONLY)) {
		_println(log, "Pokemon Movesets: Metronome Only." NEWLINE);
	} else {
		_println(log, "Pokemon Movesets: Unchanged." NEWLINE);
	}
	if (s->movesetsMod != SET(MovesetsMod, METRONOME_ONLY) && s->tmsMod == SET(TMsMod, RANDOM)) {
		uprRandomizeTMMoves(r);
		tmMovesChanged = true;
	}
	if (tmMovesChanged) { // Randomizer.logTMMoves
		_println(log, "--TM Moves--");
		struct UprIntList tms;
		uprGen3GetTMMoves(g, &tms);
		for (size_t i = 0; i < tms.n; ++i) {
			_printf(log, "TM%02d %s" NEWLINE, (int) i + 1, g->moves[tms.v[i]]->name);
			checkValue = _cv(checkValue, tms.v[i]);
		}
		_println(log, "");
		uprIntListFree(&tms);
	} else if (s->movesetsMod == SET(MovesetsMod, METRONOME_ONLY)) {
		_println(log, "TM Moves: Metronome Only." NEWLINE);
	} else {
		_println(log, "TM Moves: Unchanged." NEWLINE);
	}
	if (s->tmsHmsCompatibilityMod == SET(TMsHMsCompatibilityMod, COMPLETELY_RANDOM)
	    || s->tmsHmsCompatibilityMod == SET(TMsHMsCompatibilityMod, RANDOM_PREFER_TYPE)) {
		uprRandomizeTMHMCompatibility(r);
		tmsHmsCompatChanged = true;
	} else if (s->tmsHmsCompatibilityMod == SET(TMsHMsCompatibilityMod, FULL)) {
		_unported(r, "fullTMHMCompatibility");
		tmsHmsCompatChanged = true;
	}
	if (s->tmLevelUpMoveSanity) {
		_unported(r, "ensureTMCompatSanity");
		tmsHmsCompatChanged = true;
	}
	if (s->fullHMCompat) {
		uprFullHMCompatibility(r);
		tmsHmsCompatChanged = true;
	}
	if (tmsHmsCompatChanged) {
		uprCopyTMCompatibilityToCosmeticFormes(r);
		_logTMHMCompatibility(r);
	}
	if (uprGen3HasMoveTutors(g)) {
		struct UprIntList oldMtMoves;
		uprGen3GetMoveTutorMoves(g, &oldMtMoves);
		if (s->movesetsMod != SET(MovesetsMod, METRONOME_ONLY) && s->moveTutorMovesMod == SET(MoveTutorMovesMod, RANDOM)) {
			_unported(r, "randomizeMoveTutorMoves");
			moveTutorMovesChanged = true;
		}
		if (moveTutorMovesChanged) {
			_unported(r, "logMoveTutorMoves");
		} else if (s->movesetsMod == SET(MovesetsMod, METRONOME_ONLY)) {
			_println(log, "Move Tutor Moves: Metronome Only." NEWLINE);
		} else {
			_println(log, "Move Tutor Moves: Unchanged." NEWLINE);
		}
		if (s->moveTutorsCompatibilityMod != SET(MoveTutorsCompatibilityMod, UNCHANGED) || s->tutorLevelUpMoveSanity) {
			_unported(r, "move tutor compatibility");
		}
		uprIntListFree(&oldMtMoves);
	}
	if (s->additionalRegularTrainerPokemon > 0 || s->additionalImportantTrainerPokemon > 0 || s->additionalBossTrainerPokemon > 0) {
		uprAddTrainerPokemon(r);
		if (r->failed) return 0;
		trainersChanged = true;
	}
	if (s->doubleBattleMode) _unported(r, "doubleBattleMode");
	if (s->trainersMod != SET(TrainersMod, UNCHANGED)) {
		uprRandomizeTrainerPokes(r);
		if (r->failed) return 0;
		trainersChanged = true;
	} else if (s->trainersLevelModified) {
		uprOnlyChangeTrainerLevels(r);
		if (r->failed) return 0;
		trainersChanged = true;
	}
	if ((s->trainersMod != SET(TrainersMod, UNCHANGED) || s->startersMod != SET(StartersMod, UNCHANGED))
	    && s->rivalCarriesStarterThroughout) {
		if (!uprRivalCarriesStarter(r)) return 0;
		trainersChanged = true;
	}
	if (s->trainersForceFullyEvolved) {
		uprForceFullyEvolvedTrainerPokes(r);
		if (r->failed) return 0;
		trainersChanged = true;
	}
	if (s->betterTrainerMovesets) _unported(r, "pickTrainerMovesets");
	if (s->randomizeHeldItemsForBossTrainerPokemon || s->randomizeHeldItemsForImportantTrainerPokemon
	    || s->randomizeHeldItemsForRegularTrainerPokemon) {
		_unported(r, "randomizeTrainerHeldItems");
	}
	// Randomizer.getTrainerNames: "" then each trainer's fullDisplayName / name / ""
	struct UprPtrList origTrainers;
	uprGen3GetTrainers(g, &origTrainers);
	size_t nOrigNames = origTrainers.n + 1;
	char** originalTrainerNames = calloc(nOrigNames, sizeof(char*));
	originalTrainerNames[0] = strdup("");
	for (size_t i = 0; i < origTrainers.n; ++i) {
		struct UprTrainer* t = origTrainers.v[i];
		originalTrainerNames[i + 1] = strdup(t->fullDisplayName ? t->fullDisplayName : t->name ? t->name : "");
	}
	uprGen3FreeTrainers(&origTrainers);
	bool trainerNamesChanged = false;
	if (s->randomizeTrainerClassNames) { // canChangeTrainerText() is true in Gen 3
		if (!uprRandomizeTrainerClassNames(r)) return 0;
		trainersChanged = true;
		trainerNamesChanged = true;
	}
	if (s->randomizeTrainerNames) {
		if (!uprRandomizeTrainerNames(r)) return 0;
		trainersChanged = true;
		trainerNamesChanged = true;
	}
	if (trainersChanged) {
		_maybeLogTrainerChanges(r, originalTrainerNames, nOrigNames, trainerNamesChanged);
	} else {
		_println(log, "Trainers: Unchanged." NEWLINE);
	}
	for (size_t i = 0; i < nOrigNames; ++i) free(originalTrainerNames[i]);
	free(originalTrainerNames);
	if (s->movesetsMod == SET(MovesetsMod, METRONOME_ONLY)) _unported(r, "metronomeOnlyMode");
	{
		struct UprPtrList trainers;
		uprGen3GetTrainers(g, &trainers);
		for (size_t i = 0; i < trainers.n; ++i) {
			struct UprTrainer* t = trainers.v[i];
			for (size_t k = 0; k < t->pokemon.n; ++k) {
				struct UprTrainerPokemon* tp = t->pokemon.v[k];
				checkValue = _cv(checkValue, tp->level);
				checkValue = _cv(checkValue, tp->pokemon->number);
			}
		}
	}
	if (uprEntryValue(&g->entry, "StaticPokemonSupport") > 0) { // canChangeStaticPokemon
		struct UprPtrList oldStatics;
		uprGen3GetStaticPokemon(g, &oldStatics);
		if (s->staticPokemonMod != SET(StaticPokemonMod, UNCHANGED)) {
			uprRandomizeStaticPokemon(r);
			staticsChanged = true;
		} else if (s->staticLevelModified) {
			_unported(r, "onlyChangeStaticLevels");
			staticsChanged = true;
		}
		if (staticsChanged) {
			checkValue = _logStaticPokemon(r, checkValue, &oldStatics);
		} else {
			_println(log, "Static Pokemon: Unchanged." NEWLINE);
		}
		uprGen3FreeStatics(&oldStatics);
	}
	if (s->useMinimumCatchRate) uprChangeCatchRates(r);
	if (s->wildPokemonMod == SET(WildPokemonMod, AREA_MAPPING)) {
		uprArea1to1Encounters(r);
		wildsChanged = true;
	} else if (s->wildPokemonMod != SET(WildPokemonMod, UNCHANGED)) {
		_unported(r, "randomEncounters / game1to1Encounters");
		wildsChanged = true;
	} else if (s->wildLevelsModified) {
		uprOnlyChangeWildLevels(r);
		wildsChanged = true;
	}
	if (wildsChanged) {
		_logWildPokemonChanges(r);
	} else {
		_println(log, "Wild Pokemon: Unchanged." NEWLINE);
	}
	bool useTimeBased = s->useTimeBasedEncounters || (s->wildPokemonMod == SET(WildPokemonMod, UNCHANGED) && s->wildLevelsModified);
	{
		struct UprPtrList encs;
		uprGen3GetEncounters(g, useTimeBased, &encs);
		for (size_t i = 0; i < encs.n; ++i) {
			struct UprEncounterSet* es = encs.v[i];
			for (size_t k = 0; k < es->encounters.n; ++k) {
				struct UprEncounter* e = es->encounters.v[k];
				checkValue = _cv(checkValue, e->level);
				checkValue = _cv(checkValue, e->pokemon->number);
			}
		}
	}
	{
		struct UprPtrList oldTrades;
		uprGen3GetIngameTrades(g, &oldTrades);
		if (s->inGameTradesMod != SET(InGameTradesMod, UNCHANGED)) {
			uprRandomizeIngameTrades(r);
			tradesChanged = true;
		}
		if (tradesChanged) { // Randomizer.logTrades
			_println(log, "--In-Game Trades--");
			struct UprPtrList newTrades;
			uprGen3GetIngameTrades(g, &newTrades);
			for (size_t i = 0; i < oldTrades.n; ++i) {
				struct UprIngameTrade* o = oldTrades.v[i];
				struct UprIngameTrade* n = newTrades.v[i];
				_print(log, "Trade ");
				_padRight(log, o->requestedPokemon ? o->requestedPokemon->name : "Any", 11);
				_print(log, " -> ");
				_padRight(log, o->nickname, 11);
				_print(log, " the ");
				_padRight(log, o->givenPokemon->name, 11);
				_print(log, "        ->      ");
				_padRight(log, n->requestedPokemon ? n->requestedPokemon->name : "Any", 11);
				_print(log, " -> ");
				_padRight(log, n->nickname, 15);
				_printf(log, " the %s" NEWLINE, n->givenPokemon->name);
			}
			_println(log, "");
			uprGen3FreeIngameTrades(&newTrades);
		}
		uprGen3FreeIngameTrades(&oldTrades);
	}
	if (s->fieldItemsMod == SET(FieldItemsMod, SHUFFLE)) {
		_unported(r, "shuffleFieldItems");
	} else if (s->fieldItemsMod != SET(FieldItemsMod, UNCHANGED)) {
		uprRandomizeFieldItems(r);
	}
	if (s->shopItemsMod != SET(ShopItemsMod, UNCHANGED)) {
		_unported(r, "shop items");
		shopsChanged = true;
	}
	if (shopsChanged) _unported(r, "logShops");
	if (s->pickupItemsMod == SET(PickupItemsMod, RANDOM)) {
		uprRandomizePickupItems(r);
		_logPickupItems(r);
	}

	// randomizeIntroPokemon (Emerald)
	if (g->entry.romType == UPR_ROMTYPE_EM) {
		uprGen3SetIntroPokemonEm(g, uprRandomPokemon(r));
	} else if (g->entry.romType == UPR_ROMTYPE_FRLG) {
		uprRandomizeIntroPokemonFRLG(r);
	} else {
		uprRandomizeIntroPokemonRS(r);
	}
	// writeCheckValueToROM: nothing in Gen 3. saveRomFile -> savingRom (the caller writes the file)
	uprGen3SavingRom(g);

	_println(log, "------------------------------------------------------------------");
	_printf(log, "Randomization of %s completed." NEWLINE, g->entry.name);
	_println(log, "Time elapsed: 0ms");
	_printf(log, "RNG Calls: %lld" NEWLINE, (long long) (r->calls + r->cosmeticCalls));
	_println(log, "------------------------------------------------------------------");
	_println(log, "");
	_println(log, "--ROM Diagnostics--");
	if (g->entry.expectedCRC32 != g->actualCRC32) { // isRomValid
		_println(log, "The ROM you loaded is not a clean, official ROM.\nRandomizing ROM hacks or bad ROM dumps is not supported and may cause issues.\n");
	}
	_printf(log, "File name: %s" NEWLINE, r->romFileName);
	_printf(log, "Original ROM CRC32: %08llX" NEWLINE, (unsigned long long) g->originalCRC32);
	return checkValue;
}
