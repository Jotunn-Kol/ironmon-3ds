/* ironmon-3ds: randomizer port: cli/CliRandomizer.java + Settings.tweakForRom (Gen 3).
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds.
 * This program is free software: you can redistribute it and/or modify it under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. This program is distributed WITHOUT ANY WARRANTY; see <https://www.gnu.org/licenses/>.
 */
#include "upr-alloc.h" // first: tracked allocations (see upr-alloc.h)
#include "upr-cli.h"
#include "upr-steps.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

struct _Buf {
	char* s;
	size_t n, cap;
};

static void _bprintf(struct _Buf* b, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
static void _bprintf(struct _Buf* b, const char* fmt, ...) {
	char tmp[1024];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
	va_end(ap);
	if (n < 0) return;
	if ((size_t) n >= sizeof(tmp)) n = (int) sizeof(tmp) - 1;
	if (b->n + (size_t) n + 1 > b->cap) {
		b->cap = (b->n + (size_t) n + 1) * 2;
		b->s = realloc(b->s, b->cap);
	}
	memcpy(b->s + b->n, tmp, (size_t) n + 1);
	b->n += (size_t) n;
}

static char* _take(struct _Buf* b) {
	if (!b->s) _bprintf(b, "%s", "");
	return b->s;
}

static const char USAGE[] = "Usage: java [-Xmx4096M] -jar PokeRandoZX.jar cli -s <path to settings file> "
                            "-i <path to source ROM> -o <path for new ROM> [-d][-u <path to 3DS game update>][-l]\n";

static bool _exists(const char* path) {
	struct stat st;
	return stat(path, &st) == 0;
}

static uint8_t* _readFile(const char* path, size_t* size) {
	FILE* f = fopen(path, "rb");
	if (!f) return NULL;
	setvbuf(f, NULL, _IONBF, 0); // one large read straight from the card (buffered stdio crawled: 3.2 s for 16 MB)
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (n < 0) {
		fclose(f);
		return NULL;
	}
	uint8_t* b = malloc((size_t) n + 1);
	if (b && fread(b, 1, (size_t) n, f) != (size_t) n) {
		free(b);
		b = NULL;
	}
	fclose(f);
	if (b) {
		b[n] = 0;
		*size = (size_t) n;
	}
	return b;
}

// new File(path).getAbsoluteFile().getParentFile().canWrite(), approximated as "the parent folder exists"
static bool _parentWritable(const char* path) {
	char dir[1024];
	snprintf(dir, sizeof(dir), "%s", path);
	char* slash = strrchr(dir, '/');
	if (!slash || slash == dir) return true;
	*slash = '\0';
	struct stat st;
	return stat(dir, &st) == 0 && S_ISDIR(st.st_mode);
}

static const char* _baseName(const char* path) {
	const char* s = strrchr(path, '/');
	const char* b = strrchr(path, '\\');
	if (b && (!s || b > s)) s = b;
	return s ? s + 1 : path;
}

// FileFunctions.fixFilename(fh, "gba", [sgb, gbc, nds, cxi])
static void _fixFilename(const char* in, char* out, size_t cap) {
	static const char* const banned[] = { ".sgb", ".gbc", ".nds", ".cxi" };
	snprintf(out, cap, "%s", in);
	size_t n = strlen(out);
	for (int i = 0; i < 4; ++i) {
		size_t bl = strlen(banned[i]);
		if (n >= bl && !strcmp(out + n - bl, banned[i])) {
			snprintf(out + n - bl, cap - (n - bl), ".gba");
			n = strlen(out);
			break;
		}
	}
	if (!(n >= 4 && !strcmp(out + n - 4, ".gba"))) snprintf(out + n, cap - n, ".gba");
}

void uprSettingsTweakForRomGen3(struct UprSettings* s, struct UprGen3* g) {
	// updateMovesLegacy: Gen 5 only. Starters: Gen 3 has no starter alt formes, so romPokemon = getPokemon()
	struct UprPokemon* starters[3];
	uprGen3GetStarters(g, starters);
	int32_t romSize = (int32_t) g->pokemonList.n;
	for (int i = 0; i < 3; ++i) {
		if (s->customStarters[i] < 0 || s->customStarters[i] >= romSize) {
			int32_t idx = -1;
			for (size_t k = 0; k < g->pokemonList.n; ++k) {
				if (g->pokemonList.v[k] == starters[i]) {
					idx = (int32_t) k;
					break;
				}
			}
			s->customStarters[i] = idx;
		}
	}
	bool romValid = g->entry.expectedCRC32 == g->actualCRC32; // Gen3RomHandler.isRomValid
	if (!romValid) {
		s->currentRestrictions = -1;
		s->limitPokemon = false;
	} // else currentRestrictions.limitToGen(3): only read when limitPokemon is on (not ported; reported)
	if (s->trainersMod == UPR_SET_TrainersMod_MAINPLAYTHROUGH) s->trainersMod = UPR_SET_TrainersMod_RANDOM;
	s->currentMiscTweaks &= uprMiscTweaksAvailable(g);
	// abilitiesPerPokemon() == 2, supportsStarterHeldItems() and supportsFourStartingMoves() are true in Gen 3
	s->useTimeBasedEncounters = false; // hasTimeBasedEncounters() is false
	if (!(uprEntryValue(&g->entry, "StaticPokemonSupport") > 0)) s->staticPokemonMod = UPR_SET_StaticPokemonMod_UNCHANGED;
	if (!uprGen3HasMoveTutors(g)) {
		s->moveTutorMovesMod = UPR_SET_MoveTutorMovesMod_UNCHANGED;
		s->moveTutorsCompatibilityMod = UPR_SET_MoveTutorsCompatibilityMod_UNCHANGED;
		s->tutorLevelUpMoveSanity = false;
		s->keepFieldMoveTutors = false;
	}
	s->randomizeMoveCategory = false; // hasPhysicalSpecialSplit() is false in Gen 3
	// hasShopRandomization() is true in Gen 3
}


// Writes head (may be NULL) + body to path, replacing the file. On the 3DS this goes straight to the FS service: the
// file is sized once, then written in one call. Through stdio a 16 MB ROM took 18.6 s on a New 3DS (buffered and
// unbuffered alike). Falls back to stdio if the FS path fails, and everywhere else.
#ifdef __3DS__
#include <3ds.h>
static uint32_t _fsBytesWritten;

// Same-size file already there: read it back in chunks and rewrite only the 4 KB blocks that differ (consecutive
// ones in one write). Two Kaizo seeds differ in about 0.4 MB of the 16 MB ROM, and this card reads ~10x faster
// than it writes (New 3DS: 16 MB read 1.5 s, written 14-18 s).
static bool _writeFsChanged(Handle h, const uint8_t* body, size_t len) {
	enum { CHUNK = 64 * 1024, BLOCK = 4096 };
	uint8_t* buf = malloc(CHUNK);
	if (!buf) {
		return false;
	}
	bool ok = true;
	for (size_t off = 0; ok && off < len; off += CHUNK) {
		size_t n = len - off < CHUNK ? len - off : CHUNK;
		u32 got = 0;
		if (R_FAILED(FSFILE_Read(h, &got, off, buf, n)) || got != n) {
			ok = false;
			break;
		}
		size_t i = 0;
		while (ok && i < n) {
			size_t b = n - i < BLOCK ? n - i : BLOCK;
			if (!memcmp(buf + i, body + off + i, b)) {
				i += b;
				continue;
			}
			size_t j = i + b;
			while (j < n) {
				size_t c = n - j < BLOCK ? n - j : BLOCK;
				if (!memcmp(buf + j, body + off + j, c)) {
					break;
				}
				j += c;
			}
			u32 done = 0;
			ok = R_SUCCEEDED(FSFILE_Write(h, &done, off + i, body + off + i, j - i, 0)) && done == j - i;
			_fsBytesWritten += j - i;
			i = j;
		}
	}
	free(buf);
	return ok;
}

static bool _writeFs(const char* path, const void* head, size_t headLen, const void* body, size_t bodyLen) {
	const char* p = strncmp(path, "sdmc:", 5) == 0 ? path + 5 : path;
	if (p[0] != '/') {
		return false; // relative path: let stdio resolve it
	}
	FS_Archive sd;
	if (R_FAILED(FSUSER_OpenArchive(&sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")))) {
		return false;
	}
	Handle h;
	bool ok = R_SUCCEEDED(FSUSER_OpenFile(&h, sd, fsMakePath(PATH_ASCII, p), FS_OPEN_READ | FS_OPEN_WRITE | FS_OPEN_CREATE, 0));
	if (ok) {
		u64 size = 0;
		u32 done = 0;
		if (!headLen && R_SUCCEEDED(FSFILE_GetSize(h, &size)) && size == bodyLen) {
			ok = _writeFsChanged(h, body, bodyLen);
		} else {
			ok = R_SUCCEEDED(FSFILE_SetSize(h, headLen + bodyLen));
			if (ok && headLen) {
				ok = R_SUCCEEDED(FSFILE_Write(h, &done, 0, head, headLen, 0)) && done == headLen;
			}
			if (ok && bodyLen) {
				ok = R_SUCCEEDED(FSFILE_Write(h, &done, headLen, body, bodyLen, 0)) && done == bodyLen;
			}
			_fsBytesWritten += headLen + bodyLen;
		}
		ok = R_SUCCEEDED(FSFILE_Close(h)) && ok;
	}
	FSUSER_CloseArchive(sd);
	return ok;
}
#endif

uint32_t uprCliLastBytesWritten(void) {
#ifdef __3DS__
	return _fsBytesWritten;
#else
	return 0;
#endif
}

static bool _writeWhole(const char* path, const void* head, size_t headLen, const void* body, size_t bodyLen) {
#ifdef __3DS__
	if (_writeFs(path, head, headLen, body, bodyLen)) {
		return true;
	}
#endif
	FILE* f = fopen(path, "wb");
	if (!f) {
		return false;
	}
	bool ok = (!headLen || fwrite(head, 1, headLen, f) == headLen) && (!bodyLen || fwrite(body, 1, bodyLen, f) == bodyLen);
	return fclose(f) == 0 && ok;
}

static bool _performDirectRandomization(const struct UprCliEnv* env, const char* settingsPath, const char* srcPath,
                                        const char* dstPath, bool saveLog, struct _Buf* out, struct _Buf* err,
                                        struct UprCliResult* res) {
	size_t n = 0;
	uint8_t* settingsFile = _readFile(settingsPath, &n);
	struct UprSettings settings;
	const char* serr = NULL;
	if (!settingsFile || !uprSettingsRead(&settings, settingsFile, n, &serr)) {
		_bprintf(err, "java.io.IOException: %s\n", serr ? serr : "Invalid settings file");
		free(settingsFile);
		return false;
	}
	free(settingsFile);
	size_t iniN = 0, tblN = 0;
	const uint8_t* ini = env->loadData("gen3_offsets.ini", &iniN);
	const uint8_t* tbl = env->loadData("gba_english.tbl", &tblN);
	if (!ini || !tbl) {
		_bprintf(err, "java.io.FileNotFoundException: randomizer data files missing\n");
		return false;
	}
	char* iniText = malloc(iniN + 1);
	char* tblText = malloc(tblN + 1);
	memcpy(iniText, ini, iniN);
	iniText[iniN] = '\0';
	memcpy(tblText, tbl, tblN);
	tblText[tblN] = '\0';
	uint8_t* rom = _readFile(srcPath, &n);
	if (env->progress) env->progress("read");
	struct UprGen3 g;
	bool loaded = rom && uprGen3Load(&g, rom, n, iniText, tblText, NULL);
	free(iniText);
	free(tblText);
	if (!loaded) {
		_bprintf(err, "Could not load %s - the ROM is not supported.\n", _baseName(srcPath)); // GUI.unsupportedRom
		return false;
	}
	g.loadData = env->loadData;
	uprSettingsTweakForRomGen3(&settings, &g);
	if (settings.updatedFromOldVersion) {
		_bprintf(err, "WARNING: This settings file was created by an older version of the randomizer.\n");
	}
	char filename[1024];
	_fixFilename(dstPath, filename, sizeof(filename));
	struct UprRandomizer r;
	memset(&r, 0, sizeof(r));
	r.settings = &settings;
	r.rh = &g;
	r.romFileName = _baseName(srcPath);
	int64_t seed = env->pickSeed ? env->pickSeed() : env->forcedSeed;
	res->seed = seed;
	if (env->progress) env->progress("randomizing");
	uprRandomize(&r, seed);
	res->unported = r.nUnported;
	if (r.failed || r.nUnported) {
		if (r.failed) _bprintf(err, "com.dabomstew.pkrandom.exceptions.RandomizationException: %s\n", r.failure);
		for (int i = 0; i < r.nUnported; ++i) _bprintf(err, "ironmon-3ds: randomizer step not ported: %s\n", r.unported[i]);
		free(r.log.s);
		return false;
	}
	if (env->progress) env->progress("writing");
	if (!_writeWhole(filename, NULL, 0, g.rom.data, g.rom.size)) {
		_bprintf(err, "com.dabomstew.pkrandom.exceptions.RandomizerIOException: cannot write %s\n", filename);
		free(r.log.s);
		return false;
	}
	if (env->progress) env->progress("rom-written");
	if (saveLog) {
		char logPath[1100];
		snprintf(logPath, sizeof(logPath), "%s.log", filename);
		// BOM + text in one buffer, written from offset 0: a 3-byte write followed by one at offset 3 left every SD
		// sector write misaligned (New 3DS: 11.5 s for a 780 KB log)
		uint8_t* buf = malloc(r.log.n + 3);
		bool logOk = false;
		if (buf) {
			buf[0] = 0xEF, buf[1] = 0xBB, buf[2] = 0xBF;
			memcpy(buf + 3, r.log.s, r.log.n);
			logOk = _writeWhole(logPath, NULL, 0, buf, r.log.n + 3);
			free(buf);
		}
		if (!logOk) _bprintf(err, "WARNING: Could not write log.\n");
		if (env->progress) env->progress("log-written");
	}
	free(r.log.s);
	_bprintf(out, "Randomized successfully!\n");
	return true;
}

void uprCliInvoke(const struct UprCliEnv* env, int argc, const char* const* argv, struct UprCliResult* res) {
#ifdef __3DS__
	_fsBytesWritten = 0;
#endif
	memset(res, 0, sizeof(*res));
	struct _Buf out = { 0 }, err = { 0 };
	const char *settingsPath = NULL, *srcPath = NULL, *dstPath = NULL;
	bool saveLog = false;
	bool help = false;
	for (int i = 0; i < argc; ++i) {
		const char* a = argv[i];
		const char* next = i + 1 < argc ? argv[i + 1] : NULL;
		if (!strcmp(a, "-i")) srcPath = next;
		else if (!strcmp(a, "-o")) dstPath = next;
		else if (!strcmp(a, "-s")) settingsPath = next;
		else if (!strcmp(a, "-l")) saveLog = true;
		else if (!strcmp(a, "--help")) help = true;
		if (help) break;
	}
	if (help) {
		_bprintf(&err, "%s", USAGE);
		res->exitCode = 0;
	} else if (!settingsPath || !srcPath || !dstPath) {
		_bprintf(&err, "ERROR: Missing required argument\n%s", USAGE);
		res->exitCode = 1;
	} else if (!_exists(settingsPath)) {
		_bprintf(&err, "ERROR: Could not read settings file\n%s", USAGE);
		res->exitCode = 1;
	} else if (!_exists(srcPath)) {
		_bprintf(&err, "ERROR: Could not read source ROM file\n%s", USAGE);
		res->exitCode = 1;
	} else if (!_parentWritable(dstPath)) {
		_bprintf(&err, "ERROR: Destination ROM path not writable\n%s", USAGE);
		res->exitCode = 1;
	} else if (!_performDirectRandomization(env, settingsPath, srcPath, dstPath, saveLog, &out, &err, res)) {
		_bprintf(&err, "ERROR: Randomization failed\n%s", USAGE);
		res->exitCode = 1;
	} else {
		res->exitCode = 0;
	}
	res->out = uprStrdupUntracked(_take(&out));
	res->err = uprStrdupUntracked(_take(&err));
	uprAllocFreeAll(); // everything the run allocated (ROM, handler, randomizer state)
}

void uprCliResultFree(struct UprCliResult* r) {
	// untracked copies (uprStrdupUntracked): release with the C library's free
#undef free
	free(r->out);
	free(r->err);
	r->out = r->err = NULL;
}
