/* ironmon-3ds: randomizer port: reading a .rnqs settings file (Settings.read, SettingsUpdater, fromString).
 * The bit-unpacking statements are generated (upr-settings-fromstring.inc); this file holds the rest.
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds.
 * This program is free software: you can redistribute it and/or modify it under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. This program is distributed WITHOUT ANY WARRANTY; see <https://www.gnu.org/licenses/>.
 */
#include "upr-alloc.h" // first: tracked allocations (see upr-alloc.h)
#include <stdarg.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "upr-constants.h"
#include "upr-settings.h"

#define SETTINGS_VERSION 322 // Version.VERSION in 4.6.1
#define LENGTH_OF_SETTINGS_DATA 51

static uint32_t _crc32(const uint8_t* d, size_t n) {
	uint32_t crc = 0xFFFFFFFFu;
	for (size_t i = 0; i < n; ++i) {
		crc ^= d[i];
		for (int k = 0; k < 8; ++k) {
			crc = (crc & 1) ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
		}
	}
	return crc ^ 0xFFFFFFFFu;
}

// java.util.Base64.getDecoder() (basic alphabet, padding optional at the end). Returns length or -1.
static int _base64(const char* s, size_t n, uint8_t* out, size_t cap) {
	size_t o = 0;
	uint32_t acc = 0;
	int bits = 0;
	for (size_t i = 0; i < n; ++i) {
		char c = s[i];
		int v;
		if (c >= 'A' && c <= 'Z') v = c - 'A';
		else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
		else if (c >= '0' && c <= '9') v = c - '0' + 52;
		else if (c == '+') v = 62;
		else if (c == '/') v = 63;
		else if (c == '=') break;
		else return -1;
		acc = (acc << 6) | (uint32_t) v;
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			if (o >= cap) return -1;
			out[o++] = (uint8_t) (acc >> bits);
		}
	}
	return (int) o;
}

static int32_t _readBE32(const uint8_t* d) {
	return (int32_t) (((uint32_t) d[0] << 24) | ((uint32_t) d[1] << 16) | ((uint32_t) d[2] << 8) | d[3]);
}

// ---- helpers used by the generated statements (data is int8_t, like a Java byte[])
static const int8_t* data;
#define BIT(n, b) ((((data[n]) & 0xFF) >> (b)) & 1)

static bool _enumError;
// restoreEnum / getEnum: the enum ordinal is the position of the one set bit (0 if none; two set = Java throws)
static int32_t _getEnumBits(int count, const int* bitsSet) {
	int32_t index = -1;
	for (int i = 0; i < count; ++i) {
		if (bitsSet[i]) {
			if (index >= 0) {
				_enumError = true;
			}
			index = i;
		}
	}
	return index >= 0 ? index : 0;
}

static int32_t _enumv(int n, int count, ...) {
	int bits[16];
	va_list ap;
	va_start(ap, count);
	for (int i = 0; i < count && i < 16; ++i) {
		bits[i] = BIT(n, va_arg(ap, int));
	}
	va_end(ap);
	return _getEnumBits(count, bits);
}
#define ENUM(n, count, ...) _enumv(n, count, __VA_ARGS__)

static int32_t _getEnumv(int count, ...) {
	int bits[16];
	va_list ap;
	va_start(ap, count);
	for (int i = 0; i < count && i < 16; ++i) {
		bits[i] = va_arg(ap, int);
	}
	va_end(ap);
	return _getEnumBits(count, bits);
}
#define GETENUM(count, ...) _getEnumv(count, __VA_ARGS__)

static int32_t _read2ByteInt(const int8_t* d, int index) {
	return (d[index] & 0xFF) | ((d[index + 1] & 0xFF) << 8);
}

static int32_t _expCurveFromByte(int8_t b) { // ExpCurve.fromByte -> ordinal, -1 = null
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

static void _fromString(struct UprSettings* s, const uint8_t* bytes, size_t len) {
	data = (const int8_t*) bytes;
	uprSettingsDefaults(s);
	int32_t codeTweaks = _readBE32(bytes + 32); // used by the generated setCurrentMiscTweaks(codeTweaks)
	(void) codeTweaks;
	char romName[128];
	int romNameLength = data[LENGTH_OF_SETTINGS_DATA] & 0xFF;
	if ((size_t) (LENGTH_OF_SETTINGS_DATA + 1 + romNameLength) > len) {
		romNameLength = 0;
	}
	memcpy(romName, bytes + LENGTH_OF_SETTINGS_DATA + 1, (size_t) romNameLength);
	romName[romNameLength] = '\0';
#include "upr-settings-fromstring.inc"
	// MANUAL statements (see tools/gen_settings_fromstring.py):
	s->customStarters[0] = _read2ByteInt(data, 5) + 1;
	s->customStarters[1] = _read2ByteInt(data, 7) + 1;
	s->customStarters[2] = _read2ByteInt(data, 9) + 1;
	int32_t genLimit = _readBE32(bytes + 28);
	s->currentRestrictions = genLimit != 0 ? (genLimit & 0xFF) : -1; // GenRestrictions(state): gens 1-7 + relatives bit
	s->currentMiscTweaks = codeTweaks;
	memcpy(s->romName, romName, (size_t) romNameLength + 1);
}

// ---------------------------------------------------------------- toString

// FileFunctions.getFileChecksum(SysConstants.customNamesFile) for the randomizer's bundled default customnames.rncn
// (what the CLI uses when there is no customnames.rncn next to it). Read from a 4.6.1 log's settings string.
#define CUSTOM_NAMES_CHECKSUM (-473745270)

struct _Out {
	uint8_t b[256];
	size_t n;
};
static struct _Out* _o;
static void _w(int v) {
	if (_o->n < sizeof(_o->b)) _o->b[_o->n++] = (uint8_t) v;
}
static void _w2(int v) {
	_w(v & 0xFF);
	_w((v >> 8) & 0xFF);
}
static void _w4(int32_t v) { // big endian, like ByteBuffer.putInt
	_w((int) ((uint32_t) v >> 24) & 0xFF);
	_w((int) ((uint32_t) v >> 16) & 0xFF);
	_w((int) ((uint32_t) v >> 8) & 0xFF);
	_w((int) (uint32_t) v & 0xFF);
}
static int _mbs(int count, ...) { // makeByteSelected
	va_list ap;
	va_start(ap, count);
	int initial = 0, state = 1;
	for (int i = 0; i < count; ++i) {
		initial |= va_arg(ap, int) ? state : 0;
		state *= 2;
	}
	va_end(ap);
	return initial;
}
static int _expToByte(int32_t curve) { // ExpCurve.toByte
	switch (curve) {
	case UPR_EXP_CURVE_SLOW: return 5;
	case UPR_EXP_CURVE_MEDIUM_SLOW: return 3;
	case UPR_EXP_CURVE_MEDIUM_FAST: return 0;
	case UPR_EXP_CURVE_FAST: return 4;
	case UPR_EXP_CURVE_ERRATIC: return 1;
	case UPR_EXP_CURVE_FLUCTUATING: return 2;
	}
	return 0; // the Java would throw on null
}

void uprSettingsToString(const struct UprSettings* s, char* out, size_t outSize) {
	struct _Out buf;
	buf.n = 0;
	_o = &buf;
#define MANUAL_RESTRICTIONS() _w4(s->currentRestrictions >= 0 ? s->currentRestrictions : 0)
#define MANUAL_ROMNAME() \
	do { \
		size_t len = strlen(s->romName); \
		_w((int) len); \
		for (size_t i = 0; i < len; ++i) _w((unsigned char) s->romName[i] < 0x80 ? s->romName[i] : '?'); \
	} while (0)
#include "upr-settings-tostring.inc"
#undef MANUAL_RESTRICTIONS
#undef MANUAL_ROMNAME
	_w4((int32_t) _crc32(buf.b, buf.n));
	_w4(CUSTOM_NAMES_CHECKSUM);
	// Base64 (java.util.Base64.getEncoder: standard alphabet, with padding)
	static const char* A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	size_t o = 0;
	for (size_t i = 0; i < buf.n; i += 3) {
		uint32_t v = (uint32_t) buf.b[i] << 16;
		if (i + 1 < buf.n) v |= (uint32_t) buf.b[i + 1] << 8;
		if (i + 2 < buf.n) v |= buf.b[i + 2];
		char q[4] = { A[(v >> 18) & 63], A[(v >> 12) & 63], i + 1 < buf.n ? A[(v >> 6) & 63] : '=', i + 2 < buf.n ? A[v & 63] : '=' };
		for (int k = 0; k < 4 && o + 1 < outSize; ++k) out[o++] = q[k];
	}
	out[o] = '\0';
}

bool uprSettingsRead(struct UprSettings* s, const uint8_t* file, size_t size, const char** err) {
	if (size < 8) {
		*err = "Error reading version number from settings string.";
		return false;
	}
	int32_t version = _readBE32(file);
	if (((version >> 24) & 0xFF) > 0 && ((version >> 24) & 0xFF) <= 172) {
		*err = "The settings file is too old to update and cannot be loaded.";
		return false;
	}
	if (version > SETTINGS_VERSION) {
		*err = "Cannot read settings from a newer version of the randomizer.";
		return false;
	}
	int32_t length = _readBE32(file + 4);
	if (length < 0 || (size_t) length > size - 8) {
		*err = "Error reading settings length from settings string.";
		return false;
	}
	uint8_t block[200];
	memset(block, 0, sizeof(block));
	int n = _base64((const char*) file + 8, (size_t) length, block, sizeof(block));
	if (n < 16) {
		*err = "Malformed input string";
		return false;
	}
	if (version < SETTINGS_VERSION) {
		// SettingsUpdater.update. Only the steps from 320 on are ported (the tracker's presets are 320, the official
		// IronMon strings 321); older files must be re-saved by the real randomizer first.
		if (version < 320) {
			*err = "Settings file older than version 320: re-save it with Randomizer ZX 4.6.1 first.";
			return false;
		}
		if (version < 321) { // Minimum Catch Rate moved to make room for Guaranteed Catch
			int oldMinimumCatchRate = ((block[16] & 0x60) >> 5) + 1;
			block[16] &= (uint8_t) ~0x60;
			block[50] |= (uint8_t) ((oldMinimumCatchRate - 1) << 3);
		}
		uint32_t crc = _crc32(block, (size_t) n - 8); // fix checksum
		block[n - 8] = (uint8_t) (crc >> 24);
		block[n - 7] = (uint8_t) (crc >> 16);
		block[n - 6] = (uint8_t) (crc >> 8);
		block[n - 5] = (uint8_t) crc;
	}
	// checkChecksum
	if ((int32_t) _crc32(block, (size_t) n - 8) != _readBE32(block + n - 8)) {
		*err = "Malformed input string";
		return false;
	}
	_enumError = false;
	_fromString(s, block, (size_t) n);
	if (_enumError) {
		*err = "Only one value for an option may be chosen!";
		return false;
	}
	s->updatedFromOldVersion = version < SETTINGS_VERSION; // settingsObj.setUpdatedFromOldVersion(oldUpdate)
	return true;
}
