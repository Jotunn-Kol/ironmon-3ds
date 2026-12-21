/* ironmon-3ds: randomizer port, stage b: Gen 3 ROM basics. See upr-gen3-base.h.
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds.
 * This program is free software: you can redistribute it and/or modify it under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. This program is distributed WITHOUT ANY WARRANTY; see <https://www.gnu.org/licenses/>.
 */
#include "upr-alloc.h" // first: tracked allocations (see upr-alloc.h)
#include "upr-gen3-base.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------- helpers

static void* _grow(void* p, size_t* cap, size_t need, size_t elem) {
	if (need <= *cap) {
		return p;
	}
	size_t c = *cap ? *cap * 2 : 8;
	while (c < need) {
		c *= 2;
	}
	p = realloc(p, c * elem);
	if (!p) {
		abort();
	}
	*cap = c;
	return p;
}

static char* _strndup(const char* s, size_t n) {
	char* r = malloc(n + 1);
	if (!r) {
		abort();
	}
	memcpy(r, s, n);
	r[n] = '\0';
	return r;
}

static char* _strdup(const char* s) {
	return _strndup(s, strlen(s));
}

void uprIntListAdd(struct UprIntList* l, int32_t v) {
	l->v = _grow(l->v, &l->cap, l->n + 1, sizeof(*l->v));
	l->v[l->n++] = v;
}

void uprIntListFree(struct UprIntList* l) {
	free(l->v);
	l->v = NULL;
	l->n = l->cap = 0;
}

// Java String.trim(): strips chars <= ' ' at both ends. Works on [*s, *s + *n).
static void _trim(const char** s, size_t* n) {
	while (*n && (unsigned char) (*s)[0] <= ' ') {
		++*s;
		--*n;
	}
	while (*n && (unsigned char) (*s)[*n - 1] <= ' ') {
		--*n;
	}
}

static bool _startsWith(const char* s, size_t n, const char* prefix) {
	size_t p = strlen(prefix);
	return n >= p && !memcmp(s, prefix, p);
}

static bool _endsWith(const char* s, size_t n, const char* suffix) {
	size_t p = strlen(suffix);
	return n >= p && !memcmp(s + n - p, suffix, p);
}

static bool _equalsIgnoreCase(const char* a, size_t n, const char* b) {
	if (strlen(b) != n) {
		return false;
	}
	for (size_t i = 0; i < n; ++i) {
		if (tolower((unsigned char) a[i]) != tolower((unsigned char) b[i])) {
			return false;
		}
	}
	return true;
}

// Java Integer.parseInt / Long.parseLong: optional sign, digits in radix, must fit. ok = false on error.
static int64_t _parseJava(const char* s, size_t n, int radix, int64_t min, int64_t max, bool* ok) {
	*ok = false;
	if (!n) {
		return 0;
	}
	bool neg = false;
	size_t i = 0;
	if (s[0] == '-' || s[0] == '+') {
		neg = s[0] == '-';
		i = 1;
		if (n == 1) {
			return 0;
		}
	}
	// accumulate negatively like the JDK so MIN_VALUE parses
	int64_t result = 0;
	for (; i < n; ++i) {
		int c = (unsigned char) s[i], d;
		if (c >= '0' && c <= '9') {
			d = c - '0';
		} else if (c >= 'a' && c <= 'z') {
			d = c - 'a' + 10;
		} else if (c >= 'A' && c <= 'Z') {
			d = c - 'A' + 10;
		} else {
			return 0;
		}
		if (d >= radix) {
			return 0;
		}
		if (result < (min + d) / radix) { // result * radix - d < min
			return 0;
		}
		result = result * radix - d;
		if (result < min) {
			return 0;
		}
	}
	if (!neg) {
		if (result < -max) {
			return 0;
		}
		result = -result;
	}
	*ok = true;
	return result;
}

static void (*configLog)(const char*) = NULL;

static void _logf(const char* fmt, const char* a, const char* b) {
	if (!configLog) {
		return;
	}
	char line[512];
	snprintf(line, sizeof(line), fmt, a, b);
	configLog(line);
}

// parseRIInt / parseRILong
static int64_t _parseRI(const char* s, size_t n, bool isLong) {
	_trim(&s, &n);
	char buf[64];
	if (n >= sizeof(buf)) {
		n = sizeof(buf) - 1;
	}
	for (size_t i = 0; i < n; ++i) {
		buf[i] = (char) tolower((unsigned char) s[i]);
	}
	buf[n] = '\0';
	const char* p = buf;
	int radix = 10;
	if (_startsWith(p, n, "0x") || _startsWith(p, n, "&h")) {
		radix = 16;
		p += 2;
		n -= 2;
	}
	bool ok;
	int64_t v = isLong ? _parseJava(p, n, radix, INT64_MIN, INT64_MAX, &ok)
	                   : _parseJava(p, n, radix, INT32_MIN, INT32_MAX, &ok);
	if (!ok) {
		char r[8];
		snprintf(r, sizeof(r), "%d", radix);
		_logf("invalid base %snumber %s", r, p);
		return 0;
	}
	return v;
}

static int32_t _parseRIInt(const char* s, size_t n) {
	return (int32_t) _parseRI(s, n, false);
}

// Java String.split(sep) with limit 0 (trailing empty strings removed) or a positive limit. Returns piece count;
// pieces point into s.
struct _Piece {
	const char* s;
	size_t n;
};
static size_t _split(const char* s, size_t n, char sep, int limit, struct _Piece* out, size_t maxOut) {
	size_t count = 0, start = 0;
	for (size_t i = 0; i <= n; ++i) {
		bool atSep = i < n && s[i] == sep && (limit <= 0 || (int) count < limit - 1);
		if (i == n || atSep) {
			if (count < maxOut) {
				out[count].s = s + start;
				out[count].n = i - start;
			}
			++count;
			start = i + 1;
		}
	}
	if (count > maxOut) {
		count = maxOut;
	}
	if (limit == 0) {
		while (count > 0 && out[count - 1].n == 0) {
			--count;
		}
		if (count == 0 && n == 0) {
			out[0].s = s; // "".split(",") is [""]
			out[0].n = 0;
			count = 1;
		}
	}
	return count;
}

// ---------------------------------------------------------------- maps

static struct UprMapEntry* _mapFind(const struct UprMap* m, const char* key, size_t keyLen) {
	for (size_t i = 0; i < m->n; ++i) {
		if (strlen(m->e[i].key) == keyLen && !memcmp(m->e[i].key, key, keyLen)) {
			return &m->e[i];
		}
	}
	return NULL;
}

static struct UprMapEntry* _mapPut(struct UprMap* m, const char* key, size_t keyLen) {
	struct UprMapEntry* e = _mapFind(m, key, keyLen);
	if (e) {
		free(e->string);
		free(e->array);
		e->string = NULL;
		e->array = NULL;
		e->arrayLen = 0;
		e->value = 0;
		return e;
	}
	m->e = _grow(m->e, &m->cap, m->n + 1, sizeof(*m->e));
	e = &m->e[m->n++];
	memset(e, 0, sizeof(*e));
	e->key = _strndup(key, keyLen);
	return e;
}

static void _mapPutAll(struct UprMap* dst, const struct UprMap* src) {
	for (size_t i = 0; i < src->n; ++i) {
		const struct UprMapEntry* s = &src->e[i];
		struct UprMapEntry* d = _mapPut(dst, s->key, strlen(s->key));
		d->value = s->value;
		d->string = s->string ? _strdup(s->string) : NULL;
		if (s->array || s->arrayLen) {
			d->array = malloc(sizeof(int32_t) * (s->arrayLen ? s->arrayLen : 1));
			memcpy(d->array, s->array, sizeof(int32_t) * s->arrayLen);
			d->arrayLen = s->arrayLen;
		}
	}
}

static void _mapFree(struct UprMap* m) {
	for (size_t i = 0; i < m->n; ++i) {
		free(m->e[i].key);
		free(m->e[i].string);
		free(m->e[i].array);
	}
	free(m->e);
	memset(m, 0, sizeof(*m));
}

int32_t uprEntryValue(struct UprRomEntry* re, const char* key) {
	struct UprMapEntry* e = _mapFind(&re->entries, key, strlen(key));
	if (!e) {
		e = _mapPut(&re->entries, key, strlen(key));
		e->value = 0;
	}
	return e->value;
}

void uprEntryPut(struct UprRomEntry* re, const char* key, int32_t value) {
	_mapPut(&re->entries, key, strlen(key))->value = value;
}

const char* uprEntryString(struct UprRomEntry* re, const char* key) {
	struct UprMapEntry* e = _mapFind(&re->strings, key, strlen(key));
	if (!e) {
		e = _mapPut(&re->strings, key, strlen(key));
		e->string = _strdup("");
	}
	return e->string;
}

const int32_t* uprEntryArray(const struct UprRomEntry* re, const char* key, size_t* len) {
	struct UprMapEntry* e = _mapFind(&re->arrayEntries, key, strlen(key));
	if (!e) {
		*len = 0;
		return NULL;
	}
	*len = e->arrayLen;
	return e->array ? e->array : (const int32_t*) "";
}

const char* uprEntryTweak(const struct UprRomEntry* re, const char* key) {
	struct UprMapEntry* e = _mapFind(&re->codeTweaks, key, strlen(key));
	return e ? e->string : NULL;
}

// ---------------------------------------------------------------- gen3_offsets.ini

static int32_t* _parseIntArray(const char* s, size_t n, size_t* outLen) {
	struct _Piece pieces[512];
	size_t count = _split(s, n, ',', 0, pieces, 512);
	int32_t* v = malloc(sizeof(int32_t) * (count ? count : 1));
	for (size_t i = 0; i < count; ++i) {
		v[i] = _parseRIInt(pieces[i].s, pieces[i].n);
	}
	*outLen = count;
	return v;
}

// parseStaticPokemon: regex "[A-z]+=\[(0x[0-9a-fA-F]+,?\s?)+]" applied with repeated find().
static bool _isAz(char c) {
	return c >= 'A' && c <= 'z';
}
static bool _isHex(char c) {
	return isxdigit((unsigned char) c) != 0;
}
static bool _isJavaSpace(char c) {
	return c == ' ' || c == '\t' || c == '\n' || c == '\x0B' || c == '\f' || c == '\r';
}

static size_t _matchStaticAt(const char* s, size_t n, size_t i) {
	size_t p = i;
	while (p < n && _isAz(s[p])) {
		++p;
	}
	if (p == i || p >= n || s[p] != '=') {
		return 0;
	}
	++p;
	if (p >= n || s[p] != '[') {
		return 0;
	}
	++p;
	int items = 0;
	while (p + 1 < n && s[p] == '0' && s[p + 1] == 'x') {
		size_t q = p + 2;
		while (q < n && _isHex(s[q])) {
			++q;
		}
		if (q == p + 2) {
			break;
		}
		p = q;
		if (p < n && s[p] == ',') {
			++p;
		}
		if (p < n && _isJavaSpace(s[p])) {
			++p;
		}
		++items;
	}
	if (!items || p >= n || s[p] != ']') {
		return 0;
	}
	return p + 1 - i; // match length
}

static struct UprStaticPokemon _parseStaticPokemon(const char* s, size_t n) {
	struct UprStaticPokemon sp = { 0 };
	size_t i = 0;
	while (i < n) {
		size_t len = _matchStaticAt(s, n, i);
		if (!len) {
			++i;
			continue;
		}
		const char* g = s + i;
		const char* eq = memchr(g, '=', len);
		size_t nameLen = (size_t) (eq - g);
		const char* inner = eq + 2;                 // after "=["
		size_t innerLen = (size_t) (g + len - 1 - inner); // up to before ']'
		size_t count;
		int32_t* offs = _parseIntArray(inner, innerLen, &count);
		if (nameLen == 7 && !memcmp(g, "Species", 7)) {
			free(sp.species);
			sp.species = offs;
			sp.nSpecies = count;
		} else if (nameLen == 5 && !memcmp(g, "Level", 5)) {
			free(sp.level);
			sp.level = offs;
			sp.nLevel = count;
		} else {
			free(offs);
		}
		i += len;
	}
	return sp;
}

static struct UprStaticPokemon _copyStatic(const struct UprStaticPokemon* s) {
	struct UprStaticPokemon d = { 0 };
	d.nSpecies = s->nSpecies;
	d.nLevel = s->nLevel;
	d.species = malloc(sizeof(int32_t) * (s->nSpecies ? s->nSpecies : 1));
	d.level = malloc(sizeof(int32_t) * (s->nLevel ? s->nLevel : 1));
	memcpy(d.species, s->species, sizeof(int32_t) * s->nSpecies);
	memcpy(d.level, s->level, sizeof(int32_t) * s->nLevel);
	return d;
}

static void _addStatic(struct UprStaticPokemon** list, size_t* n, size_t* cap, struct UprStaticPokemon sp) {
	*list = _grow(*list, cap, *n + 1, sizeof(**list));
	(*list)[(*n)++] = sp;
}

static void _addTmmt(struct UprRomEntry* re, const char* v, size_t n, bool isMoveTutor) {
	if (!(_startsWith(v, n, "[") && _endsWith(v, n, "]"))) {
		return;
	}
	struct _Piece parts[6];
	size_t count = _split(v + 1, n - 2, ',', 6, parts, 6);
	if (count < 6) {
		return; // the Java would throw here
	}
	struct UprTmmtText t = { 0 };
	t.number = _parseRIInt(parts[0].s, parts[0].n);
	t.mapBank = _parseRIInt(parts[1].s, parts[1].n);
	t.mapNumber = _parseRIInt(parts[2].s, parts[2].n);
	t.personNum = _parseRIInt(parts[3].s, parts[3].n);
	t.offsetInScript = _parseRIInt(parts[4].s, parts[4].n);
	t.text = _strndup(parts[5].s, parts[5].n);
	t.isMoveTutor = isMoveTutor;
	re->tmmt = _grow(re->tmmt, &re->capTmmt, re->nTmmt + 1, sizeof(*re->tmmt));
	re->tmmt[re->nTmmt++] = t;
}

static void _initEntry(struct UprRomEntry* re) {
	memset(re, 0, sizeof(*re));
	re->expectedCRC32 = -1;
}

void uprParseGen3Offsets(const char* text, struct UprRomEntryList* out, void (*log)(const char*)) {
	configLog = log;
	memset(out, 0, sizeof(*out));
	struct UprRomEntry* current = NULL;
	const char* p = text;
	while (*p) {
		// Scanner.nextLine: up to \r\n, \n or \r
		size_t lineLen = strcspn(p, "\r\n");
		const char* q = p;
		size_t n = lineLen;
		p += lineLen;
		if (*p == '\r' && p[1] == '\n') {
			p += 2;
		} else if (*p) {
			++p;
		}
		_trim(&q, &n);
		const char* comment = NULL;
		for (size_t i = 0; i + 1 < n; ++i) {
			if (q[i] == '/' && q[i + 1] == '/') {
				comment = q + i;
				break;
			}
		}
		if (comment) {
			n = (size_t) (comment - q);
			_trim(&q, &n);
		}
		if (!n) {
			continue;
		}
		if (q[0] == '[' && q[n - 1] == ']') {
			out->e = _grow(out->e, &out->cap, out->n + 1, sizeof(*out->e));
			current = &out->e[out->n++];
			_initEntry(current);
			current->name = _strndup(q + 1, n >= 2 ? n - 2 : 0);
			continue;
		}
		struct _Piece r[2];
		size_t parts = _split(q, n, '=', 2, r, 2);
		if (parts == 1) {
			char line[256];
			snprintf(line, sizeof(line), "%.*s", (int) n, q);
			_logf("invalid entry %s%s", line, "");
			continue;
		}
		if (!current) {
			continue; // the Java would throw (no [section] yet)
		}
		const char* k = r[0].s;
		size_t kn = r[0].n;
		const char* v = r[1].s;
		size_t vn = r[1].n;
		_trim(&v, &vn);
#define KEY_IS(lit) (kn == sizeof(lit) - 1 && !memcmp(k, lit, kn))
		if (KEY_IS("StaticPokemon{}")) {
			_addStatic(&current->staticPokemon, &current->nStatic, &current->capStatic, _parseStaticPokemon(v, vn));
		} else if (KEY_IS("RoamingPokemon{}")) {
			_addStatic(&current->roamingPokemon, &current->nRoaming, &current->capRoaming, _parseStaticPokemon(v, vn));
		} else if (KEY_IS("TMText[]")) {
			_addTmmt(current, v, vn, false);
		} else if (KEY_IS("MoveTutorText[]")) {
			_addTmmt(current, v, vn, true);
		} else if (KEY_IS("Game")) {
			free(current->romCode);
			current->romCode = _strndup(v, vn);
		} else if (KEY_IS("Version")) {
			current->version = _parseRIInt(v, vn);
		} else if (KEY_IS("Type")) {
			if (_equalsIgnoreCase(v, vn, "Ruby")) {
				current->romType = UPR_ROMTYPE_RUBY;
			} else if (_equalsIgnoreCase(v, vn, "Sapp")) {
				current->romType = UPR_ROMTYPE_SAPP;
			} else if (_equalsIgnoreCase(v, vn, "Em")) {
				current->romType = UPR_ROMTYPE_EM;
			} else if (_equalsIgnoreCase(v, vn, "FRLG")) {
				current->romType = UPR_ROMTYPE_FRLG;
			} else {
				char t[64];
				snprintf(t, sizeof(t), "%.*s", (int) vn, v);
				_logf("unrecognised rom type: %s%s", t, "");
			}
		} else if (KEY_IS("TableFile")) {
			free(current->tableFile);
			current->tableFile = _strndup(v, vn);
		} else if (KEY_IS("CopyStaticPokemon")) {
			current->copyStaticPokemon = _parseRIInt(v, vn) > 0;
		} else if (KEY_IS("CRC32")) {
			char hex[64];
			snprintf(hex, sizeof(hex), "0x%.*s", (int) vn, v);
			current->expectedCRC32 = _parseRI(hex, strlen(hex), true);
		} else if (_endsWith(k, kn, "Tweak")) {
			_mapPut(&current->codeTweaks, k, kn)->string = _strndup(v, vn);
		} else if (KEY_IS("CopyFrom")) {
			for (size_t i = 0; i < out->n; ++i) {
				struct UprRomEntry* other = &out->e[i];
				if (!_equalsIgnoreCase(v, vn, other->name)) {
					continue;
				}
				// note: other may be current itself only if a section copies from itself
				struct UprRomEntry copy;
				uprRomEntryCopy(&copy, other); // snapshot: other's lists may alias current's when other == current
				_mapPutAll(&current->arrayEntries, &copy.arrayEntries);
				_mapPutAll(&current->entries, &copy.entries);
				_mapPutAll(&current->strings, &copy.strings);
				bool cTT = uprEntryValue(current, "CopyTMText") == 1;
				if (current->copyStaticPokemon) {
					for (size_t j = 0; j < copy.nStatic; ++j) {
						_addStatic(&current->staticPokemon, &current->nStatic, &current->capStatic, _copyStatic(&copy.staticPokemon[j]));
					}
					for (size_t j = 0; j < copy.nRoaming; ++j) {
						_addStatic(&current->roamingPokemon, &current->nRoaming, &current->capRoaming, _copyStatic(&copy.roamingPokemon[j]));
					}
					uprEntryPut(current, "StaticPokemonSupport", 1);
				} else {
					uprEntryPut(current, "StaticPokemonSupport", 0);
				}
				if (cTT) {
					for (size_t j = 0; j < copy.nTmmt; ++j) {
						struct UprTmmtText t = copy.tmmt[j];
						t.text = _strdup(t.text);
						current->tmmt = _grow(current->tmmt, &current->capTmmt, current->nTmmt + 1, sizeof(*current->tmmt));
						current->tmmt[current->nTmmt++] = t;
					}
				}
				free(current->tableFile);
				current->tableFile = copy.tableFile ? _strdup(copy.tableFile) : NULL;
				uprRomEntryFree(&copy);
			}
		} else if (_endsWith(k, kn, "Locator") || _endsWith(k, kn, "Prefix")) {
			_mapPut(&current->strings, k, kn)->string = _strndup(v, vn);
		} else if (_startsWith(v, vn, "[") && _endsWith(v, vn, "]")) {
			struct _Piece pieces[512];
			size_t count = _split(v + 1, vn - 2, ',', 0, pieces, 512);
			struct UprMapEntry* e = _mapPut(&current->arrayEntries, k, kn);
			const char* t0 = count == 1 ? pieces[0].s : NULL;
			size_t t0n = count == 1 ? pieces[0].n : 0;
			if (count == 1) {
				_trim(&t0, &t0n);
			}
			if (count == 1 && t0n == 0) {
				e->array = malloc(sizeof(int32_t));
				e->arrayLen = 0;
			} else {
				e->array = malloc(sizeof(int32_t) * (count ? count : 1));
				for (size_t i = 0; i < count; ++i) {
					e->array[i] = _parseRIInt(pieces[i].s, pieces[i].n);
				}
				e->arrayLen = count;
			}
		} else {
			_mapPut(&current->entries, k, kn)->value = _parseRIInt(v, vn);
		}
#undef KEY_IS
	}
}

void uprRomEntryCopy(struct UprRomEntry* dst, const struct UprRomEntry* src) {
	_initEntry(dst);
	dst->name = src->name ? _strdup(src->name) : NULL;
	dst->romCode = src->romCode ? _strdup(src->romCode) : NULL;
	dst->tableFile = src->tableFile ? _strdup(src->tableFile) : NULL;
	dst->version = src->version;
	dst->romType = src->romType;
	dst->copyStaticPokemon = src->copyStaticPokemon;
	_mapPutAll(&dst->entries, &src->entries);
	_mapPutAll(&dst->arrayEntries, &src->arrayEntries);
	_mapPutAll(&dst->strings, &src->strings);
	_mapPutAll(&dst->codeTweaks, &src->codeTweaks);
	for (size_t i = 0; i < src->nStatic; ++i) {
		_addStatic(&dst->staticPokemon, &dst->nStatic, &dst->capStatic, _copyStatic(&src->staticPokemon[i]));
	}
	for (size_t i = 0; i < src->nRoaming; ++i) {
		_addStatic(&dst->roamingPokemon, &dst->nRoaming, &dst->capRoaming, _copyStatic(&src->roamingPokemon[i]));
	}
	for (size_t i = 0; i < src->nTmmt; ++i) {
		struct UprTmmtText t = src->tmmt[i];
		t.text = _strdup(t.text);
		dst->tmmt = _grow(dst->tmmt, &dst->capTmmt, dst->nTmmt + 1, sizeof(*dst->tmmt));
		dst->tmmt[dst->nTmmt++] = t;
	}
	dst->expectedCRC32 = src->expectedCRC32;
}

void uprRomEntryFree(struct UprRomEntry* re) {
	free(re->name);
	free(re->romCode);
	free(re->tableFile);
	_mapFree(&re->entries);
	_mapFree(&re->arrayEntries);
	_mapFree(&re->strings);
	_mapFree(&re->codeTweaks);
	for (size_t i = 0; i < re->nStatic; ++i) {
		free(re->staticPokemon[i].species);
		free(re->staticPokemon[i].level);
	}
	for (size_t i = 0; i < re->nRoaming; ++i) {
		free(re->roamingPokemon[i].species);
		free(re->roamingPokemon[i].level);
	}
	free(re->staticPokemon);
	free(re->roamingPokemon);
	for (size_t i = 0; i < re->nTmmt; ++i) {
		free(re->tmmt[i].text);
	}
	free(re->tmmt);
	_initEntry(re);
}

void uprRomEntryListFree(struct UprRomEntryList* l) {
	for (size_t i = 0; i < l->n; ++i) {
		uprRomEntryFree(&l->e[i]);
	}
	free(l->e);
	memset(l, 0, sizeof(*l));
}

// ---------------------------------------------------------------- ROM bytes

int32_t uprReadLong(const struct UprRom* r, int32_t o) {
	const uint8_t* b = r->data + o;
	return (int32_t) ((uint32_t) b[0] | ((uint32_t) b[1] << 8) | ((uint32_t) b[2] << 16) | ((uint32_t) b[3] << 24));
}

int32_t uprReadPointer(const struct UprRom* r, int32_t o) {
	return (int32_t) ((uint32_t) uprReadLong(r, o) - 0x8000000u);
}

void uprWriteLong(struct UprRom* r, int32_t o, int32_t value) {
	uint32_t v = (uint32_t) value;
	r->data[o] = v & 0xFF;
	r->data[o + 1] = (v >> 8) & 0xFF;
	r->data[o + 2] = (v >> 16) & 0xFF;
	r->data[o + 3] = (v >> 24) & 0xFF;
}

void uprWritePointer(struct UprRom* r, int32_t o, int32_t pointer) {
	uprWriteLong(r, o, (int32_t) ((uint32_t) pointer + 0x8000000u));
}

int32_t uprReadWord(const struct UprRom* r, int32_t o) {
	return r->data[o] | (r->data[o + 1] << 8);
}

void uprWriteWord(struct UprRom* r, int32_t o, int32_t value) {
	r->data[o] = value & 0xFF;
	r->data[o + 1] = (value >> 8) & 0xFF;
}

// RomFunctions.buildKMPSearchTable + search, line by line.
// RomFunctions.search(haystack, begin, end, needle): the Java runs KMP and, after a match, continues right after it
// (non-overlapping, leftmost first). This finds the same matches with memchr + memcmp, which is much faster on a
// 16 MB ROM; test/test-search.c checks it against the Java's KMP loop on random inputs.
void uprSearch(const uint8_t* haystack, int32_t begin, int32_t end, const uint8_t* needle, int32_t needleSize,
               struct UprIntList* out) {
	if (needleSize < 2) {
		return; // the Java table builder throws for a 1-byte needle
	}
	int32_t pos = begin;
	int32_t last = end - needleSize; // last start whose match ends inside [begin, end)
	while (pos <= last) {
		const uint8_t* p = memchr(haystack + pos, needle[0], (size_t) (last - pos + 1));
		if (!p) break;
		int32_t at = (int32_t) (p - haystack);
		if (!memcmp(p + 1, needle + 1, (size_t) needleSize - 1)) {
			uprIntListAdd(out, at);
			pos = at + needleSize;
		} else {
			pos = at + 1;
		}
	}
}

static int _hexNibble(char c) {
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

static uint8_t* _parseHex(const char* hex, int32_t* len) {
	size_t n = strlen(hex);
	if (n % 2) {
		return NULL;
	}
	uint8_t* b = malloc(n / 2 + 1);
	for (size_t i = 0; i < n / 2; ++i) {
		b[i] = (uint8_t) (_hexNibble(hex[i * 2]) * 16 + _hexNibble(hex[i * 2 + 1]));
	}
	*len = (int32_t) (n / 2);
	return b;
}

// RomFunctions.searchForFirst (same KMP variant as search, first match only)
// RomFunctions.searchForFirst(haystack, begin, needle): the first KMP match at or after begin. The free-space finder
// only ever searches for a run of one repeated byte, so the run case is a memchr scan (same leftmost result, much
// faster); any other needle keeps the Java's KMP loop. test/test-search.c checks both against the original.
static int32_t _searchForFirst(const uint8_t* haystack, int32_t docSize, int32_t begin, const uint8_t* needle, int32_t needleSize) {
	if (needleSize < 2) {
		return -1;
	}
	bool uniform = true;
	for (int32_t k = 1; k < needleSize; ++k) {
		if (needle[k] != needle[0]) {
			uniform = false;
			break;
		}
	}
	if (uniform) {
		int32_t i = begin;
		while (i + needleSize <= docSize) {
			const uint8_t* p = memchr(haystack + i, needle[0], (size_t) (docSize - needleSize - i + 1));
			if (!p) return -1;
			int32_t at = (int32_t) (p - haystack), j = at;
			while (j < docSize && j - at < needleSize && haystack[j] == needle[0]) ++j;
			if (j - at == needleSize) return at;
			i = j; // haystack[j] breaks the run (or the document ended)
		}
		return -1;
	}
	int32_t* table = malloc(sizeof(int32_t) * (size_t) needleSize);
	int32_t pos = 2, j = 0;
	table[0] = -1;
	table[1] = 0;
	while (pos < needleSize) {
		if (needle[pos - 1] == needle[j]) {
			table[pos] = j + 1;
			++pos;
			++j;
		} else if (j > 0) {
			j = table[j];
		} else {
			table[pos] = 0;
			++pos;
		}
	}
	int32_t currentMatchStart = begin, currentCharacterPosition = 0, result = -1;
	while (currentMatchStart + currentCharacterPosition < docSize) {
		if (needle[currentCharacterPosition] == haystack[currentCharacterPosition + currentMatchStart]) {
			++currentCharacterPosition;
			if (currentCharacterPosition == needleSize) {
				result = currentMatchStart;
				break;
			}
		} else {
			currentMatchStart = currentMatchStart + currentCharacterPosition - table[currentCharacterPosition];
			currentCharacterPosition = table[currentCharacterPosition] > -1 ? table[currentCharacterPosition] : 0;
		}
	}
	free(table);
	return result;
}

int32_t uprFreeSpaceFinder(const struct UprRom* r, uint8_t freeSpace, int32_t amount, int32_t offset, bool longAligned) {
	int32_t extra = longAligned ? 5 : 2;
	uint8_t* needle = malloc((size_t) (amount + extra));
	memset(needle, freeSpace, (size_t) (amount + extra));
	int32_t found = _searchForFirst(r->data, (int32_t) r->size, offset, needle, amount + extra);
	free(needle);
	return longAligned ? (int32_t) ((uint32_t) (found + 5) & ~3u) : found + 2;
}

int32_t uprFind(const struct UprRom* r, const char* hex) {
	int32_t len;
	uint8_t* needle = _parseHex(hex, &len);
	if (!needle) {
		return -3;
	}
	struct UprIntList found = { 0 };
	uprSearch(r->data, 0, (int32_t) r->size, needle, len, &found);
	free(needle);
	int32_t result = found.n == 0 ? -1 : found.n > 1 ? -2 : found.v[0];
	uprIntListFree(&found);
	return result;
}

void uprFindMultiple(const struct UprRom* r, const char* hex, struct UprIntList* out) {
	int32_t len;
	uint8_t* needle = _parseHex(hex, &len);
	if (!needle) {
		return;
	}
	uprSearch(r->data, 0, (int32_t) r->size, needle, len, out);
	free(needle);
}

void uprWriteHexString(struct UprRom* r, const char* hex, int32_t offset) {
	int32_t len;
	uint8_t* b = _parseHex(hex, &len);
	if (!b) {
		return;
	}
	memcpy(r->data + offset, b, (size_t) len);
	free(b);
}

// ---------------------------------------------------------------- text

// UTF-8 -> UTF-16 code units (Java String). Returns unit count.
static size_t _utf16(const char* s, size_t n, uint16_t* out, size_t maxOut) {
	size_t count = 0;
	const unsigned char* p = (const unsigned char*) s;
	const unsigned char* e = p + n;
	while (p < e) {
		uint32_t cp;
		if (*p < 0x80) {
			cp = *p++;
		} else if ((*p >> 5) == 6 && p + 1 < e) {
			cp = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F);
			p += 2;
		} else if ((*p >> 4) == 14 && p + 2 < e) {
			cp = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
			p += 3;
		} else if ((*p >> 3) == 30 && p + 3 < e) {
			cp = ((p[0] & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
			p += 4;
		} else {
			cp = 0xFFFD;
			++p;
		}
		if (cp >= 0x10000) {
			cp -= 0x10000;
			if (count < maxOut) out[count] = (uint16_t) (0xD800 + (cp >> 10));
			++count;
			if (count < maxOut) out[count] = (uint16_t) (0xDC00 + (cp & 0x3FF));
			++count;
		} else {
			if (count < maxOut) out[count] = (uint16_t) cp;
			++count;
		}
	}
	return count;
}

void uprLoadTextTable(struct UprText* t, const char* tbl) {
	memset(t, 0, sizeof(*t));
	const char* p = tbl;
	while (*p) {
		size_t lineLen = strcspn(p, "\r\n");
		const char* q = p;
		p += lineLen;
		if (*p == '\r' && p[1] == '\n') {
			p += 2;
		} else if (*p) {
			++p;
		}
		const char* tq = q;
		size_t tn = lineLen;
		_trim(&tq, &tn);
		if (!tn) {
			continue;
		}
		const char* eq = memchr(q, '=', lineLen);
		if (!eq) {
			continue; // the Java would throw (r[1] missing)
		}
		bool ok;
		int64_t code = _parseJava(q, (size_t) (eq - q), 16, INT32_MIN, INT32_MAX, &ok);
		if (!ok || code < 0 || code > 255) {
			continue;
		}
		const char* val = eq + 1;
		size_t valLen = lineLen - (size_t) (val - q);
		free(t->tb[code]);
		t->tb[code] = _strndup(val, valLen);
		struct UprTextKey key = { 0 };
		size_t units = _utf16(val, valLen, key.units, 8);
		if (units > 8) {
			continue; // longer than any lookup (translateString tries at most 4 units)
		}
		key.len = (int) units;
		key.byte = (uint8_t) code;
		size_t i;
		for (i = 0; i < t->nd; ++i) {
			if (t->d[i].len == key.len && !memcmp(t->d[i].units, key.units, sizeof(uint16_t) * (size_t) key.len)) {
				t->d[i].byte = key.byte; // HashMap.put overwrites
				break;
			}
		}
		if (i == t->nd) {
			t->d = _grow(t->d, &t->capd, t->nd + 1, sizeof(*t->d));
			t->d[t->nd++] = key;
		}
	}
}

void uprTextFree(struct UprText* t) {
	for (int i = 0; i < 256; ++i) {
		free(t->tb[i]);
	}
	free(t->d);
	memset(t, 0, sizeof(*t));
}

struct _Buf {
	char* s;
	size_t n, cap;
};
static void _bufAppend(struct _Buf* b, const char* s, size_t n) {
	b->s = _grow(b->s, &b->cap, b->n + n + 1, 1);
	memcpy(b->s + b->n, s, n);
	b->n += n;
	b->s[b->n] = '\0';
}

char* uprReadString(const struct UprText* t, const struct UprRom* r, int32_t offset, int32_t maxLength) {
	struct _Buf b = { 0 };
	_bufAppend(&b, "", 0);
	for (int64_t c = 0; maxLength < 0 || c < maxLength; ++c) {
		if ((size_t) (offset + c) >= r->size) {
			break; // the Java would throw past the end of the ROM
		}
		int currChar = r->data[offset + c];
		if (t->tb[currChar]) {
			_bufAppend(&b, t->tb[currChar], strlen(t->tb[currChar]));
		} else if (currChar == 0xFF) { // textTerminator
			break;
		} else if (currChar == 0xFD) { // textVariable
			char tmp[8];
			int next = (size_t) (offset + c + 1) < r->size ? r->data[offset + c + 1] : 0;
			snprintf(tmp, sizeof(tmp), "\\v%02X", next);
			_bufAppend(&b, tmp, 4);
			++c;
		} else {
			char tmp[8];
			snprintf(tmp, sizeof(tmp), "\\x%02X", currChar);
			_bufAppend(&b, tmp, 4);
		}
	}
	return b.s;
}

static int _lookup(const struct UprText* t, const uint16_t* units, int len) {
	for (size_t i = 0; i < t->nd; ++i) {
		if (t->d[i].len == len && !memcmp(t->d[i].units, units, sizeof(uint16_t) * (size_t) len)) {
			return t->d[i].byte;
		}
	}
	return -1;
}

static int _hex2(const uint16_t* u) {
	int a = u[0] < 128 ? _hexNibble((char) u[0]) : -1;
	int b = u[1] < 128 ? _hexNibble((char) u[1]) : -1;
	return (a < 0 || b < 0) ? 0 : a * 16 + b; // the Java would throw on bad hex
}

uint8_t* uprTranslateString(const struct UprText* t, const char* utf8, size_t* outLen) {
	size_t n = strlen(utf8);
	size_t units = _utf16(utf8, n, NULL, 0);
	uint16_t* u = malloc(sizeof(uint16_t) * (units + 1));
	_utf16(utf8, n, u, units);
	uint8_t* out = malloc(units * 2 + 1);
	size_t outN = 0;
	size_t pos = 0;
	while (pos < units) {
		size_t len = units - pos;
		int i = len >= 4 ? 0 : (int) (4 - len);
		if (len >= 2 && u[pos] == '\\' && u[pos + 1] == 'x') {
			out[outN++] = (uint8_t) (len >= 4 ? _hex2(u + pos + 2) : 0);
			pos += 4;
		} else if (len >= 2 && u[pos] == '\\' && u[pos + 1] == 'v') {
			out[outN++] = 0xFD;
			out[outN++] = (uint8_t) (len >= 4 ? _hex2(u + pos + 2) : 0);
			pos += 4;
		} else {
			int found = -1;
			while (i != 4 && (found = _lookup(t, u + pos, 4 - i)) < 0) {
				++i;
			}
			if (i == 4) {
				pos += 1;
			} else {
				out[outN++] = (uint8_t) found;
				pos += (size_t) (4 - i);
			}
		}
		if (pos > units) {
			pos = units;
		}
	}
	free(u);
	*outLen = outN;
	return out;
}

void uprWriteFixedLengthString(const struct UprText* t, struct UprRom* r, const char* str, int32_t offset, int32_t length) {
	size_t n;
	uint8_t* tr = uprTranslateString(t, str, &n);
	int32_t len = (int32_t) n < length ? (int32_t) n : length;
	memcpy(r->data + offset, tr, (size_t) len);
	if (len < length) {
		r->data[offset + len] = 0xFF;
		++len;
	}
	while (len < length) {
		r->data[offset + len] = 0;
		++len;
	}
	free(tr);
}

void uprWriteVariableLengthString(const struct UprText* t, struct UprRom* r, const char* str, int32_t offset) {
	size_t n;
	uint8_t* tr = uprTranslateString(t, str, &n);
	memcpy(r->data + offset, tr, n);
	r->data[offset + (int32_t) n] = 0xFF;
	free(tr);
}

int32_t uprLengthOfStringAt(const struct UprRom* r, int32_t offset) {
	int32_t len = 0;
	while (r->data[offset + (len++)] != 0xFF) {
	}
	return len - 1;
}
