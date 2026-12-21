/* ironmon-3ds: randomizer port: Gen3RomHandler setters that rewrite game text (TM moves, TM/HM compatibility),
 * plus the RomFunctions text formatters they use.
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

// ---------------------------------------------------------------- small string helpers (UTF-8, Java semantics)

struct _Str {
	char* s;
	size_t n, cap;
};

static void _sAppendN(struct _Str* b, const char* s, size_t n) {
	if (b->n + n + 1 > b->cap) {
		size_t c = b->cap ? b->cap * 2 : 64;
		while (c < b->n + n + 1) c *= 2;
		b->s = realloc(b->s, c);
		b->cap = c;
	}
	memcpy(b->s + b->n, s, n);
	b->n += n;
	b->s[b->n] = '\0';
}

static void _sAppend(struct _Str* b, const char* s) {
	_sAppendN(b, s, strlen(s));
}

static char* _sTake(struct _Str* b) { // never NULL
	if (!b->s) _sAppendN(b, "", 0);
	return b->s;
}

// String.replace(CharSequence, CharSequence): all non-overlapping occurrences, left to right. Frees src.
static char* _replace(char* src, const char* from, const char* to) {
	size_t fl = strlen(from);
	if (fl == 0) return src;
	struct _Str b = { 0 };
	const char* p = src;
	const char* hit;
	while ((hit = strstr(p, from))) {
		_sAppendN(&b, p, (size_t) (hit - p));
		_sAppend(&b, to);
		p = hit + fl;
	}
	_sAppend(&b, p);
	free(src);
	return _sTake(&b);
}

// String.split(literal) with limit 0: trailing empty strings are removed. Returns count; *out is malloc'd strings.
static size_t _split(const char* s, const char* sep, char*** out) {
	size_t sl = strlen(sep), n = 0, cap = 8;
	char** v = malloc(sizeof(char*) * cap);
	const char* p = s;
	for (;;) {
		const char* hit = strstr(p, sep);
		size_t len = hit ? (size_t) (hit - p) : strlen(p);
		if (n == cap) {
			cap *= 2;
			v = realloc(v, sizeof(char*) * cap);
		}
		v[n] = malloc(len + 1);
		memcpy(v[n], p, len);
		v[n][len] = '\0';
		++n;
		if (!hit) break;
		p = hit + sl;
	}
	if (s[0] != '\0') { // "".split(x) is [""]; otherwise drop trailing empties
		while (n > 0 && v[n - 1][0] == '\0') free(v[--n]);
	}
	*out = v;
	return n;
}

static void _freeSplit(char** v, size_t n) {
	for (size_t i = 0; i < n; ++i) free(v[i]);
	free(v);
}

static bool _endsWith(const char* s, const char* suf) {
	size_t a = strlen(s), b = strlen(suf);
	return a >= b && !memcmp(s + a - b, suf, b);
}

// Last UTF-16 char of a word as a code point (0 for an empty word); BMP text only in these templates.
static uint32_t _lastChar(const char* w) {
	size_t n = strlen(w);
	if (!n) return 0;
	size_t i = n - 1;
	while (i > 0 && ((unsigned char) w[i] & 0xC0) == 0x80) --i;
	const unsigned char* u = (const unsigned char*) w + i;
	if (u[0] < 0x80) return u[0];
	if ((u[0] & 0xE0) == 0xC0) return ((u[0] & 0x1Fu) << 6) | (u[1] & 0x3Fu);
	if ((u[0] & 0xF0) == 0xE0) return ((u[0] & 0x0Fu) << 12) | ((u[1] & 0x3Fu) << 6) | (u[2] & 0x3Fu);
	return 0xFFFD;
}

// Gen3RomHandler.ssd: translateString(text).length
static int _ssd(const struct UprGen3* g, const char* text) {
	size_t len = 0;
	uint8_t* t = uprTranslateString(&g->text, text, &len);
	free(t);
	return (int) len;
}

// ---------------------------------------------------------------- RomFunctions text formatters

// RomFunctions.rewriteDescriptionForNewLineSize
static char* _rewriteDescription(const struct UprGen3* g, const char* desc, const char* newline, int lineSize) {
	char* d = strdup(desc);
	char dashNl[16];
	snprintf(dashNl, sizeof(dashNl), "-%s", newline);
	d = _replace(d, dashNl, "");
	d = _replace(d, newline, " ");
	d = _replace(d, "Sp. Atk", "Sp__Atk");
	d = _replace(d, "Sp. Def", "Sp__Def");
	d = _replace(d, "SP. ATK", "SP__ATK");
	d = _replace(d, "SP. DEF", "SP__DEF");
	char** words;
	size_t nw = _split(d, " ", &words);
	free(d);
	struct _Str full = { 0 }, line = { 0 };
	int wc = 0, cc = 0, written = 0;
	for (size_t i = 0; i < nw; ++i) {
		words[i] = _replace(words[i], "SP__", "SP. ");
		words[i] = _replace(words[i], "Sp__", "Sp. ");
		int req = _ssd(g, words[i]);
		if (wc > 0) ++req;
		if (cc + req <= lineSize) {
			if (wc > 0) _sAppend(&line, " ");
			_sAppend(&line, words[i]);
			++wc;
			cc += req;
		} else {
			if (wc > 0) {
				if (written > 0) _sAppend(&full, newline);
				_sAppend(&full, _sTake(&line));
				++written;
				line.n = 0;
				line.s[0] = '\0';
			}
			_sAppend(&line, words[i]);
			wc = 1;
			cc = _ssd(g, words[i]);
		}
	}
	if (wc > 0) {
		if (written > 0) _sAppend(&full, newline);
		_sAppend(&full, _sTake(&line));
	}
	free(line.s);
	_freeSplit(words, nw);
	return _sTake(&full);
}

// RomFunctions.formatTextWithReplacements with replacements == null
static char* _formatText(const struct UprGen3* g, const char* text, const char* newline, const char* extraline,
                         const char* newpara, int maxLineLength) {
	char* t = strdup(text);
	bool endsWithPara = false;
	if (_endsWith(t, newpara)) {
		endsWithPara = true;
		t[strlen(t) - strlen(newpara)] = '\0';
	}
	t = _replace(t, newline, " ");
	t = _replace(t, extraline, " ");
	char** paras;
	size_t np = _split(t, newpara, &paras); // split(regex of the literal newpara)
	free(t);
	struct _Str result = { 0 };
	int sentenceNewLineSize = maxLineLength / 2 > 10 ? maxLineLength / 2 : 10;
	for (size_t para = 0; para < np; ++para) {
		char** words;
		size_t nw = _split(paras[para], " ", &words);
		struct _Str full = { 0 }, line = { 0 };
		int wc = 0, cc = 0, written = 0;
		uint32_t last = 0;
		for (size_t i = 0; i < nw; ++i) {
			const char* word = words[i];
			int req = _ssd(g, word);
			if (wc > 0) ++req;
			if (cc + req > maxLineLength
			    || (cc >= sentenceNewLineSize && (last == '.' || last == '?' || last == '!' || last == 0x2026 || last == ','))) {
				if (wc > 0) {
					if (written > 1) _sAppend(&full, extraline);
					else if (written == 1) _sAppend(&full, newline);
					_sAppend(&full, _sTake(&line));
					++written;
					line.n = 0;
					line.s[0] = '\0';
				}
				_sAppend(&line, word);
				wc = 1;
				cc = _ssd(g, word);
			} else {
				if (wc > 0) _sAppend(&line, " ");
				_sAppend(&line, word);
				++wc;
				cc += req;
			}
			last = _lastChar(word);
		}
		if (wc > 0) {
			if (written > 1) _sAppend(&full, extraline);
			else if (written == 1) _sAppend(&full, newline);
			_sAppend(&full, _sTake(&line));
		}
		if (para > 0) _sAppend(&result, newpara);
		_sAppend(&result, _sTake(&full));
		free(full.s);
		free(line.s);
		_freeSplit(words, nw);
	}
	if (endsWithPara) _sAppend(&result, newpara);
	_freeSplit(paras, np);
	return _sTake(&result);
}

// ---------------------------------------------------------------- setTMMoves

// Gen3RomHandler.setTMMoves. Returns false only where the Java logs "Couldn't insert ..." and returns early.
bool uprGen3SetTMMoves(struct UprGen3* g, const int32_t* moveIndexes) {
	if (!g->mapLoadingDone) {
		uprGen3PreprocessMaps(g);
		g->mapLoadingDone = true;
	}
	uint8_t* rom = g->rom.data;
	int32_t offset = uprEntryValue(&g->entry, "TmMoves");
	for (int i = 1; i <= C3(tmCount); ++i) uprWriteWord(&g->rom, offset + (i - 1) * 2, moveIndexes[i - 1]);
	int32_t otherOffset = uprEntryValue(&g->entry, "TmMovesDuplicate");
	if (otherOffset > 0) memmove(rom + otherOffset, rom + offset, (size_t) C3(tmCount) * 2);
	int32_t iiOffset = uprEntryValue(&g->entry, "ItemImages");
	if (iiOffset > 0) {
		size_t nPals = 0;
		const int32_t* pals = uprEntryArray(&g->entry, "TmPals", &nPals);
		for (int i = 0; i < 50; ++i) {
			struct UprMove* mv = g->moves[moveIndexes[i]];
			int typeID = uprGen3TypeToByte(mv->type);
			uprWritePointer(&g->rom, iiOffset + (C3(tmItemOffset) + i) * 8 + 4, pals[typeID]);
		}
	}
	int32_t fsOffset = uprEntryValue(&g->entry, "FreeSpace");
	if (uprEntryValue(&g->entry, "MoveDescriptions") > 0) {
		int32_t idOffset = uprEntryValue(&g->entry, "ItemData");
		int32_t mdOffset = uprEntryValue(&g->entry, "MoveDescriptions");
		int32_t entrySize = uprEntryValue(&g->entry, "ItemEntrySize");
		int limit = g->entry.romType == UPR_ROMTYPE_FRLG ? C3(frlgItemDescCharsPerLine) : C3(rseItemDescCharsPerLine);
		for (int i = 0; i < C3(tmCount); ++i) {
			int32_t itemBase = idOffset + (i + C3(tmItemOffset)) * entrySize;
			int32_t moveBase = mdOffset + (moveIndexes[i] - 1) * 4;
			int32_t textPtr = uprReadPointer(&g->rom, moveBase);
			char* moveDesc = uprReadString(&g->text, &g->rom, textPtr, -1);
			char* newDesc = _rewriteDescription(g, moveDesc, "\\n", limit);
			free(moveDesc);
			int need = _ssd(g, newDesc) + 1;
			int32_t at = uprFreeSpaceFinder(&g->rom, (uint8_t) C3(freeSpaceByte), need, fsOffset, true);
			if (at < fsOffset) {
				if (g->log) g->log("Couldn't insert new item description.\n");
				free(newDesc);
				return false;
			}
			uprWriteVariableLengthString(&g->text, &g->rom, newDesc, at);
			uprWritePointer(&g->rom, itemBase + C3(itemDataDescriptionOffset), at);
			free(newDesc);
		}
	}
	for (size_t k = 0; k < g->entry.nTmmt; ++k) {
		struct UprTmmtText* tte = &g->entry.tmmt[k];
		if (tte->actualOffset <= 0 || tte->isMoveTutor) continue;
		int32_t oldPointer = uprReadPointer(&g->rom, tte->actualOffset);
		if (oldPointer < 0 || (size_t) oldPointer >= g->rom.size) {
			if (g->log) g->log("Couldn't insert new TM text. Skipping remaining TM text updates.\n");
			return false;
		}
		const char* moveName = g->moves[moveIndexes[tte->number - 1]]->name;
		char* tmp = strdup(moveName);
		for (char* c = tmp; *c; ++c) if (*c == ' ') *c = '_';
		char* unformatted = _replace(strdup(tte->text), "[move]", tmp);
		char* newText = _formatText(g, unformatted, "\\n", "\\l", "\\p", C3(regularTextboxCharsPerLine));
		free(unformatted);
		newText = _replace(newText, tmp, moveName);
		free(tmp);
		int need = _ssd(g, newText) + 1;
		int32_t at = uprFreeSpaceFinder(&g->rom, 0xFF, need, fsOffset, true);
		if (at < fsOffset) {
			if (g->log) g->log("Couldn't insert new TM text.\n");
			free(newText);
			return false;
		}
		uprWriteVariableLengthString(&g->text, &g->rom, newText, at);
		free(newText);
		uint8_t needle[4];
		memcpy(needle, rom + tte->actualOffset, 4);
		int32_t minOff = tte->actualOffset - C3(pointerSearchRadius);
		if (minOff < 0) minOff = 0;
		int32_t maxOff = tte->actualOffset + C3(pointerSearchRadius);
		if ((size_t) maxOff > g->rom.size) maxOff = (int32_t) g->rom.size;
		struct UprIntList locs = { 0 };
		uprSearch(rom, minOff, maxOff, needle, 4, &locs);
		for (size_t i = 0; i < locs.n; ++i) uprWritePointer(&g->rom, locs.v[i], at);
		uprIntListFree(&locs);
	}
	return true;
}

// Gen3RomHandler.setTMHMCompatibility
void uprGen3SetTMHMCompatibility(struct UprGen3* g, const struct UprCompat* c) {
	int32_t offset = uprEntryValue(&g->entry, "PokemonTMHMCompat");
	for (int32_t num = 0; num < c->count; ++num) {
		const bool* flags = c->flags[num];
		if (!flags) continue;
		int32_t co = offset + g->pokedexToInternal[num] * 8;
		for (int j = 0; j < 8; ++j) {
			int b = 0;
			for (int i = 0; i < 8 && (j * 8 + 1 + i) < c->width; ++i) b |= (flags[j * 8 + 1 + i] ? 1 : 0) << i;
			g->rom.data[co + j] = (uint8_t) b;
		}
	}
}

void uprCompatFree(struct UprCompat* c) {
	for (int32_t i = 0; i < c->count; ++i) free(c->flags[i]);
	free(c->flags);
}

// ---------------------------------------------------------------- trainers

void uprGetMovesAtLevel(const struct UprMovesets* ms, int32_t pkmn, int32_t level, int32_t emptyValue, int32_t out[4]) {
	for (int i = 0; i < 4; ++i) out[i] = emptyValue;
	int moveCount = 0;
	const struct UprMoveLearntList* pool = &ms->list[pkmn];
	for (size_t k = 0; k < pool->n; ++k) {
		const struct UprMoveLearnt* ml = &pool->v[k];
		if (ml->level > level) break;
		bool known = false;
		for (int i = 0; i < moveCount; ++i) {
			if (out[i] == ml->move) {
				known = true;
				break;
			}
		}
		if (known) continue;
		if (moveCount == 4) {
			memmove(out, out + 1, sizeof(int32_t) * 3);
			out[3] = ml->move;
		} else {
			out[moveCount++] = ml->move;
		}
	}
}

bool uprGen3SetTrainers(struct UprGen3* g, const struct UprPtrList* trainers, bool doubleBattleMode) {
	int32_t baseOffset = uprEntryValue(&g->entry, "TrainerData");
	int32_t amount = uprEntryValue(&g->entry, "TrainerCount");
	int32_t entryLen = uprEntryValue(&g->entry, "TrainerEntrySize");
	int32_t fso = uprEntryValue(&g->entry, "FreeSpace");
	uint8_t* rom = g->rom.data;
	struct UprMovesets movesets;
	uprGen3GetMovesLearnt(g, &movesets);
	bool ok = true;
	for (int32_t i = 1; i < amount && ok; ++i) {
		int32_t trOffset = baseOffset + i * entryLen;
		struct UprTrainer* tr = trainers->v[i - 1];
		int32_t oldPokeType = rom[trOffset];
		int32_t oldPokeCount = rom[trOffset + (entryLen - 8)];
		int32_t newPokeCount = (int32_t) tr->pokemon.n;
		int32_t newDataSize = newPokeCount * ((tr->poketype & 1) == 1 ? 16 : 8);
		int32_t oldDataSize = oldPokeCount * ((oldPokeType & 1) == 1 ? 16 : 8);
		rom[trOffset] = (uint8_t) tr->poketype;
		rom[trOffset + (entryLen - 8)] = (uint8_t) newPokeCount;
		if (doubleBattleMode) {
			const char* tag = tr->tag;
			bool skip = tag && (!strncmp(tag, "RIVAL1-", 7) || !strncmp(tag, "FRIEND1-", 8) || _endsWith(tag, "NOTSTRONG"));
			if (!skip) rom[trOffset + (entryLen - 16)] = 0x01;
		}
		int32_t ptr;
		if (newDataSize > oldDataSize) {
			int32_t ws = uprFreeSpaceFinder(&g->rom, (uint8_t) C3(freeSpaceByte), newDataSize, fso, true);
			if (ws < fso) {
				ok = false;
				break;
			}
			uprWritePointer(&g->rom, trOffset + (entryLen - 4), ws);
			ptr = ws;
		} else {
			ptr = uprReadPointer(&g->rom, trOffset + (entryLen - 4));
		}
		bool haveItems = (tr->poketype & 2) == 2;
		if ((tr->poketype & 1) == 1) {
			for (int32_t poke = 0; poke < newPokeCount; ++poke) {
				struct UprTrainerPokemon* tp = tr->pokemon.v[poke];
				int32_t o = ptr + poke * 16;
				int32_t iv = 1 + (tp->IVs * 255) / 31;
				uprWriteWord(&g->rom, o, iv < 255 ? iv : 255);
				uprWriteWord(&g->rom, o + 2, tp->level);
				uprWriteWord(&g->rom, o + 4, g->pokedexToInternal[tp->pokemon->number]);
				int32_t movesStart;
				if (haveItems) {
					uprWriteWord(&g->rom, o + 6, tp->heldItem);
					movesStart = 8;
				} else {
					movesStart = 6;
					uprWriteWord(&g->rom, o + 14, 0);
				}
				if (tp->resetMoves) {
					int32_t pm[4];
					uprGetMovesAtLevel(&movesets, tp->pokemon->number, tp->level, 0, pm);
					for (int m = 0; m < 4; ++m) uprWriteWord(&g->rom, o + movesStart + m * 2, pm[m]);
				} else {
					for (int m = 0; m < 4; ++m) uprWriteWord(&g->rom, o + movesStart + m * 2, tp->moves[m]);
				}
			}
		} else {
			for (int32_t poke = 0; poke < newPokeCount; ++poke) {
				struct UprTrainerPokemon* tp = tr->pokemon.v[poke];
				int32_t o = ptr + poke * 8;
				int32_t iv = 1 + (tp->IVs * 255) / 31;
				uprWriteWord(&g->rom, o, iv < 255 ? iv : 255);
				uprWriteWord(&g->rom, o + 2, tp->level);
				uprWriteWord(&g->rom, o + 4, g->pokedexToInternal[tp->pokemon->number]);
				uprWriteWord(&g->rom, o + 6, haveItems ? tp->heldItem : 0);
			}
		}
	}
	if (ok && g->entry.romType == UPR_ROMTYPE_EM) {
		int32_t mossdeep = uprEntryValue(&g->entry, "MossdeepStevenTeamOffset");
		struct UprTrainer* st = trainers->v[amount - 1];
		for (int i = 0; i < 3; ++i) {
			int32_t o = mossdeep + i * 20;
			struct UprTrainerPokemon* tp = st->pokemon.v[i];
			uprWriteWord(&g->rom, o, g->pokedexToInternal[tp->pokemon->number]);
			rom[o + 2] = (uint8_t) tp->IVs;
			rom[o + 3] = (uint8_t) tp->level;
			for (int m = 0; m < 4; ++m) uprWriteWord(&g->rom, o + 12 + m * 2, tp->moves[m]);
		}
	}
	for (int32_t i = 0; i < movesets.count; ++i) free(movesets.list[i].v);
	free(movesets.list);
	return ok;
}

void uprGen3FreeTrainers(struct UprPtrList* l) {
	for (size_t i = 0; i < l->n; ++i) {
		struct UprTrainer* t = l->v[i];
		for (size_t k = 0; k < t->pokemon.n; ++k) {
			struct UprTrainerPokemon* tp = t->pokemon.v[k];
			free(tp->formeSuffix);
			free(tp);
		}
		uprPtrListFree(&t->pokemon);
		free(t->name);
		free(t->fullDisplayName);
		free(t);
	}
	uprPtrListFree(l);
}

// ---------------------------------------------------------------- static Pokemon

static void _spSetPokemon(struct UprGen3* g, const struct UprStaticPokemon* sp, const struct UprPokemon* pk) {
	int32_t value = g->pokedexToInternal[pk->number];
	for (size_t i = 0; i < sp->nSpecies; ++i) uprWriteWord(&g->rom, sp->species[i], value);
}

static void _spSetLevel(struct UprGen3* g, const struct UprStaticPokemon* sp, int32_t level, size_t i) {
	if (sp->nLevel > i) g->rom.data[sp->level[i]] = (uint8_t) level;
}

// Gen3RomHandler.setStaticPokemon (the obedience patches are applied by the caller, which owns that flag)
bool uprGen3SetStaticPokemon(struct UprGen3* g, const struct UprPtrList* statics) {
	size_t roamerSize = g->entry.romType == UPR_ROMTYPE_EM ? 0 : g->entry.nRoaming;
	size_t hardcoded = (uprEntryTweak(&g->entry, "StaticFirstBattleTweak") || uprEntryTweak(&g->entry, "GhostMarowakTweak")) ? 1 : 0;
	if (statics->n != g->entry.nStatic + hardcoded + roamerSize) return false;
	for (size_t i = 0; i < g->entry.nStatic; ++i) {
		const struct UprStaticEncounter* se = statics->v[i];
		_spSetPokemon(g, &g->entry.staticPokemon[i], se->pkmn);
		_spSetLevel(g, &g->entry.staticPokemon[i], se->level, 0);
	}
	if (uprEntryTweak(&g->entry, "StaticFirstBattleTweak")) {
		const struct UprStaticEncounter* se = statics->v[uprEntryValue(&g->entry, "StaticFirstBattleOffset")];
		uprWriteWord(&g->rom, uprEntryValue(&g->entry, "StaticFirstBattleSpeciesOffset"), g->pokedexToInternal[se->pkmn->number]);
		g->rom.data[uprEntryValue(&g->entry, "StaticFirstBattleLevelOffset")] = (uint8_t) se->level;
	} else if (uprEntryTweak(&g->entry, "GhostMarowakTweak")) {
		const struct UprStaticEncounter* se = statics->v[uprEntryValue(&g->entry, "GhostMarowakOffset")];
		size_t n;
		const int32_t* so = uprEntryArray(&g->entry, "GhostMarowakSpeciesOffsets", &n);
		for (size_t i = 0; so && i < n; ++i) uprWriteWord(&g->rom, so[i], g->pokedexToInternal[se->pkmn->number]);
		const int32_t* lo = uprEntryArray(&g->entry, "GhostMarowakLevelOffsets", &n);
		for (size_t i = 0; lo && i < n; ++i) g->rom.data[lo[i]] = (uint8_t) se->level;
		int32_t genderOffset = uprEntryValue(&g->entry, "GhostMarowakGenderOffset");
		if (se->pkmn->genderRatio == 0 || se->pkmn->genderRatio == 0xFF) g->rom.data[genderOffset] = (uint8_t) se->pkmn->genderRatio;
	}
	// setRoamers
	if (g->entry.romType == UPR_ROMTYPE_RUBY || g->entry.romType == UPR_ROMTYPE_SAPP) {
		const struct UprStaticEncounter* se = statics->v[statics->n - 1];
		const struct UprStaticPokemon* roamer = &g->entry.roamingPokemon[0];
		_spSetPokemon(g, roamer, se->pkmn);
		for (size_t j = 0; j < roamer->nLevel; ++j) _spSetLevel(g, roamer, se->level, j);
	} else if (g->entry.romType == UPR_ROMTYPE_FRLG && uprEntryTweak(&g->entry, "RoamingPokemonTweak")) {
		for (size_t i = 0; i < g->entry.nRoaming; ++i) {
			const struct UprStaticEncounter* se = statics->v[statics->n - 3 + i];
			const struct UprStaticPokemon* roamer = &g->entry.roamingPokemon[i];
			_spSetPokemon(g, roamer, se->pkmn);
			for (size_t j = 0; j < roamer->nLevel; ++j) _spSetLevel(g, roamer, se->level, j);
		}
	} else if (g->entry.romType == UPR_ROMTYPE_EM) {
		size_t n;
		const int32_t* southern = uprEntryArray(&g->entry, "StaticSouthernIslandOffsets", &n);
		for (size_t i = 0; i < g->entry.nRoaming; ++i) {
			const struct UprStaticEncounter* island = statics->v[southern[i]];
			const struct UprStaticEncounter* se = island->linkedEncounters.v[0];
			const struct UprStaticPokemon* roamer = &g->entry.roamingPokemon[i];
			_spSetPokemon(g, roamer, se->pkmn);
			for (size_t j = 0; j < roamer->nLevel; ++j) _spSetLevel(g, roamer, se->level, j);
		}
	}
	return true;
}

static void _staticFree(struct UprStaticEncounter* se) {
	for (size_t i = 0; i < se->linkedEncounters.n; ++i) _staticFree(se->linkedEncounters.v[i]);
	uprPtrListFree(&se->linkedEncounters);
	uprPtrListFree(&se->restrictedList);
	free(se);
}

void uprGen3FreeStatics(struct UprPtrList* l) {
	for (size_t i = 0; i < l->n; ++i) _staticFree(l->v[i]);
	uprPtrListFree(l);
}

// ---------------------------------------------------------------- wild encounters

static void _writeWildArea(struct UprGen3* g, int32_t offset, int numEntries, const struct UprEncounterSet* es) {
	int32_t data = uprReadPointer(&g->rom, offset + 4);
	for (int i = 0; i < numEntries; ++i) {
		const struct UprEncounter* e = es->encounters.v[i];
		uprWriteWord(&g->rom, data + i * 4, e->level | (e->maxLevel << 8));
		uprWriteWord(&g->rom, data + i * 4 + 2, g->pokedexToInternal[e->pokemon->number]);
	}
}

static bool _seenHas(const struct UprIntList* l, int32_t v) {
	for (size_t i = 0; i < l->n; ++i) if (l->v[i] == v) return true;
	return false;
}

// Gen3RomHandler.setEncounters (useTimeOfDay is unused in Gen 3)
void uprGen3SetEncounters(struct UprGen3* g, const struct UprPtrList* sets) {
	int32_t offs = uprEntryValue(&g->entry, "WildPokemon");
	size_t next = 0;
	struct UprIntList seen = { 0 };
	const uint8_t* rom = g->rom.data;
	for (;;) {
		if (rom[offs] == 0xFF && rom[offs + 1] == 0xFF) break;
		int32_t ptrs[4] = { uprReadPointer(&g->rom, offs + 4), uprReadPointer(&g->rom, offs + 8), uprReadPointer(&g->rom, offs + 12),
			                uprReadPointer(&g->rom, offs + 16) };
		const int slots[4] = { C3(grassSlots), C3(surfingSlots), C3(rockSmashSlots), C3(fishingSlots) };
		for (int k = 0; k < 4; ++k) {
			int32_t p = ptrs[k];
			if (p >= 0 && (size_t) p < g->rom.size && rom[p] != 0 && !_seenHas(&seen, uprReadPointer(&g->rom, p + 4))) {
				_writeWildArea(g, p, slots[k], sets->v[next++]);
				uprIntListAdd(&seen, uprReadPointer(&g->rom, p + 4));
			}
		}
		offs += 20;
	}
	uprIntListFree(&seen);
}

void uprGen3FreeEncounters(struct UprPtrList* l) {
	for (size_t i = 0; i < l->n; ++i) {
		struct UprEncounterSet* es = l->v[i];
		for (size_t k = 0; k < es->encounters.n; ++k) free(es->encounters.v[k]);
		uprPtrListFree(&es->encounters);
		uprPtrListFree(&es->bannedPokemon);
		free(es->displayName);
		free(es);
	}
	uprPtrListFree(l);
}

// ---------------------------------------------------------------- in-game trades

void uprGen3SetIngameTrades(struct UprGen3* g, const struct UprPtrList* trades) {
	int32_t tableOffset = uprEntryValue(&g->entry, "TradeTableOffset");
	int32_t tableSize = uprEntryValue(&g->entry, "TradeTableSize");
	size_t nUnused = 0;
	const int32_t* unused = uprEntryArray(&g->entry, "TradesUnused", &nUnused);
	size_t unusedOffset = 0, tradeOffset = 0;
	for (int32_t entry = 0; entry < tableSize; ++entry) {
		if (unused && unusedOffset < nUnused && unused[unusedOffset] == entry) {
			++unusedOffset;
			continue;
		}
		const struct UprIngameTrade* t = trades->v[tradeOffset++];
		int32_t o = tableOffset + entry * 60;
		uprWriteFixedLengthString(&g->text, &g->rom, t->nickname, o, 12);
		uprWriteWord(&g->rom, o + 12, g->pokedexToInternal[t->givenPokemon->number]);
		for (int i = 0; i < 6; ++i) g->rom.data[o + 14 + i] = (uint8_t) t->ivs[i];
		uprWriteWord(&g->rom, o + 24, t->otId);
		uprWriteWord(&g->rom, o + 40, t->item);
		uprWriteFixedLengthString(&g->text, &g->rom, t->otName, o + 43, 11);
		uprWriteWord(&g->rom, o + 56, g->pokedexToInternal[t->requestedPokemon->number]);
	}
}

void uprGen3FreeIngameTrades(struct UprPtrList* l) {
	for (size_t i = 0; i < l->n; ++i) {
		struct UprIngameTrade* t = l->v[i];
		free(t->nickname);
		free(t->otName);
		free(t);
	}
	uprPtrListFree(l);
}

// ---------------------------------------------------------------- field items (Gen3Constants.allowedItems: the static table)

static bool _staticAllowed(int32_t item) {
	return item >= 0 && item < UPR_Gen3Constants_allowedItems_tms_LEN && UPR_Gen3Constants_allowedItems_items[item];
}

static bool _staticTM(int32_t item) {
	return item >= 0 && item < UPR_Gen3Constants_allowedItems_tms_LEN && UPR_Gen3Constants_allowedItems_tms[item];
}

void uprGen3SetRegularFieldItems(struct UprGen3* g, const struct UprIntList* items) {
	if (!g->mapLoadingDone) {
		uprGen3PreprocessMaps(g);
		g->mapLoadingDone = true;
	}
	size_t next = 0;
	for (size_t i = 0; i < g->itemOffs.n; ++i) {
		int32_t offset = g->itemOffs.v[i];
		int32_t here = uprReadWord(&g->rom, offset);
		if (_staticAllowed(here) && !_staticTM(here)) uprWriteWord(&g->rom, offset, items->v[next++]);
	}
}

void uprGen3SetFieldTMs(struct UprGen3* g, const struct UprIntList* tms) {
	if (!g->mapLoadingDone) {
		uprGen3PreprocessMaps(g);
		g->mapLoadingDone = true;
	}
	size_t next = 0;
	int32_t given[512] = { 0 };
	for (size_t i = 0; i < g->itemOffs.n; ++i) {
		int32_t offset = g->itemOffs.v[i];
		int32_t here = uprReadWord(&g->rom, offset);
		if (!_staticTM(here)) continue;
		if (given[here] != 0) {
			g->rom.data[offset] = (uint8_t) given[here]; // the Java writes only the low byte here
		} else {
			int32_t tm = tms->v[next++] + C3(tmItemOffset) - 1;
			given[here] = tm;
			uprWriteWord(&g->rom, offset, tm);
		}
	}
}
