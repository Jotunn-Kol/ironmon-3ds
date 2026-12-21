/* ironmon-3ds: the player's games on the SD card (launch picker, per-game New Run setup).
 *
 * Games are clean GBA ROMs the player copies to /ironmon/games/ (any file name); /ironmon/boot.gba, the original single
 * game location, still counts. Each game remembers its current seed in /ironmon/current/<ROM code>.txt.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef IRONMON_GAMES_H
#define IRONMON_GAMES_H

#include <stdbool.h>
#include <stddef.h>

#define IRONMON_GAMES_DIR "/ironmon/games"
#define IRONMON_LEGACY_BOOT_ROM "/ironmon/boot.gba"
#define IRONMON_CURRENT_DIR "/ironmon/current"
#define IRONMON_GAMES_MAX 16

enum IronmonGameKind {
	IRONMON_GAME_OTHER,
	IRONMON_GAME_EMERALD,
	IRONMON_GAME_FIRERED,
	IRONMON_GAME_LEAFGREEN,
	IRONMON_GAME_RUBY,
	IRONMON_GAME_SAPPHIRE,
};

struct IronmonGame {
	char path[256];
	char code[5];   // ROM header game code, e.g. "BPEE"
	int kind;       // enum IronmonGameKind
};

// Reads the 4-letter game code at 0xAC. False if the file can't be read.
bool ironmonRomCode(const char* path, char code[5]);
int ironmonGameKind(const char* code);
const char* ironmonGameTitle(int kind);        // "Emerald", "FireRed", ...
// New Run profile for the game (also its settings file name without ".rnqs"), or NULL: no New Run (other games:
// playable and tracked only).
const char* ironmonGameProfileName(int kind);
// All games, /ironmon/boot.gba first, then /ironmon/games sorted by file name. Returns the count.
int ironmonGamesList(struct IronmonGame* out, int max);
// The game's current seed ROM, if one was recorded and still exists.
bool ironmonGameCurrentSeed(const char* code, char* out, size_t n);
void ironmonGameSetCurrentSeed(const char* code, const char* path);
// Attempts count from the tracker's "<profile> Attempts.txt", or -1 if none yet.
int ironmonGameAttempts(int kind);
// Moves the older single current-rom.txt record into its game's record (no-op once done). Call at startup.
void ironmonGamesMigrate(void);
// The ROM to boot for a game: its current seed if there is one, else the clean ROM.
void ironmonGameBootPath(const struct IronmonGame*, char* out, size_t n);

#endif
