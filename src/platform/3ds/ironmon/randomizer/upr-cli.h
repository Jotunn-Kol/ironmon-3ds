/* ironmon-3ds: randomizer port: cli/CliRandomizer.java (the "java -jar PokeRandoZX.jar cli ..." entry the tracker
 * uses for "Generate ROM each time") plus Settings.tweakForRom for Gen 3.
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds.
 * This program is free software: you can redistribute it and/or modify it under the terms of the GNU General
 * Public License as published by the Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. This program is distributed WITHOUT ANY WARRANTY; see <https://www.gnu.org/licenses/>.
 */
#ifndef IRONMON_UPR_CLI_H
#define IRONMON_UPR_CLI_H

#include "upr-randomizer.h"

struct UprCliEnv {
	// Data files bundled with the jar, by name: "gen3_offsets.ini", "gba_english.tbl", "customnames.rncn",
	// "patches/<name>.ips". Returned buffers stay owned by the caller.
	const uint8_t* (*loadData)(const char* name, size_t* size);
	// RandomSource.pickSeed(): 6 random bytes, little endian. NULL = use forcedSeed.
	int64_t (*pickSeed)(void);
	int64_t forcedSeed;
	void (*progress)(const char* step); // optional
};

struct UprCliResult {
	int exitCode;     // CliRandomizer.invoke's return value
	char* out;        // what the jar prints to stdout
	char* err;        // what the jar prints to stderr
	int64_t seed;     // the seed used (valid when exitCode == 0)
	int unported;     // steps the port does not have (the run then reports failure)
};

// CliRandomizer.invoke(args): args are what follows "cli" ("-s", path, "-i", path, "-o", path, "-l", ...).
void uprCliInvoke(const struct UprCliEnv*, int argc, const char* const* argv, struct UprCliResult* out);
void uprCliResultFree(struct UprCliResult*);

// Settings.tweakForRom for a Gen 3 handler
void uprSettingsTweakForRomGen3(struct UprSettings*, struct UprGen3*);

// Bytes the last run actually wrote to the card through the 3DS FS path (0 elsewhere).
uint32_t uprCliLastBytesWritten(void);

#endif
