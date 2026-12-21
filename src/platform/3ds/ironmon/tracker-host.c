/* ironmon-3ds: binds the BizHawk shim to the mGBA core. See tracker-host.h.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "tracker-host.h"
#include "bizhawk-shim.h"
#include "gui-citro.h"
#include "randomizer-host.h"
#include "games.h"

#include <mgba/core/core.h>
#include <mgba/core/interface.h>
#include <mgba/core/serialize.h>
#include <mgba-util/sha1.h>
#include <mgba-util/vfs.h>

#include <3ds.h>

#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static struct IronmonScript* script = NULL;
static struct mCore* hostCore = NULL; // NULL while stopping: reads return 0, writes are ignored
static FILE* logFile = NULL;
static char romName[256];
static char romHash[41];

static uint32_t _read8(void* ctx, uint32_t a) {
	UNUSED(ctx);
	return hostCore ? hostCore->rawRead8(hostCore, a, -1) : 0;
}
static uint32_t _read16(void* ctx, uint32_t a) {
	UNUSED(ctx);
	return hostCore ? hostCore->rawRead16(hostCore, a, -1) : 0;
}
static uint32_t _read32(void* ctx, uint32_t a) {
	UNUSED(ctx);
	return hostCore ? hostCore->rawRead32(hostCore, a, -1) : 0;
}
static void _write8(void* ctx, uint32_t a, uint8_t v) {
	UNUSED(ctx);
	if (hostCore) {
		hostCore->rawWrite8(hostCore, a, -1, v);
	}
}
static void _write16(void* ctx, uint32_t a, uint16_t v) {
	UNUSED(ctx);
	if (hostCore) {
		hostCore->rawWrite16(hostCore, a, -1, v);
	}
}
static void _write32(void* ctx, uint32_t a, uint32_t v) {
	UNUSED(ctx);
	if (hostCore) {
		hostCore->rawWrite32(hostCore, a, -1, v);
	}
}
static uint32_t _frameCount(void* ctx) {
	UNUSED(ctx);
	return hostCore ? hostCore->frameCounter(hostCore) : 0;
}
static const char* _romName(void* ctx) {
	UNUSED(ctx);
	return romName;
}
static const char* _romHash(void* ctx) {
	UNUSED(ctx);
	return romHash;
}
static uint32_t _gbaKeys(void* ctx) {
	UNUSED(ctx);
	return hostCore ? hostCore->getKeys(hostCore) : 0;
}
// ---------------------------------------------------------------- touch -> BizHawk mouse
// A touch on the tracker area (the left IRONMON_TRACKER_W x H tracker pixels, drawn at IRONMON_TRACKER_SCALE) is
// BizHawk's left mouse button at the matching client position (x from IRONMON_TRACKER_ORIGIN_X). Touches in the
// strip to the right are not the mouse (Step 4 buttons). BizHawk keeps reporting the last position when released.
//
// Testing aid: /ironmon/touch-script, read at tracker start. Each line "<wait> <px> <py>" waits <wait> frames,
// then holds a touch at bottom-screen pixel (px, py) for TOUCH_SCRIPT_HOLD frames. "<wait> dump" waits, then writes
// the tracker canvas to /ironmon/shot-<n>.png (n counts from 1); "<wait> screen" writes the whole bottom screen
// (tracker + pop-up) there instead. "<wait> type <text>" queues text that answers the next keyboard
// request instead of the system keyboard (put it before the tap that opens the keyboard). "<wait> lua <code>" runs
// one line of Lua in the tracker's state. "<wait> key <A,B,...> <frames>" holds GBA buttons for the game. Lines starting with
// # are skipped.
#define TOUCH_SCRIPT_PATH "/ironmon/touch-script"
#define TOUCH_SCRIPT_MAX 64
#define TOUCH_SCRIPT_HOLD 6
#define TOUCH_SCRIPT_TYPE (-2)
#define TOUCH_SCRIPT_LUA (-3)
#define TOUCH_SCRIPT_KEY (-4)
static struct { int wait, px, py; char typed[256]; } touchScript[TOUCH_SCRIPT_MAX];
static char scriptedTyping[256];
static uint32_t scriptedKeys = 0; // GBA buttons held for the game (mGBA bit order), touch-script "key"
static int scriptedKeyFrames = 0;
static bool scriptedTypingQueued = false;
static int touchScriptCount = 0, touchScriptIndex = 0, touchScriptTimer = 0;
static int mouseX = IRONMON_TRACKER_ORIGIN_X, mouseY = 0;
static void _log(void* ctx, const char* line);
static void _memRemove(void* ctx, int id);

static void _loadTouchScript(void) {
	touchScriptCount = touchScriptIndex = touchScriptTimer = 0;
	FILE* f = fopen(TOUCH_SCRIPT_PATH, "r");
	if (!f) {
		return;
	}
	char line[320];
	while (touchScriptCount < TOUCH_SCRIPT_MAX && fgets(line, sizeof(line), f)) {
		int w, x, y;
		char word[8];
		int consumed = 0;
		if (line[0] != '#' && sscanf(line, "%d %7s %n", &w, word, &consumed) == 2 && !strcmp(word, "key")) {
			// "<wait> key <A,B,Start,...> <frames>": hold GBA buttons for the game itself
			char names[96];
			int frames = 0;
			if (sscanf(line + consumed, "%95s %d", names, &frames) == 2) {
				static const char* const BUTTONS[] = { "A", "B", "Select", "Start", "Right", "Left", "Up", "Down", "R", "L" };
				uint32_t bits = 0;
				for (char* tok = strtok(names, ","); tok; tok = strtok(NULL, ",")) {
					for (int b = 0; b < 10; ++b) {
						if (!strcmp(tok, BUTTONS[b])) {
							bits |= 1u << b;
						}
					}
				}
				touchScript[touchScriptCount].wait = w;
				touchScript[touchScriptCount].px = TOUCH_SCRIPT_KEY;
				touchScript[touchScriptCount].py = frames;
				snprintf(touchScript[touchScriptCount].typed, sizeof(touchScript[0].typed), "%u", (unsigned) bits);
				++touchScriptCount;
			}
		} else if (line[0] != '#' && sscanf(line, "%d %7s %n", &w, word, &consumed) == 2 && (!strcmp(word, "type") || !strcmp(word, "lua"))) {
			touchScript[touchScriptCount].wait = w;
			touchScript[touchScriptCount].px = !strcmp(word, "lua") ? TOUCH_SCRIPT_LUA : TOUCH_SCRIPT_TYPE;
			snprintf(touchScript[touchScriptCount].typed, sizeof(touchScript[0].typed), "%s", line + consumed);
			touchScript[touchScriptCount].typed[strcspn(touchScript[touchScriptCount].typed, "\r\n")] = 0;
			++touchScriptCount;
		} else if (line[0] != '#' && sscanf(line, "%d %7s", &w, word) == 2 && (!strcmp(word, "dump") || !strcmp(word, "screen"))) {
			touchScript[touchScriptCount].wait = w;
			touchScript[touchScriptCount].px = -1; // -1 = dump; py: 0 = tracker canvas, 1 = whole bottom screen
			touchScript[touchScriptCount].py = !strcmp(word, "screen");
			++touchScriptCount;
		} else if (line[0] != '#' && sscanf(line, "%d %d %d", &w, &x, &y) == 3) {
			touchScript[touchScriptCount].wait = w;
			touchScript[touchScriptCount].px = x;
			touchScript[touchScriptCount].py = y;
			++touchScriptCount;
		}
	}
	fclose(f);
	snprintf(line, sizeof(line), "[host] touch-script: %d taps", touchScriptCount);
	_log(NULL, line);
}

// Advances the script by one frame; returns true while a scripted touch is held.
static bool _scriptedTouch(int* px, int* py) {
	if (touchScriptIndex >= touchScriptCount) {
		return false;
	}
	int wait = touchScript[touchScriptIndex].wait;
	++touchScriptTimer;
	if (touchScriptTimer <= wait) {
		return false;
	}
	*px = touchScript[touchScriptIndex].px;
	*py = touchScript[touchScriptIndex].py;
	if (*px == TOUCH_SCRIPT_KEY) {
		scriptedKeys = (uint32_t) strtoul(touchScript[touchScriptIndex].typed, NULL, 10);
		scriptedKeyFrames = *py;
		char line[80];
		snprintf(line, sizeof(line), "[host] touch-script key 0x%03X for %d frames", (unsigned) scriptedKeys, scriptedKeyFrames);
		_log(NULL, line);
		++touchScriptIndex;
		touchScriptTimer = 0;
		return false;
	}
	if (*px == TOUCH_SCRIPT_LUA) {
		char line[300];
		snprintf(line, sizeof(line), "[host] touch-script lua: %s", touchScript[touchScriptIndex].typed);
		_log(NULL, line);
		ironmonScriptRunString(script, touchScript[touchScriptIndex].typed);
		++touchScriptIndex;
		touchScriptTimer = 0;
		return false;
	}
	if (*px == TOUCH_SCRIPT_TYPE) {
		snprintf(scriptedTyping, sizeof(scriptedTyping), "%s", touchScript[touchScriptIndex].typed);
		scriptedTypingQueued = true;
		++touchScriptIndex;
		touchScriptTimer = 0;
		return false;
	}
	if (*px < 0) {
		static int shots = 0;
		char path[48];
		snprintf(path, sizeof(path), "/ironmon/shot-%d.png", ++shots);
		if (touchScript[touchScriptIndex].py) {
			ironmonGuiRequestScreenDump(path);
		} else {
			ironmonGuiDumpCanvas(path);
		}
		++touchScriptIndex;
		touchScriptTimer = 0;
		return false;
	}
	if (touchScriptTimer == wait + 1) {
		char line[80];
		snprintf(line, sizeof(line), "[host] touch-script tap %d at (%d, %d)", touchScriptIndex + 1, *px, *py);
		_log(NULL, line);
	}
	if (touchScriptTimer >= wait + TOUCH_SCRIPT_HOLD) {
		++touchScriptIndex;
		touchScriptTimer = 0;
	}
	return true;
}

// ---- touch strip. A button either presses a tracker control (Options.CONTROLS name) for the tracker only, or
// runs one tracker action directly (Lua). Enabled only when the tracker would act on it, so a tap never looks
// ignored without a reason.
// Mark stat is an action, not an R press: R is also the tracker's default Info shortcut, so pressing it would open
// the info screen as well (Kol's call, 2026-12-20: the button does only what its label says). It calls the
// same function the R handler calls (Input.lua: Input.StatHighlighter:markSelectedStat()).
static const struct {
	const char* label;
	const char* control; // NULL = use action
	const char* action;  // Lua chunk run when tapped
	const char* check;   // Lua chunk: true when the button does something
} STRIP[IRONMON_STRIP_BUTTONS] = {
	{ "Toggle\nview", "Toggle view", NULL, "return Battle.inActiveBattle() == true" },
	// Stat marking is off when the tracker shows real stats (un-randomized stats or Open Book mode); see
	// PokemonData.canShowUnknownStats and Input.StatHighlighter.
	{ "Cycle\nstat", "Cycle through stats", NULL,
	  "return Battle.inActiveBattle() == true and not Battle.isViewingOwn and Program.currentScreen == TrackerScreen"
	  " and not PokemonData.canShowUnknownStats()" },
	{ "Mark\nstat", NULL, "Input.StatHighlighter:markSelectedStat() return true",
	  "return Battle.inActiveBattle() == true and Program.currentScreen == TrackerScreen"
	  " and Input.StatHighlighter:isActive() and not PokemonData.canShowUnknownStats()" },
	// Team page (Kol, 2026-12-20): swaps the tracker area to the Team View party grid and back (host-side, see
	// gui-citro.c). Only shown while the tracker's own Show Team View option is on.
	{ "Team", NULL, NULL, "return Options['Show Team View'] == true" },
	// New run (Kol, 2026-12-20: with a Yes/No confirm). Uses the tracker's own prompt
	// (QuickloadScreen.loadNextSeedPrompt, the settings screen's New Run button) when a New Run profile is active;
	// that prompt does nothing without one, so otherwise the same dialog is built here. Yes sets
	// Main.loadNextSeed, exactly what the A+B+Start combo does.
	{ "New\nrun", NULL,
	  "if QuickloadScreen.getActiveProfile() ~= nil then QuickloadScreen.loadNextSeedPrompt() else"
	  " local form = ExternalUI.BizForms.createForm('Activate A New Run?', 280, 150)"
	  " form:createLabel(Options['Use premade ROMs'] and 'Load the next seed?' or 'Create a new game?', 15, 10)"
	  " form:createButton(Resources.AllScreens.Yes, 55, 70, function() form:destroy() Main.loadNextSeed = true end)"
	  " form:createButton(Resources.AllScreens.No, 145, 70, function() form:destroy() end)"
	  " end return true",
	  "return (Options['Generate ROM each time'] == true or Options['Use premade ROMs'] == true)"
	  " and not Main.loadNextSeed" },
};
#define STRIP_TEAM 3
static int stripVisible[IRONMON_STRIP_BUTTONS]; // STRIP index of each shown button, top to bottom
static int stripCount = 0;
static int stripChecks[IRONMON_STRIP_BUTTONS];
static int stripActions[IRONMON_STRIP_BUTTONS];
static bool stripEnabled[IRONMON_STRIP_BUTTONS];
static int stripPressed = -1;
static bool stripWasTouching = false;

// Shown-button index under bottom-screen y, or -1
static int _stripButtonAt(int py) {
	if (stripCount <= 0) {
		return -1;
	}
	int h = 240 / stripCount;
	int i = py / h;
	return i >= 0 && i < stripCount ? i : -1;
}

static bool mouseDown = false;
static bool touchDown = false; // raw touch, bottom-screen pixels (for pop-ups)
static int touchX = 0, touchY = 0;
static bool formsActive = false; // a forms.* pop-up owns the touch screen (from last frame)

// Called once per frame before the tracker runs, so a scripted tap lasts exactly TOUCH_SCRIPT_HOLD frames.
// What the tracker is showing (screen + the Pokemon/move it describes): compared across a Team page tap
#define TEAM_TAP_STATE "tostring(Program.currentScreen) .. '|' .. tostring(InfoScreen and InfoScreen.infoLookup)"
static int teamTapCheck = -1;
static bool teamTapActive = false;
static int newRunFlagCheck = -1;
static bool newRunFlag = false;

static void _updateMouse(void) {
	int px = 0, py = 0;
	bool touching = _scriptedTouch(&px, &py);
	if (!touching && (hidKeysHeld() & KEY_TOUCH)) {
		touchPosition pos;
		hidTouchRead(&pos);
		px = pos.px;
		py = pos.py;
		touching = true;
	}
	touchDown = touching;
	if (touching) {
		touchX = px;
		touchY = py;
	}
	float trackerW = IRONMON_TRACKER_W * IRONMON_TRACKER_SCALE, trackerH = IRONMON_TRACKER_H * IRONMON_TRACKER_SCALE;
	mouseDown = !formsActive && touching && px < trackerW && py < trackerH;

	// Strip: press fires on touch-down (like a GBA button), highlight while held.
	bool onStrip = !formsActive && touching && px >= IRONMON_STRIP_X;
	int i;
	for (i = 0; i < IRONMON_STRIP_BUTTONS; ++i) {
		stripEnabled[i] = ironmonScriptCallBool(script, stripChecks[i]);
	}
	// Timing aid: log the moment a New Run is requested (strip Yes, settings button or A+B+Start all set this flag)
	bool flag = newRunFlagCheck >= 0 && ironmonScriptCallBool(script, newRunFlagCheck);
	if (flag && !newRunFlag) {
		_log(NULL, "[host] New Run requested (Main.loadNextSeed set)");
	}
	newRunFlag = flag;
	stripCount = 0;
	for (i = 0; i < IRONMON_STRIP_BUTTONS; ++i) {
		if (i != STRIP_TEAM || stripEnabled[i]) {
			stripVisible[stripCount++] = i;
		}
	}
	if (!stripEnabled[STRIP_TEAM] && ironmonGuiTeamPage()) { // option switched off while the Team page was up
		ironmonGuiSetTeamPage(false);
		ironmonScriptRunString(script, "Program.redraw(true)");
	}
	stripPressed = onStrip ? _stripButtonAt(py) : -1;
	int pressed = stripPressed >= 0 ? stripVisible[stripPressed] : -1;
	if (onStrip && !stripWasTouching && pressed >= 0 && stripEnabled[pressed]) {
		if (pressed == STRIP_TEAM) {
			ironmonGuiSetTeamPage(!ironmonGuiTeamPage());
			ironmonScriptRunString(script, "Program.redraw(true)");
		} else if (STRIP[pressed].control) {
			ironmonScriptPressControl(script, STRIP[pressed].control);
		} else {
			ironmonScriptCallBool(script, stripActions[pressed]);
		}
	}
	stripWasTouching = touching;
	// A tap on the Team page that opens something (e.g. a party member's info screen) happens on the tracker page,
	// which the Team page hides; on PC it shows beside Team View. So when the tap changed the tracker's screen,
	// switch back to the tracker page to show it.
	if (teamTapCheck >= 0 && !touching && teamTapActive) {
		teamTapActive = false;
		if (ironmonGuiTeamPage() && ironmonScriptCallBool(script, teamTapCheck)) {
			ironmonGuiSetTeamPage(false);
			ironmonScriptRunString(script, "Program.redraw(true)");
		}
	}
	if (mouseDown && ironmonGuiTeamPage()) {
		mouseDown = ironmonGuiTeamPoint(px, py, &mouseX, &mouseY);
		if (mouseDown && !teamTapActive) {
			teamTapActive = true;
			ironmonScriptRunString(script, "__ironmon_team_view = " TEAM_TAP_STATE);
		}
	} else if (mouseDown) {
		mouseX = IRONMON_TRACKER_ORIGIN_X + (int) (px / IRONMON_TRACKER_SCALE);
		mouseY = (int) (py / IRONMON_TRACKER_SCALE);
	}
}

static bool _mouse(void* ctx, int* x, int* y) {
	UNUSED(ctx);
	*x = mouseX;
	*y = mouseY;
	return mouseDown;
}

static void _log(void* ctx, const char* line) {
	if (!logFile) {
		return;
	}
	// frame number, then seconds since the first log line (wall clock, for timing slow steps on hardware)
	static uint64_t t0 = 0;
	uint64_t now = osGetTime();
	if (!t0) {
		t0 = now;
	}
	fprintf(logFile, "[%lu %.1fs] %s\n", (unsigned long) _frameCount(ctx), (double) (now - t0) / 1000.0, line);
	fflush(logFile);
}
static void _guiLog(const char* line) {
	_log(NULL, line);
}

// BizHawk reports the ROM's file name without folder or extension for unknown/randomized ROMs.
static void _setRomName(const char* path) {
	romName[0] = '\0';
	if (!path) {
		return;
	}
	const char* base = strrchr(path, '/');
	base = base ? base + 1 : path;
	snprintf(romName, sizeof(romName), "%s", base);
	char* dot = strrchr(romName, '.');
	if (dot) {
		*dot = '\0';
	}
}

// SHA-1 of the ROM *file*, like BizHawk. mGBA's core checksum gave a different value once the
// game had been running (2026-12-19), and the tracker relies on this being stable per ROM.
static void _setRomHash(struct mCore* core, const char* path) {
	uint8_t sha1[20];
	memset(sha1, 0, sizeof(sha1));
	FILE* f = path ? fopen(path, "rb") : NULL;
	if (f) {
		static uint8_t buffer[0x8000];
		struct SHA1Context ctx;
		sha1Init(&ctx);
		size_t n;
		while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) {
			sha1Update(&ctx, buffer, n);
		}
		fclose(f);
		sha1Finalize(sha1, &ctx);
	} else {
		core->checksum(core, sha1, mCHECKSUM_SHA1); // no path known: best effort
	}
	int i;
	for (i = 0; i < 20; ++i) {
		snprintf(&romHash[i * 2], 3, "%02X", sha1[i]);
	}
}

// ---------------------------------------------------------------- ROM switching + save states (New Run)

static char currentRom[PATH_MAX];
static char pendingRom[PATH_MAX];
static bool romPending = false;

static bool _openRom(void* ctx, const char* path) {
	UNUSED(ctx);
	struct stat st;
	if (stat(path, &st) != 0 || st.st_size < 0xC0) { // smaller than a GBA header: not a ROM
		return false;
	}
	snprintf(pendingRom, sizeof(pendingRom), "%s", path);
	romPending = true;
	return true;
}

const char* ironmonTrackerTakeRomSwitch(void) {
	if (!romPending) {
		return NULL;
	}
	romPending = false;
	return pendingRom;
}

const char* ironmonTrackerCurrentRom(void) {
	return currentRom[0] ? currentRom : NULL;
}

void ironmonTrackerRomSwitched(struct mCore* core, const char* path, bool ok) {
	char line[PATH_MAX + 48];
	snprintf(line, sizeof(line), "[host] rom switch to %s %s", path, ok ? "ok" : "FAILED");
	_log(NULL, line);
	if (ok) {
		_memRemove(NULL, 0); // BizHawk's memory states belong to the old core: gone after client.openrom
		hostCore = core;
		snprintf(currentRom, sizeof(currentRom), "%s", path);
		_setRomName(path);
		_setRomHash(core, path);
		FILE* f = fopen(IRONMON_CURRENT_ROM_FILE, "w"); // so the next launch resumes this seed
		if (f) {
			fputs(path, f);
			fclose(f);
		}
		char code[5];
		if (ironmonRomCode(path, code)) {
			ironmonGameSetCurrentSeed(code, path); // per game, for the launch picker
		}
	}
	if (script) {
		ironmonScriptRomSwitched(script, ok);
	}
}

static bool _saveState(void* ctx, const char* path) {
	UNUSED(ctx);
	if (!hostCore) {
		return false;
	}
	struct VFile* vf = VFileOpen(path, O_CREAT | O_TRUNC | O_WRONLY);
	if (!vf) {
		return false;
	}
	bool ok = mCoreSaveStateNamed(hostCore, vf, SAVESTATE_SAVEDATA | SAVESTATE_RTC | SAVESTATE_METADATA);
	vf->close(vf);
	return ok;
}

static bool _loadState(void* ctx, const char* path) {
	UNUSED(ctx);
	if (!hostCore) {
		return false;
	}
	struct VFile* vf = VFileOpen(path, O_RDONLY);
	if (!vf) {
		return false;
	}
	bool ok = mCoreLoadStateNamed(hostCore, vf, SAVESTATE_RTC);
	vf->close(vf);
	return ok;
}

// memorysavestate.*: snapshots in memory (no screenshot/metadata, to keep each one small). The tracker keeps at most
// ~12 (10 Time Machine restore points, the battle-start state, a crash-recovery undo); 16 slots is a hard cap.
#define MEM_STATES 16
static struct {
	int id;
	struct VFile* vf;
} memStates[MEM_STATES];
static int memStateNextId = 1;

static void _memRemove(void* ctx, int id) {
	UNUSED(ctx);
	for (int i = 0; i < MEM_STATES; ++i) {
		if (memStates[i].vf && (id == 0 || memStates[i].id == id)) {
			memStates[i].vf->close(memStates[i].vf);
			memStates[i].vf = NULL;
			memStates[i].id = 0;
		}
	}
}

static int _memSave(void* ctx) {
	UNUSED(ctx);
	if (!hostCore) {
		return 0;
	}
	int slot = -1;
	for (int i = 0; i < MEM_STATES && slot < 0; ++i) {
		if (!memStates[i].vf) {
			slot = i;
		}
	}
	if (slot < 0) {
		_log(NULL, "[host] memory state: all slots in use");
		return 0;
	}
	struct VFile* vf = VFileMemChunk(NULL, 0);
	if (!vf) {
		return 0;
	}
	if (!mCoreSaveStateNamed(hostCore, vf, SAVESTATE_SAVEDATA | SAVESTATE_RTC)) {
		vf->close(vf);
		return 0;
	}
	memStates[slot].vf = vf;
	memStates[slot].id = memStateNextId++;
	static bool logged = false;
	if (!logged) {
		char line[96];
		snprintf(line, sizeof(line), "[host] memory state #%d saved (%ld KB)", memStates[slot].id, (long) (vf->size(vf) >> 10));
		_log(NULL, line);
		logged = true;
	}
	return memStates[slot].id;
}

static bool _memLoad(void* ctx, int id) {
	UNUSED(ctx);
	if (!hostCore) {
		return false;
	}
	for (int i = 0; i < MEM_STATES; ++i) {
		if (memStates[i].vf && memStates[i].id == id) {
			struct VFile* vf = memStates[i].vf;
			vf->seek(vf, 0, SEEK_SET);
			return mCoreLoadStateNamed(hostCore, vf, SAVESTATE_SAVEDATA | SAVESTATE_RTC);
		}
	}
	return false;
}

// One-time setup for New Run ("Generate ROM each time"): the official rules boost a clean ROM once (levels +6%), and
// that boosted ROM is the Source ROM every Kaizo seed is made from. If the tracker's quickload folder has no ROM yet
// but /ironmon/boot.gba (the player's clean ROM) and the shipped boost settings exist, make it here with the native
// randomizer, exactly as "java -jar PokeRandoZX.jar cli -s <boost> -i boot.gba -o <Source ROM>" would.
#define IRONMON_QUICKLOAD_DIR "/ironmon/Ironmon-Tracker/quickload"
#define IRONMON_BOOT_ROM "/ironmon/boot.gba"
#define IRONMON_BOOST_SETTINGS "/ironmon/setup/Emerald Boost (official).rnqs"
#define IRONMON_SOURCE_ROM IRONMON_QUICKLOAD_DIR "/Emerald Kaizo Source.gba"
#define IRONMON_SETUP_DIR "/ironmon/setup"

// Boosted Source ROM of a game that uses the Emerald boost step (Emerald, and Ruby/Sapphire on Emerald settings).
// Emerald's stays in the tracker's quickload folder (older installs); the others live in /ironmon/setup.
static bool _boostedSourcePath(int kind, char* out, size_t n) {
	if (kind == IRONMON_GAME_EMERALD) {
		snprintf(out, n, "%s", IRONMON_SOURCE_ROM);
		return true;
	}
	if (kind == IRONMON_GAME_RUBY || kind == IRONMON_GAME_SAPPHIRE) {
		snprintf(out, n, IRONMON_SETUP_DIR "/%s Kaizo Source.gba", ironmonGameTitle(kind));
		return true;
	}
	return false;
}

static void _prepareSourceRom(const char* romPath) {
	char code[5];
	if (!romPath || !ironmonRomCode(romPath, code)) {
		return;
	}
	int kind = ironmonGameKind(code);
	char source[256];
	struct stat st;
	if (!_boostedSourcePath(kind, source, sizeof(source)) || stat(source, &st) == 0 || stat(IRONMON_BOOST_SETTINGS, &st) != 0) {
		return;
	}
	if (kind == IRONMON_GAME_EMERALD) {
		// older installs: any ROM already in the quickload folder is the Emerald Source ROM
		DIR* dir = opendir(IRONMON_QUICKLOAD_DIR);
		if (!dir) return;
		bool hasRom = false;
		struct dirent* e;
		while ((e = readdir(dir))) {
			size_t len = strlen(e->d_name);
			if (len > 4 && !strcasecmp(e->d_name + len - 4, ".gba")) hasRom = true;
		}
		closedir(dir);
		if (hasRom) return;
	}
	// the player's clean ROM of this game: /ironmon/boot.gba or one in /ironmon/games
	struct IronmonGame games[IRONMON_GAMES_MAX];
	int n = ironmonGamesList(games, IRONMON_GAMES_MAX);
	const char* clean = NULL;
	for (int i = 0; i < n && !clean; ++i) {
		if (!strcmp(games[i].code, code)) clean = games[i].path;
	}
	if (!clean) {
		return;
	}
	char line0[400];
	snprintf(line0, sizeof(line0), "[host] setup: making the %s New Run Source ROM from %s (official Emerald boost settings, one time)",
	         ironmonGameTitle(kind), clean);
	_log(NULL, line0);
	const char* const argv[] = { "-s", IRONMON_BOOST_SETTINGS, "-i", clean, "-o", source };
	char* out = NULL;
	char* err = NULL;
	int64_t seed = 0;
	uint32_t ms = 0, phase[4];
	int rc = ironmonRandomize(6, argv, &out, &err, &seed, &ms, phase);
	char line[600];
	if (rc == 0) {
		snprintf(line, sizeof(line), "[host] setup: Source ROM ready (seed %lld, %u ms): %s", (long long) seed, (unsigned) ms, source);
	} else {
		snprintf(line, sizeof(line), "[host] setup: boost FAILED (exit %d): %.400s", rc, err ? err : "");
	}
	_log(NULL, line);
	free(out);
	free(err);
}

// Per-game New Run profile (Kol, 2026-12-20: game picker). Once the tracker has initialized, the booted game's
// profile is selected, or created the way the tracker's own "Add New Profile" does (QuickloadScreen.IProfile +
// addUpdateProfile), so New Run makes seeds of the game being played. Games without a verified New Run (Ruby,
// Sapphire, others) get no active profile: the tracker then reports that no New Run method is set up.
#define IRONMON_JAR IRONMON_QUICKLOAD_DIR "/PokeRandoZX.jar"
static int gameSetupCheck = -1;

static void _luaQuote(char* out, size_t n, const char* in) {
	size_t o = 0;
	if (o + 1 < n) out[o++] = '"';
	for (; *in && o + 3 < n; ++in) {
		if (*in == '"' || *in == '\\') out[o++] = '\\';
		out[o++] = *in;
	}
	if (o + 1 < n) out[o++] = '"';
	out[o] = '\0';
}

static void _prepareGameSetup(const char* romPath) {
	gameSetupCheck = -1;
	char code[5];
	if (!romPath || !ironmonRomCode(romPath, code)) {
		return;
	}
	int kind = ironmonGameKind(code);
	const char* profile = ironmonGameProfileName(kind);
	char rom[256] = "", settings[256] = "";
	if (kind == IRONMON_GAME_EMERALD) {
		snprintf(rom, sizeof(rom), "%s", IRONMON_SOURCE_ROM);
		snprintf(settings, sizeof(settings), IRONMON_QUICKLOAD_DIR "/%s.rnqs", profile);
	} else if (kind == IRONMON_GAME_RUBY || kind == IRONMON_GAME_SAPPHIRE) {
		_boostedSourcePath(kind, rom, sizeof(rom));
		snprintf(settings, sizeof(settings), IRONMON_SETUP_DIR "/%s.rnqs", profile);
		struct stat st;
		if (stat(rom, &st) != 0 || stat(settings, &st) != 0) {
			profile = NULL; // boost or settings missing: play + track only
		}
	} else if (profile) {
		struct IronmonGame games[IRONMON_GAMES_MAX];
		int n = ironmonGamesList(games, IRONMON_GAMES_MAX);
		for (int i = 0; i < n && !rom[0]; ++i) {
			if (!strcmp(games[i].code, code)) snprintf(rom, sizeof(rom), "%s", games[i].path);
		}
		snprintf(settings, sizeof(settings), IRONMON_SETUP_DIR "/%s.rnqs", profile);
		struct stat st;
		if (!rom[0] || stat(settings, &st) != 0) {
			profile = NULL; // no clean ROM or settings file for it: play + track only
		}
	}
	char qName[96], qRom[300], qSettings[300], qJar[160];
	_luaQuote(qName, sizeof(qName), profile ? profile : "");
	_luaQuote(qRom, sizeof(qRom), rom);
	_luaQuote(qSettings, sizeof(qSettings), settings);
	_luaQuote(qJar, sizeof(qJar), IRONMON_JAR);
	char code2[3000];
	snprintf(code2, sizeof(code2),
	         "if not (Main and Main.hasRunOnce and QuickloadScreen and QuickloadScreen.Profiles and Options) then return false end\n"
	         "local name, rom, settings, jar = %s, %s, %s, %s\n"
	         "if name == '' then\n"
	         "  if (Options['Active Profile'] or '') ~= '' or Options['Generate ROM each time'] or Options['Use premade ROMs'] then\n"
	         "    Options['Active Profile'] = '' Options['Generate ROM each time'] = false Options['Use premade ROMs'] = false\n"
	         "    Main.SaveSettings(true)\n"
	         "  end\n"
	         "  return true\n"
	         "end\n"
	         "local found\n"
	         "for _, p in pairs(QuickloadScreen.Profiles) do if p.Name == name then found = p break end end\n"
	         "if not found then\n"
	         "  found = QuickloadScreen.IProfile:new({ Name = name, Mode = QuickloadScreen.Modes.GENERATE,\n"
	         "    GameOverCondition = Options['Game Over condition'], LastUsedDate = os.time() })\n"
	         "  found.Paths.Settings, found.Paths.Jar, found.Paths.Rom = settings, jar, rom\n"
	         "  QuickloadScreen.addUpdateProfile(found, true)\n"
	         "  print('> New Run profile created: ' .. name)\n"
	         "elseif QuickloadScreen.getActiveProfile() ~= found then\n"
	         "  QuickloadScreen.setActiveProfile(found)\n"
	         "  print('> New Run profile selected: ' .. name)\n"
	         "end\n"
	         "return true\n",
	         qName, qRom, qSettings, qJar);
	gameSetupCheck = ironmonScriptCompile(script, code2);
}

// ---- Profile pre-selection (Kol, 2026-12-20: "Incorrect ROM loaded" on a game switch). The tracker checks the
// loaded ROM against the ACTIVE New Run profile's last ROM and notes while it starts, before _prepareGameSetup can
// switch profiles. So the booted game's profile is written into Settings.ini first: [tracker] Active_Profile (+ New
// Run mode) and [config] Randomizer_JAR / Source_ROM / Settings_File, exactly what QuickloadScreen.setActiveProfile
// saves. A game without a profile yet starts with none active (nothing to mismatch); _prepareGameSetup creates it.
#define IRONMON_TRACKER_SETTINGS "/ironmon/Ironmon-Tracker/Settings.ini"
#define IRONMON_PROFILES_JSON "/ironmon/Ironmon-Tracker/ironmon_tracker/NewRunProfiles.json"

static char* _readAll(const char* path, size_t* len) {
	FILE* f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	char* b = n >= 0 ? malloc((size_t) n + 1) : NULL;
	if (b && fread(b, 1, (size_t) n, f) != (size_t) n) {
		free(b);
		b = NULL;
	}
	fclose(f);
	if (b) {
		b[n] = '\0';
		if (len) *len = (size_t) n;
	}
	return b;
}

// Copies the JSON string value of "key" found in [from, to) into out. False if absent.
static bool _jsonString(const char* from, const char* to, const char* key, char* out, size_t n) {
	char pat[48];
	snprintf(pat, sizeof(pat), "\"%s\":\"", key);
	const char* p = strstr(from, pat);
	if (!p || p >= to) return false;
	p += strlen(pat);
	size_t o = 0;
	for (; *p && *p != '"' && o + 1 < n; ++p) {
		if (*p == '\\' && p[1]) ++p; // JSON escapes in paths: \" \\ \/
		out[o++] = *p;
	}
	out[o] = '\0';
	return true;
}

// Finds the profile named `name`; fills its GUID and paths. The profile object is the one enclosing the Name field.
static bool _findProfile(const char* json, const char* name, char* guid, char* jar, char* rom, char* settings, size_t n) {
	char pat[160];
	snprintf(pat, sizeof(pat), "\"Name\":\"%s\"", name);
	const char* hit = strstr(json, pat);
	if (!hit) return false;
	int depth = 0;
	const char* start = hit;
	for (; start > json; --start) { // back to the '{' that opens this profile object
		if (*start == '}') ++depth;
		else if (*start == '{') {
			if (depth == 0) break;
			--depth;
		}
	}
	const char* end = hit;
	for (depth = 0; *end; ++end) { // forward to its closing '}'
		if (*end == '{') ++depth;
		else if (*end == '}') {
			if (depth == 0) break;
			--depth;
		}
	}
	if (*start != '{' || !*end) return false;
	if (!_jsonString(start, end, "GUID", guid, n)) return false;
	if (!_jsonString(start, end, "Jar", jar, n)) jar[0] = '\0';
	if (!_jsonString(start, end, "Rom", rom, n)) rom[0] = '\0';
	if (!_jsonString(start, end, "Settings", settings, n)) settings[0] = '\0';
	return true;
}

// Sets key=value inside [section] of an INI text (CRLF kept as found); returns a new malloc'd text.
static char* _iniSet(char* text, const char* section, const char* key, const char* value) {
	size_t tl = strlen(text), kl = strlen(key);
	char head[48];
	snprintf(head, sizeof(head), "[%s]", section);
	char* sec = strstr(text, head);
	if (!sec) return text;
	char* p = strchr(sec, '\n');
	p = p ? p + 1 : text + tl;
	char* insertAt = p;
	while (*p && *p != '[') {
		char* eol = strchr(p, '\n');
		char* next = eol ? eol + 1 : p + strlen(p);
		if (!strncmp(p, key, kl) && p[kl] == '=') { // replace this line's value
			char* valEnd = eol ? (eol > p && eol[-1] == '\r' ? eol - 1 : eol) : next;
			size_t newLen = tl - (size_t) (valEnd - (p + kl + 1)) + strlen(value);
			char* out = malloc(newLen + 1);
			if (!out) return text;
			size_t pre = (size_t) (p + kl + 1 - text);
			memcpy(out, text, pre);
			strcpy(out + pre, value);
			strcat(out, valEnd);
			free(text);
			return out;
		}
		insertAt = next;
		p = next;
	}
	// not there: add "key=value" at the end of the section
	bool crlf = strstr(text, "\r\n") != NULL;
	size_t add = kl + 1 + strlen(value) + (crlf ? 2 : 1);
	char* out = malloc(tl + add + 1);
	if (!out) return text;
	size_t pre = (size_t) (insertAt - text);
	memcpy(out, text, pre);
	sprintf(out + pre, "%s=%s%s", key, value, crlf ? "\r\n" : "\n");
	strcat(out, insertAt);
	free(text);
	return out;
}

static void _preselectProfile(const char* romPath) {
	char code[5];
	if (!romPath || !ironmonRomCode(romPath, code)) return;
	const char* name = ironmonGameProfileName(ironmonGameKind(code));
	char* ini = _readAll(IRONMON_TRACKER_SETTINGS, NULL);
	if (!ini) return; // fresh install: the tracker writes its defaults; _prepareGameSetup does the rest
	char* json = _readAll(IRONMON_PROFILES_JSON, NULL);
	char guid[64] = "", jar[256], rom[256], settings[256];
	bool found = name && json && _findProfile(json, name, guid, jar, rom, settings, sizeof(rom));
	free(json);
	char line[400];
	if (found) {
		ini = _iniSet(ini, "tracker", "Active_Profile", guid);
		ini = _iniSet(ini, "tracker", "Generate_ROM_each_time", "true");
		ini = _iniSet(ini, "tracker", "Use_premade_ROMs", "false");
		ini = _iniSet(ini, "config", "Randomizer_JAR", jar);
		ini = _iniSet(ini, "config", "Source_ROM", rom);
		ini = _iniSet(ini, "config", "Settings_File", settings);
		snprintf(line, sizeof(line), "[host] New Run profile preselected: %s", name);
	} else {
		ini = _iniSet(ini, "tracker", "Active_Profile", "");
		snprintf(line, sizeof(line), "[host] no New Run profile yet for this game; none active at startup");
	}
	FILE* f = fopen(IRONMON_TRACKER_SETTINGS, "wb");
	if (f) {
		fputs(ini, f);
		fclose(f);
	}
	free(ini);
	_log(NULL, line);
}

void ironmonTrackerStart(struct mCore* core, const char* romPath) {
	ironmonTrackerStop();
	if (!logFile) {
		logFile = fopen(IRONMON_HOST_LOG, "w");
	}
	FILE* check = fopen(IRONMON_TRACKER_SCRIPT, "r");
	if (!check) {
		hostCore = core;
		_log(NULL, "[host] tracker not found at " IRONMON_TRACKER_SCRIPT "; running without it");
		hostCore = NULL;
		return;
	}
	fclose(check);
	_prepareSourceRom(romPath);
	_preselectProfile(romPath);

	hostCore = core;
	_setRomName(romPath);
	_setRomHash(core, romPath);
	snprintf(currentRom, sizeof(currentRom), "%s", romPath ? romPath : "");
	romPending = false;
	ironmonGuiInit(_guiLog);
	ironmonGuiReset();
	ironmonGuiSetEnabled(true);

	const struct IronmonHost host = {
		.ctx = NULL,
		.read8 = _read8,
		.read16 = _read16,
		.read32 = _read32,
		.write8 = _write8,
		.write16 = _write16,
		.write32 = _write32,
		.frameCount = _frameCount,
		.romName = _romName,
		.romHash = _romHash,
		.log = _log,
		.gbaKeys = _gbaKeys,
		.mouse = _mouse,
		.gui = ironmonGuiBackend(),
		.openRom = _openRom,
		.saveState = _saveState,
		.loadState = _loadState,
		.memSave = _memSave,
		.memLoad = _memLoad,
		.memRemove = _memRemove,
	};
	script = ironmonScriptCreate(&host);
	if (!script) {
		_log(NULL, "[host] could not create Lua state");
		hostCore = NULL;
		return;
	}
	_log(NULL, "[host] starting tracker");
	char line[320];
	snprintf(line, sizeof(line), "[host] rom name '%s', sha1 %s", romName, romHash);
	_log(NULL, line);
	_loadTouchScript();
	int i;
	ironmonGuiSetTeamPage(false);
	stripCount = 0;
	_prepareGameSetup(romPath);
	newRunFlagCheck = ironmonScriptCompile(script, "return Main ~= nil and Main.loadNextSeed == true");
	teamTapCheck = ironmonScriptCompile(script, "return __ironmon_team_view ~= nil and " TEAM_TAP_STATE " ~= __ironmon_team_view");
	teamTapActive = false;
	newRunFlag = false;
	for (i = 0; i < IRONMON_STRIP_BUTTONS; ++i) {
		stripChecks[i] = ironmonScriptCompile(script, STRIP[i].check);
		stripActions[i] = STRIP[i].action ? ironmonScriptCompile(script, STRIP[i].action) : -1;
		stripEnabled[i] = false;
	}
	ironmonScriptLoadFile(script, IRONMON_TRACKER_SCRIPT);
}

void ironmonTrackerFrame(void) {
	if (script && hostCore && gameSetupCheck >= 0 && ironmonScriptCallBool(script, gameSetupCheck)) {
		gameSetupCheck = -1; // done (it waits for the tracker to finish initializing)
	}
	if (script && hostCore) {
		ironmonGuiDebugDump(); // no-op unless /ironmon/dump-canvas exists
		_updateMouse();
		ironmonScriptFrame(script);
		formsActive = ironmonScriptFormsFrame(script, touchDown, touchX, touchY);
		ironmonGuiEndFrame(); // finish this frame's canvas drawing, give the GPU back to mGBA
	}
}

void ironmonTrackerStrip(struct IronmonStripState* out) {
	int i;
	for (i = 0; i < stripCount; ++i) {
		int k = stripVisible[i];
		out->labels[i] = k == STRIP_TEAM && ironmonGuiTeamPage() ? "Tracker" : STRIP[k].label;
		out->enabled[i] = script && stripEnabled[k];
	}
	out->count = stripCount;
	out->pressed = stripPressed;
	out->visible = script != NULL && !formsActive;
}

uint32_t ironmonTrackerScriptedGameKeys(void) {
	if (scriptedKeyFrames <= 0) {
		return 0;
	}
	--scriptedKeyFrames;
	return scriptedKeys;
}

void ironmonTrackerPollKeyboard(void) {
	if (!script || !hostCore) {
		return;
	}
	struct IronmonKeyboardRequest req;
	if (!ironmonScriptTakeKeyboardRequest(script, &req)) {
		return;
	}
	if (scriptedTypingQueued) { // touch-script testing aid
		scriptedTypingQueued = false;
		char line[128];
		snprintf(line, sizeof(line), "[host] keyboard (scripted): '%s'", scriptedTyping);
		_log(NULL, line);
		ironmonScriptKeyboardDone(script, scriptedTyping);
		return;
	}
	SwkbdState swkbd;
	swkbdInit(&swkbd, req.numeric ? SWKBD_TYPE_NUMPAD : SWKBD_TYPE_NORMAL, 2, req.maxLength > 0 ? req.maxLength : -1);
	swkbdSetValidation(&swkbd, SWKBD_ANYTHING, 0, 0); // empty text is a valid answer (clears a field)
	swkbdSetInitialText(&swkbd, req.initial);
	if (req.hint[0]) {
		swkbdSetHintText(&swkbd, req.hint);
	}
	if (req.multiline) {
		swkbdSetFeatures(&swkbd, SWKBD_MULTILINE);
	}
	static char out[IRONMON_KEYBOARD_TEXT_MAX];
	out[0] = 0;
	SwkbdButton button = swkbdInputText(&swkbd, out, sizeof(out));
	ironmonScriptKeyboardDone(script, button == SWKBD_BUTTON_CONFIRM ? out : NULL);
}

void ironmonTrackerStop(void) {
	if (!script) {
		return;
	}
	_log(NULL, "[host] stopping tracker");
	_memRemove(NULL, 0);
	hostCore = NULL;
	ironmonGuiSetEnabled(false); // exit handlers run outside the GPU frame: drawing must be off
	ironmonScriptRunExitHandlers(script);
	ironmonScriptDestroy(script);
	script = NULL;
	formsActive = false;
}
