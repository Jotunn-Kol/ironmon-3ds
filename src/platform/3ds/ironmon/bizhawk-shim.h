/* ironmon-3ds: a small re-implementation of the BizHawk Lua API, enough to run the
 * Ironmon-Tracker unmodified. Portable C (no 3DS headers) so it can be unit-tested on a PC.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef IRONMON_BIZHAWK_SHIM_H
#define IRONMON_BIZHAWK_SHIM_H

#include <stdbool.h>
#include <stdint.h>

struct lua_State;

// Drawing backend for gui.*. Coordinates are BizHawk client pixels (the tracker panel starts at
// x = 240). Colors are 0xAARRGGBB. The surface keeps its contents until cleared, like BizHawk's.
enum IronmonTextStyle {
	IRONMON_TEXT_BOLD = 1,
	IRONMON_TEXT_ITALIC = 2,
	IRONMON_TEXT_UNDERLINE = 4,
	IRONMON_TEXT_STRIKEOUT = 8,
};
#define IRONMON_TEXT_MAX_ADVANCES 256
#define IRONMON_TEXT_MODEL_SIZE 9 // Constants.Font.SIZE: the size the tracker's width table describes
struct IronmonGui {
	void* ctx;
	// BizHawk semantics: fill covers w x h; the outline covers (w + 1) x (h + 1).
	void (*rect)(void* ctx, int x, int y, int w, int h, bool hasLine, uint32_t line, bool hasFill, uint32_t fill);
	void (*line)(void* ctx, int x1, int y1, int x2, int y2, uint32_t color);
	void (*pixel)(void* ctx, int x, int y, uint32_t color);
	void (*ellipse)(void* ctx, int x, int y, int w, int h, bool hasLine, uint32_t line, bool hasFill, uint32_t fill);
	// advances: one entry per UTF-8 code point, in tracker pixels (the tracker's own Constants.Char width model,
	// so overlaid text lines up as it does in BizHawk); NULL = natural font layout; an entry < 0 = natural width.
	void (*text)(void* ctx, int x, int y, const char* utf8, uint32_t fore, bool hasBack, uint32_t back, int size, int style,
	             const float* advances, int nAdvances);
	// Draws (sx, sy, sw, sh) of the image to (dx, dy, dw, dh); sw/sh/dw/dh < 0 mean "natural size".
	void (*image)(void* ctx, const char* path, int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh);
	void (*clear)(void* ctx);
	void (*clearImageCache)(void* ctx);

	// Full-screen overlay for forms.* pop-ups, in bottom-screen pixels (0..319 x 0..239), drawn on top of
	// everything. The forms layer rebuilds it every frame while a pop-up is open; empty = nothing drawn.
	// All optional (NULL = pop-ups are invisible but still work through the API).
	void (*overlayClear)(void* ctx);
	void (*overlayRect)(void* ctx, int x, int y, int w, int h, uint32_t color);
	void (*overlayText)(void* ctx, int x, int y, const char* utf8, uint32_t color, int size, bool bold);
	// Width in pixels of utf8 drawn by overlayText at this size.
	float (*measureText)(void* ctx, const char* utf8, int size, bool bold);
};

// What the shim needs from the emulator. Addresses are full GBA bus addresses (e.g. 0x02024284).
struct IronmonHost {
	void* ctx;
	uint32_t (*read8)(void* ctx, uint32_t address);
	uint32_t (*read16)(void* ctx, uint32_t address); // address is 2-byte aligned
	uint32_t (*read32)(void* ctx, uint32_t address); // address is 4-byte aligned
	void (*write8)(void* ctx, uint32_t address, uint8_t value);
	void (*write16)(void* ctx, uint32_t address, uint16_t value);
	void (*write32)(void* ctx, uint32_t address, uint32_t value);
	uint32_t (*frameCount)(void* ctx);
	const char* (*romName)(void* ctx);
	const char* (*romHash)(void* ctx); // uppercase hex SHA-1
	void (*log)(void* ctx, const char* line);
	// GBA buttons held this frame, mGBA bit order: A B Select Start Right Left Up Down R L. Optional.
	uint32_t (*gbaKeys)(void* ctx);
	// Pointer state in tracker coordinates; returns true while pressed. Optional (Step 4: touch).
	bool (*mouse)(void* ctx, int* x, int* y);
	// Drawing backend; NULL = gui.* calls are no-ops.
	const struct IronmonGui* gui;
	// client.openrom: ask the host to switch to another ROM. Return false if it cannot even try (e.g. no such
	// file). The switch happens later, between frames; the host then calls ironmonScriptRomSwitched(). Optional.
	bool (*openRom)(void* ctx, const char* path);
	// savestate.save / savestate.load to a file. Optional.
	bool (*saveState)(void* ctx, const char* path);
	bool (*loadState)(void* ctx, const char* path);
	// memorysavestate.*: snapshots kept in memory. memSave returns an id > 0, or 0 on failure. Optional.
	int (*memSave)(void* ctx);
	bool (*memLoad)(void* ctx, int id);
	void (*memRemove)(void* ctx, int id); // id 0 = remove all
};

// BizHawk version string reported to the tracker. 2.9+ selects its Lua 5.4 code paths.
#define IRONMON_BIZHAWK_VERSION "2.9.1"

enum IronmonScriptState {
	IRONMON_SCRIPT_NONE,     // nothing loaded
	IRONMON_SCRIPT_RUNNING,  // yielded at emu.frameadvance(); resume next frame
	IRONMON_SCRIPT_FINISHED, // script returned
	IRONMON_SCRIPT_ERROR,    // script raised an error (already logged)
};

struct IronmonScript;

// Creates a Lua state with the standard libraries and the BizHawk shim tables installed.
struct IronmonScript* ironmonScriptCreate(const struct IronmonHost* host);
void ironmonScriptDestroy(struct IronmonScript*);
struct lua_State* ironmonScriptLuaState(struct IronmonScript*);

// Loads a script file as a coroutine. It starts running on the first ironmonScriptFrame().
bool ironmonScriptLoadFile(struct IronmonScript*, const char* path);
// Loads a script from a string (used by tests).
bool ironmonScriptLoadString(struct IronmonScript*, const char* code, const char* chunkName);

// Runs the script until it calls emu.frameadvance() (or finishes / errors). Call once per frame.
enum IronmonScriptState ironmonScriptFrame(struct IronmonScript*);
enum IronmonScriptState ironmonScriptState(const struct IronmonScript*);

// Runs a Lua chunk in the main state (not the tracker's coroutine); errors are logged. Testing aid.
bool ironmonScriptRunString(struct IronmonScript*, const char* code);

// Runs functions registered with event.onexit (call before destroying on shutdown).
void ironmonScriptRunExitHandlers(struct IronmonScript*);

// ---- forms.* pop-ups (forms.lua). Call once per frame after ironmonScriptFrame(). down/x/y: the touch
// screen in bottom-screen pixels. Returns true while a pop-up is showing; it then owns the touch screen
// (do not also report the touch as the tracker's mouse).
bool ironmonScriptFormsFrame(struct IronmonScript*, bool down, int x, int y);

// ---- ROM switching. client.openrom waits (its coroutine yields every frame) until the host reports the result.
void ironmonScriptRomSwitched(struct IronmonScript*, bool ok);
bool ironmonScriptRomSwitchPending(const struct IronmonScript*);

// ---- tracker-only button presses (touch strip). Presses the GBA button(s) bound to a tracker control (a name in
// the tracker's Options.CONTROLS, e.g. "Toggle view"), as seen by joypad.get() only: the game does not see it.
// Held for IRONMON_PRESS_FRAMES frames so the tracker sees one new press. False if the binding is unknown.
#define IRONMON_PRESS_FRAMES 2
bool ironmonScriptPressControl(struct IronmonScript*, const char* control);

// Compiles a Lua chunk once (e.g. "return Battle.inActiveBattle()") for cheap repeated checks; returns a
// handle >= 0, or -1 on a syntax error (logged). ironmonScriptCallBool runs it: false on error or non-true.
int ironmonScriptCompile(struct IronmonScript*, const char* code);
bool ironmonScriptCallBool(struct IronmonScript*, int handle);

// Text entry. The pop-up layer asks for a keyboard; the host shows one at a safe point (outside a GPU
// frame) and reports back. Text is UTF-8.
#define IRONMON_KEYBOARD_TEXT_MAX 1024
struct IronmonKeyboardRequest {
	char initial[IRONMON_KEYBOARD_TEXT_MAX];
	char hint[128];
	bool numeric;
	bool multiline;
	int maxLength; // 0 = no limit
};
// If a keyboard was requested, copies the request to out, clears it and returns true.
bool ironmonScriptTakeKeyboardRequest(struct IronmonScript*, struct IronmonKeyboardRequest* out);
// Delivers the typed text, or NULL if the user cancelled.
void ironmonScriptKeyboardDone(struct IronmonScript*, const char* text);

#endif
