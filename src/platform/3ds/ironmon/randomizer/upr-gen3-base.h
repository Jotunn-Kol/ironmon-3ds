/* ironmon-3ds: randomizer port, stage b: Gen 3 ROM basics.
 *
 * Port of parts of Universal Pokemon Randomizer ZX v4.6.1 (Gen3RomHandler: gen3_offsets.ini parsing, text table,
 * string codec, pointer helpers; RomFunctions.search). Behaviour follows the Java line by line so output can be
 * compared byte for byte with the released jar (tools/oracle in the project folder).
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds.
 * This program is free software: you can redistribute it and/or modify it under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. This program is distributed WITHOUT ANY WARRANTY; see <https://www.gnu.org/licenses/>.
 */
#ifndef IRONMON_UPR_GEN3_BASE_H
#define IRONMON_UPR_GEN3_BASE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---- small containers (Java List<Integer>, Map<String, ...>)

struct UprIntList {
	int32_t* v;
	size_t n, cap;
};
void uprIntListAdd(struct UprIntList*, int32_t);
void uprIntListFree(struct UprIntList*);

struct UprMapEntry {
	char* key;
	int32_t value;     // entries
	char* string;      // strings / codeTweaks
	int32_t* array;    // arrayEntries
	size_t arrayLen;
};
struct UprMap {
	struct UprMapEntry* e;
	size_t n, cap;
};

// ---- gen3_offsets.ini (Gen3RomHandler.RomEntry)

enum {
	UPR_ROMTYPE_RUBY = 0, // Gen3Constants.RomType_*
	UPR_ROMTYPE_SAPP = 1,
	UPR_ROMTYPE_EM = 2,
	UPR_ROMTYPE_FRLG = 3,
};

struct UprStaticPokemon {
	int32_t* species;
	size_t nSpecies;
	int32_t* level;
	size_t nLevel;
};

struct UprTmmtText {
	int32_t number, mapBank, mapNumber, personNum, offsetInScript, actualOffset;
	char* text; // "template"
	bool isMoveTutor;
};

struct UprRomEntry {
	char* name;
	char* romCode;
	char* tableFile;
	int32_t version;
	int32_t romType;
	bool copyStaticPokemon;
	struct UprMap entries, arrayEntries, strings, codeTweaks;
	struct UprStaticPokemon* staticPokemon;
	size_t nStatic, capStatic;
	struct UprStaticPokemon* roamingPokemon;
	size_t nRoaming, capRoaming;
	struct UprTmmtText* tmmt;
	size_t nTmmt, capTmmt;
	int64_t expectedCRC32; // -1 = none
};

struct UprRomEntryList {
	struct UprRomEntry* e;
	size_t n, cap;
};

// Parses the text of gen3_offsets.ini (loadROMInfo). Messages Java prints to stderr go to the log callback.
void uprParseGen3Offsets(const char* text, struct UprRomEntryList* out, void (*log)(const char*));
void uprRomEntryListFree(struct UprRomEntryList*);
// RomEntry.getValue: missing keys are inserted as 0 (like the Java) and 0 is returned.
int32_t uprEntryValue(struct UprRomEntry*, const char* key);
void uprEntryPut(struct UprRomEntry*, const char* key, int32_t value);
const char* uprEntryString(struct UprRomEntry*, const char* key); // getString: missing -> "" (inserted)
const int32_t* uprEntryArray(const struct UprRomEntry*, const char* key, size_t* len); // NULL if absent
const char* uprEntryTweak(const struct UprRomEntry*, const char* key); // NULL if absent
// new RomEntry(toCopy): deep copy.
void uprRomEntryCopy(struct UprRomEntry* dst, const struct UprRomEntry* src);
void uprRomEntryFree(struct UprRomEntry*);

// ---- ROM bytes

struct UprRom {
	uint8_t* data;
	size_t size;
};

int32_t uprReadLong(const struct UprRom*, int32_t offset);
int32_t uprReadPointer(const struct UprRom*, int32_t offset);
void uprWriteLong(struct UprRom*, int32_t offset, int32_t value);
void uprWritePointer(struct UprRom*, int32_t offset, int32_t pointer);
int32_t uprReadWord(const struct UprRom*, int32_t offset); // 16-bit little endian
void uprWriteWord(struct UprRom*, int32_t offset, int32_t value);

// RomFunctions.search (its own KMP variant; matches never overlap). Appends match offsets to out.
void uprSearch(const uint8_t* haystack, int32_t begin, int32_t end, const uint8_t* needle, int32_t needleLen,
               struct UprIntList* out);
// Gen3RomHandler.find: offset, -1 not found, -2 not unique, -3 bad hex string.
int32_t uprFind(const struct UprRom*, const char* hex);
// Gen3RomHandler.findMultiple (empty list for a bad hex string).
void uprFindMultiple(const struct UprRom*, const char* hex, struct UprIntList* out);
void uprWriteHexString(struct UprRom*, const char* hex, int32_t offset);
// RomFunctions.freeSpaceFinder(rom, freeSpace, amount, offset, longAligned) (searchForFirst-based).
int32_t uprFreeSpaceFinder(const struct UprRom*, uint8_t freeSpace, int32_t amount, int32_t offset, bool longAligned);

// ---- text table (loadTextTable) and string codec

struct UprTextKey {
	uint16_t units[8]; // UTF-16 code units, like a Java String
	int len;
	uint8_t byte;
};

struct UprText {
	char* tb[256]; // byte -> UTF-8 text, NULL if unmapped
	struct UprTextKey* d; // text -> byte (later lines overwrite earlier ones, like HashMap.put)
	size_t nd, capd;
};

void uprLoadTextTable(struct UprText*, const char* tblText);
void uprTextFree(struct UprText*);
// readString(offset, maxLength) -> malloc'd UTF-8. maxLength < 0 = unlimited (Integer.MAX_VALUE).
char* uprReadString(const struct UprText*, const struct UprRom*, int32_t offset, int32_t maxLength);
// translateString -> malloc'd bytes, length in *len.
uint8_t* uprTranslateString(const struct UprText*, const char* utf8, size_t* len);
void uprWriteFixedLengthString(const struct UprText*, struct UprRom*, const char* str, int32_t offset, int32_t length);
void uprWriteVariableLengthString(const struct UprText*, struct UprRom*, const char* str, int32_t offset);
int32_t uprLengthOfStringAt(const struct UprRom*, int32_t offset);

#endif
