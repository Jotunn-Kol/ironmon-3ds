/* ironmon-3ds: BizHawk Lua API shim. See bizhawk-shim.h.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "bizhawk-shim.h"
#include "randomizer-host.h"

#include <dirent.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

#include "forms-lua.h" // IRONMON_FORMS_LUA: forms.lua, embedded at build time (embed-lua.cmake)

struct IronmonScript {
	lua_State* L;  // main state
	lua_State* co; // the script's coroutine
	int coRef;
	enum IronmonScriptState state;
	struct IronmonHost host;
	uint32_t injectedKeys; // tracker-only presses (joypad.get), see ironmonScriptPressControl
	int injectedFrames;
	bool keyboardPending;
	struct IronmonKeyboardRequest keyboard;
	bool romSwitchPending;
	bool romSwitchOk;
};

static const char* const HOST_KEY = "ironmon.host";
static const char* const EXIT_KEY = "ironmon.onexit";
static const char* const DOMAIN_KEY = "ironmon.domain";
static const char* const FORMS_KEY = "ironmon.forms";

static struct IronmonScript* _script(lua_State* L) {
	lua_getfield(L, LUA_REGISTRYINDEX, HOST_KEY);
	struct IronmonScript* s = lua_touserdata(L, -1);
	lua_pop(L, 1);
	return s;
}

static void _logf(struct IronmonScript* s, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
static void _logf(struct IronmonScript* s, const char* fmt, ...) {
	char line[512];
	va_list args;
	va_start(args, fmt);
	vsnprintf(line, sizeof(line), fmt, args);
	va_end(args);
	if (s->host.log) {
		s->host.log(s->host.ctx, line);
	}
}

// ---------------------------------------------------------------- memory.*

// BizHawk GBA memory domains. Addresses passed with a domain are offsets inside it.
struct Domain {
	const char* name;
	uint32_t base;
	uint32_t size; // 0 = whole 32-bit bus
};
static const struct Domain DOMAINS[] = {
	{ "System Bus", 0x00000000, 0 },
	{ "BIOS", 0x00000000, 0x4000 },
	{ "EWRAM", 0x02000000, 0x40000 },
	{ "IWRAM", 0x03000000, 0x8000 },
	{ "ROM", 0x08000000, 0x2000000 },
};

// Numbers may arrive as floats (the tracker builds addresses with 2^n arithmetic).
static uint32_t _checkU32(lua_State* L, int idx) {
	lua_Integer i;
	if (lua_isinteger(L, idx)) {
		i = lua_tointeger(L, idx);
	} else {
		i = (lua_Integer) luaL_checknumber(L, idx);
	}
	return (uint32_t) i;
}

static const struct Domain* _findDomain(lua_State* L, int idx) {
	const char* name = NULL;
	if (lua_isnoneornil(L, idx)) {
		lua_getfield(L, LUA_REGISTRYINDEX, DOMAIN_KEY);
		name = lua_tostring(L, -1);
		lua_pop(L, 1);
	} else {
		name = luaL_checkstring(L, idx);
	}
	if (!name) {
		return &DOMAINS[0];
	}
	size_t i;
	for (i = 0; i < sizeof(DOMAINS) / sizeof(*DOMAINS); ++i) {
		if (strcmp(DOMAINS[i].name, name) == 0) {
			return &DOMAINS[i];
		}
	}
	luaL_error(L, "memory: unknown domain '%s'", name);
	return NULL;
}

// Resolves (addr, domain) at argument positions to a bus address. Returns false if out of range.
static bool _resolve(lua_State* L, int addrIdx, int domainIdx, uint32_t width, uint32_t* bus) {
	uint32_t addr = _checkU32(L, addrIdx);
	const struct Domain* d = _findDomain(L, domainIdx);
	if (d->size) {
		if (addr >= d->size || d->size - addr < width) {
			struct IronmonScript* s = _script(L);
			_logf(s, "[shim] memory: address 0x%X out of range for domain %s (returning 0)", (unsigned) addr, d->name);
			return false;
		}
	}
	*bus = d->base + addr;
	return true;
}

static uint32_t _read(struct IronmonScript* s, uint32_t bus, int width, bool bigEndian) {
	const struct IronmonHost* h = &s->host;
	uint32_t v;
	if (width == 1) {
		return h->read8(h->ctx, bus) & 0xFF;
	}
	if (width == 2 && !(bus & 1) && !bigEndian) {
		return h->read16(h->ctx, bus) & 0xFFFF;
	}
	if (width == 4 && !(bus & 3) && !bigEndian) {
		return h->read32(h->ctx, bus);
	}
	// Unaligned or big-endian: compose from bytes, like BizHawk's per-byte domain access
	v = 0;
	int i;
	for (i = 0; i < width; ++i) {
		uint32_t b = h->read8(h->ctx, bus + i) & 0xFF;
		if (bigEndian) {
			v = (v << 8) | b;
		} else {
			v |= b << (8 * i);
		}
	}
	return v;
}

static void _write(struct IronmonScript* s, uint32_t bus, int width, bool bigEndian, uint32_t value) {
	const struct IronmonHost* h = &s->host;
	if (width == 1) {
		h->write8(h->ctx, bus, value & 0xFF);
		return;
	}
	if (width == 2 && !(bus & 1) && !bigEndian) {
		h->write16(h->ctx, bus, value & 0xFFFF);
		return;
	}
	if (width == 4 && !(bus & 3) && !bigEndian) {
		h->write32(h->ctx, bus, value);
		return;
	}
	int i;
	for (i = 0; i < width; ++i) {
		int shift = bigEndian ? 8 * (width - 1 - i) : 8 * i;
		h->write8(h->ctx, bus + i, (value >> shift) & 0xFF);
	}
}

static int _memRead(lua_State* L, int width, bool isSigned, bool bigEndian) {
	uint32_t bus;
	if (!_resolve(L, 1, 2, width, &bus)) {
		lua_pushinteger(L, 0);
		return 1;
	}
	uint32_t v = _read(_script(L), bus, width, bigEndian);
	lua_Integer out = v;
	if (isSigned) {
		if (width == 1) {
			out = (int8_t) v;
		} else if (width == 2) {
			out = (int16_t) v;
		} else {
			out = (int32_t) v;
		}
	}
	lua_pushinteger(L, out);
	return 1;
}

static int _memWrite(lua_State* L, int width, bool bigEndian) {
	uint32_t bus;
	uint32_t value = _checkU32(L, 2);
	if (_resolve(L, 1, 3, width, &bus)) {
		_write(_script(L), bus, width, bigEndian, value);
	}
	return 0;
}

#define READER(NAME, W, S, BE) static int NAME(lua_State* L) { return _memRead(L, W, S, BE); }
#define WRITER(NAME, W, BE) static int NAME(lua_State* L) { return _memWrite(L, W, BE); }
READER(mem_read_u8, 1, false, false)
READER(mem_read_s8, 1, true, false)
READER(mem_read_u16_le, 2, false, false)
READER(mem_read_s16_le, 2, true, false)
READER(mem_read_u16_be, 2, false, true)
READER(mem_read_s16_be, 2, true, true)
READER(mem_read_u32_le, 4, false, false)
READER(mem_read_s32_le, 4, true, false)
READER(mem_read_u32_be, 4, false, true)
READER(mem_read_s32_be, 4, true, true)
WRITER(mem_write_u8, 1, false)
WRITER(mem_write_u16_le, 2, false)
WRITER(mem_write_u16_be, 2, true)
WRITER(mem_write_u32_le, 4, false)
WRITER(mem_write_u32_be, 4, true)

static int mem_getcurrentmemorydomain(lua_State* L) {
	lua_getfield(L, LUA_REGISTRYINDEX, DOMAIN_KEY);
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		lua_pushstring(L, DOMAINS[0].name);
	}
	return 1;
}

static int mem_usememorydomain(lua_State* L) {
	const struct Domain* d = _findDomain(L, 1);
	lua_pushstring(L, d->name);
	lua_setfield(L, LUA_REGISTRYINDEX, DOMAIN_KEY);
	lua_pushboolean(L, 1);
	return 1;
}

static const luaL_Reg MEMORY[] = {
	{ "read_u8", mem_read_u8 },
	{ "readbyte", mem_read_u8 },
	{ "read_s8", mem_read_s8 },
	{ "read_u16_le", mem_read_u16_le },
	{ "read_s16_le", mem_read_s16_le },
	{ "read_u16_be", mem_read_u16_be },
	{ "read_s16_be", mem_read_s16_be },
	{ "read_u32_le", mem_read_u32_le },
	{ "read_s32_le", mem_read_s32_le },
	{ "read_u32_be", mem_read_u32_be },
	{ "read_s32_be", mem_read_s32_be },
	{ "write_u8", mem_write_u8 },
	{ "writebyte", mem_write_u8 },
	{ "write_u16_le", mem_write_u16_le },
	{ "write_u16_be", mem_write_u16_be },
	{ "write_u32_le", mem_write_u32_le },
	{ "write_u32_be", mem_write_u32_be },
	{ "getcurrentmemorydomain", mem_getcurrentmemorydomain },
	{ "usememorydomain", mem_usememorydomain },
	{ NULL, NULL }
};

// ---------------------------------------------------------------- emu.*, client.*, gameinfo.*

static int emu_frameadvance(lua_State* L) {
	// The tracker's main loop blocks on this; hand control back to the emulator until next frame.
	return lua_yield(L, 0);
}

static int emu_framecount(lua_State* L) {
	struct IronmonScript* s = _script(L);
	lua_pushinteger(L, s->host.frameCount ? s->host.frameCount(s->host.ctx) : 0);
	return 1;
}

static int emu_getsystemid(lua_State* L) {
	lua_pushstring(L, "GBA");
	return 1;
}

static const luaL_Reg EMU[] = {
	{ "frameadvance", emu_frameadvance },
	{ "yield", emu_frameadvance },
	{ "framecount", emu_framecount },
	{ "getsystemid", emu_getsystemid },
	{ NULL, NULL }
};

static int client_getversion(lua_State* L) {
	lua_pushstring(L, IRONMON_BIZHAWK_VERSION);
	return 1;
}

// The tracker only uses this as max(fps / 60, 1), so 60 matches BizHawk at any normal speed.
static int client_get_approx_framerate(lua_State* L) {
	lua_pushinteger(L, 60);
	return 1;
}

// The 3DS has no emulator window: its position is (0, 0) and points map to themselves. The tracker uses
// these to place pop-up windows (ExternalUI.setWindowLocation), which forms.lua lays out full-screen anyway.
static int client_zero(lua_State* L) {
	lua_pushinteger(L, 0);
	return 1;
}

static int client_transformPoint(lua_State* L) {
	lua_createtable(L, 0, 2);
	lua_pushinteger(L, (lua_Integer) luaL_optnumber(L, 1, 0));
	lua_setfield(L, -2, "x");
	lua_pushinteger(L, (lua_Integer) luaL_optnumber(L, 2, 0));
	lua_setfield(L, -2, "y");
	return 1;
}

static int client_true(lua_State* L) {
	lua_pushboolean(L, 1);
	return 1;
}

// Deliberate no-ops (silent, unlike unknown-API stubs): pausing is not needed (BizHawk keeps the game running
// while tracker pop-ups are open), sound is mGBA's, and the tracker panel has its own screen instead of padding.
static int client_noop(lua_State* L) {
	(void) L;
	return 0;
}

// client.openrom(path). BizHawk loads the ROM before returning and keeps the script running; the tracker calls
// Main.Run() right after. Here the host switches between frames, so the calling coroutine waits until then.
static int _openromWait(lua_State* L, int status, lua_KContext ctx) {
	(void) status;
	(void) ctx;
	struct IronmonScript* s = _script(L);
	if (s->romSwitchPending) {
		return lua_yieldk(L, 0, 0, _openromWait);
	}
	lua_pushboolean(L, s->romSwitchOk);
	return 1;
}

static int client_openrom(lua_State* L) {
	struct IronmonScript* s = _script(L);
	const char* path = luaL_checkstring(L, 1);
	if (!s->host.openRom || !s->host.openRom(s->host.ctx, path)) {
		_logf(s, "[shim] client.openrom: cannot open %s", path);
		lua_pushboolean(L, 0);
		return 1;
	}
	s->romSwitchPending = true;
	s->romSwitchOk = false;
	if (!lua_isyieldable(L)) {
		_logf(s, "[shim] client.openrom outside a coroutine: the switch happens after this frame");
		lua_pushboolean(L, 1);
		return 1;
	}
	return lua_yieldk(L, 0, 0, _openromWait);
}

void ironmonScriptRomSwitched(struct IronmonScript* s, bool ok) {
	s->romSwitchPending = false;
	s->romSwitchOk = ok;
	_logf(s, "[shim] rom switch %s", ok ? "done" : "FAILED");
}

bool ironmonScriptRomSwitchPending(const struct IronmonScript* s) {
	return s->romSwitchPending;
}

static const luaL_Reg CLIENT[] = {
	{ "openrom", client_openrom },
	{ "getversion", client_getversion },
	{ "get_approx_framerate", client_get_approx_framerate },
	{ "xpos", client_zero },
	{ "ypos", client_zero },
	{ "transformPoint", client_transformPoint },
	{ "pause", client_noop },
	{ "unpause", client_noop },
	{ "GetSoundOn", client_true },
	{ "SetSoundOn", client_noop },
	{ "SetGameExtraPadding", client_noop },
	// Flush SaveRAM to disk. mGBA already writes dirty savedata to the .sav file by itself a few frames after the
	// game saves (GBASavedataClean, every frame), so nothing is left to do.
	{ "saveram", client_noop },
	{ NULL, NULL }
};

static int gameinfo_getromname(lua_State* L) {
	struct IronmonScript* s = _script(L);
	lua_pushstring(L, s->host.romName ? s->host.romName(s->host.ctx) : "");
	return 1;
}

static int gameinfo_getromhash(lua_State* L) {
	struct IronmonScript* s = _script(L);
	lua_pushstring(L, s->host.romHash ? s->host.romHash(s->host.ctx) : "");
	return 1;
}

static const luaL_Reg GAMEINFO[] = {
	{ "getromname", gameinfo_getromname },
	{ "getromhash", gameinfo_getromhash },
	{ NULL, NULL }
};

// ---------------------------------------------------------------- input.*, joypad.*

// BizHawk's mouse table. The tracker reads X, Y, Left and Wheel.
static int input_getmouse(lua_State* L) {
	struct IronmonScript* s = _script(L);
	int x = 0, y = 0;
	bool down = s->host.mouse ? s->host.mouse(s->host.ctx, &x, &y) : false;
	lua_createtable(L, 0, 8);
	lua_pushinteger(L, x);
	lua_setfield(L, -2, "X");
	lua_pushinteger(L, y);
	lua_setfield(L, -2, "Y");
	lua_pushboolean(L, down);
	lua_setfield(L, -2, "Left");
	lua_pushboolean(L, 0);
	lua_setfield(L, -2, "Middle");
	lua_pushboolean(L, 0);
	lua_setfield(L, -2, "Right");
	lua_pushboolean(L, 0);
	lua_setfield(L, -2, "XButton1");
	lua_pushboolean(L, 0);
	lua_setfield(L, -2, "XButton2");
	lua_pushinteger(L, 0);
	lua_setfield(L, -2, "Wheel");
	return 1;
}

static const luaL_Reg INPUT[] = {
	{ "getmouse", input_getmouse },
	{ NULL, NULL }
};

// BizHawk's GBA button names, in mGBA's key bit order.
static const char* const GBA_BUTTONS[] = { "A", "B", "Select", "Start", "Right", "Left", "Up", "Down", "R", "L" };

static int joypad_get(lua_State* L) {
	struct IronmonScript* s = _script(L);
	uint32_t keys = s->host.gbaKeys ? s->host.gbaKeys(s->host.ctx) : 0;
	if (s->injectedFrames > 0) {
		keys |= s->injectedKeys;
	}
	lua_createtable(L, 0, 11);
	size_t i;
	for (i = 0; i < sizeof(GBA_BUTTONS) / sizeof(*GBA_BUTTONS); ++i) {
		lua_pushboolean(L, (keys >> i) & 1);
		lua_setfield(L, -2, GBA_BUTTONS[i]);
	}
	lua_pushboolean(L, 0);
	lua_setfield(L, -2, "Power");
	return 1;
}

static const luaL_Reg JOYPAD[] = {
	{ "get", joypad_get },
	{ NULL, NULL }
};

// savestate.save(path[, suppressOSD]) / savestate.load(path[, suppressOSD]). The file is mGBA's state format,
// not BizHawk's; the tracker only saves backups and loads files it saved itself.
static int savestate_save(lua_State* L) {
	struct IronmonScript* s = _script(L);
	const char* path = luaL_checkstring(L, 1);
	bool ok = s->host.saveState && s->host.saveState(s->host.ctx, path);
	if (!ok) {
		_logf(s, "[shim] savestate.save failed: %s", path);
	}
	return 0;
}

static int savestate_load(lua_State* L) {
	struct IronmonScript* s = _script(L);
	const char* path = luaL_checkstring(L, 1);
	bool ok = s->host.loadState && s->host.loadState(s->host.ctx, path);
	if (!ok) {
		_logf(s, "[shim] savestate.load failed: %s", path);
	}
	return 0;
}

static const luaL_Reg SAVESTATE[] = {
	{ "save", savestate_save },
	{ "load", savestate_load },
	{ NULL, NULL }
};

// ---------------------------------------------------------------- memorysavestate.*
// BizHawk keeps these in memory and names them with a GUID string; the tracker only stores and passes the string
// back (Time Machine restore points, the Game Over screen's battle-start state, crash-recovery undo).
#define MEMSTATE_PREFIX "ironmon-memstate-"

static int _memStateId(lua_State* L, int arg) {
	const char* id = luaL_optstring(L, arg, "");
	size_t n = strlen(MEMSTATE_PREFIX);
	return strncmp(id, MEMSTATE_PREFIX, n) == 0 ? atoi(id + n) : 0;
}

static int memorysavestate_savecorestate(lua_State* L) {
	struct IronmonScript* s = _script(L);
	int id = s->host.memSave ? s->host.memSave(s->host.ctx) : 0;
	if (id <= 0) {
		_logf(s, "[shim] memorysavestate.savecorestate failed");
		lua_pushnil(L);
		return 1;
	}
	lua_pushfstring(L, MEMSTATE_PREFIX "%d", id);
	return 1;
}

static int memorysavestate_loadcorestate(lua_State* L) {
	struct IronmonScript* s = _script(L);
	int id = _memStateId(L, 1);
	if (id <= 0 || !s->host.memLoad || !s->host.memLoad(s->host.ctx, id)) {
		_logf(s, "[shim] memorysavestate.loadcorestate failed: %s", luaL_optstring(L, 1, "(nil)"));
	}
	return 0;
}

static int memorysavestate_removestate(lua_State* L) {
	struct IronmonScript* s = _script(L);
	int id = _memStateId(L, 1);
	if (id > 0 && s->host.memRemove) {
		s->host.memRemove(s->host.ctx, id);
	}
	return 0;
}

static int memorysavestate_clearstatesfrommemory(lua_State* L) {
	struct IronmonScript* s = _script(L);
	if (s->host.memRemove) {
		s->host.memRemove(s->host.ctx, 0);
	}
	return 0;
}

static const luaL_Reg MEMORYSAVESTATE[] = {
	{ "savecorestate", memorysavestate_savecorestate },
	{ "loadcorestate", memorysavestate_loadcorestate },
	{ "removestate", memorysavestate_removestate },
	{ "clearstatesfrommemory", memorysavestate_clearstatesfrommemory },
	{ NULL, NULL }
};

// ---------------------------------------------------------------- gui.*

static const char* const TEXTBG_KEY = "ironmon.textbg";

struct NamedColor {
	const char* name;
	uint32_t argb;
};
// .NET color names BizHawk accepts (subset: the common ones).
static const struct NamedColor NAMED_COLORS[] = {
	{ "transparent", 0x00FFFFFF }, { "black", 0xFF000000 }, { "white", 0xFFFFFFFF },
	{ "red", 0xFFFF0000 }, { "green", 0xFF008000 }, { "lime", 0xFF00FF00 }, { "blue", 0xFF0000FF },
	{ "yellow", 0xFFFFFF00 }, { "orange", 0xFFFFA500 }, { "purple", 0xFF800080 }, { "pink", 0xFFFFC0CB },
	{ "cyan", 0xFF00FFFF }, { "magenta", 0xFFFF00FF }, { "gray", 0xFF808080 }, { "grey", 0xFF808080 },
	{ "darkgray", 0xFFA9A9A9 }, { "lightgray", 0xFFD3D3D3 }, { "brown", 0xFFA52A2A }, { "gold", 0xFFFFD700 },
	{ "silver", 0xFFC0C0C0 }, { "navy", 0xFF000080 }, { "teal", 0xFF008080 }, { "maroon", 0xFF800000 },
	{ NULL, 0 }
};

static int _hex(char c) {
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

// Reads a BizHawk color argument. Returns false for nil/none (caller uses its default).
static bool _color(lua_State* L, int idx, uint32_t* out) {
	if (lua_isnoneornil(L, idx)) {
		return false;
	}
	if (lua_type(L, idx) == LUA_TNUMBER) {
		*out = _checkU32(L, idx);
		return true;
	}
	const char* s = luaL_checkstring(L, idx);
	if (s[0] == '#') {
		size_t n = strlen(s + 1);
		uint32_t v = 0;
		size_t i;
		for (i = 0; i < n; ++i) {
			int h = _hex(s[1 + i]);
			if (h < 0) {
				return luaL_error(L, "gui: bad color '%s'", s), false;
			}
			v = (v << 4) | (uint32_t) h;
		}
		if (n == 6) {
			*out = 0xFF000000 | v;
			return true;
		}
		if (n == 8) {
			*out = v;
			return true;
		}
		return luaL_error(L, "gui: bad color '%s'", s), false;
	}
	size_t i;
	for (i = 0; NAMED_COLORS[i].name; ++i) {
		const char* a = NAMED_COLORS[i].name;
		const char* b = s;
		while (*a && *b && (*a == (*b | 0x20))) { // case-insensitive (ASCII letters)
			++a;
			++b;
		}
		if (!*a && !*b) {
			*out = NAMED_COLORS[i].argb;
			return true;
		}
	}
	return luaL_error(L, "gui: unknown color '%s'", s), false;
}

static int _int(lua_State* L, int idx, int def) {
	if (lua_isnoneornil(L, idx)) {
		return def;
	}
	if (lua_isinteger(L, idx)) {
		return (int) lua_tointeger(L, idx);
	}
	return (int) floor(luaL_checknumber(L, idx));
}

static const struct IronmonGui* _gui(lua_State* L) {
	return _script(L)->host.gui;
}

// gui.drawRectangle(x, y, width, height, line, background)
static int gui_drawRectangle(lua_State* L) {
	const struct IronmonGui* g = _gui(L);
	uint32_t line = 0xFFFFFFFF, fill = 0;
	_color(L, 5, &line);
	bool hasFill = _color(L, 6, &fill);
	if (g && g->rect) {
		g->rect(g->ctx, _int(L, 1, 0), _int(L, 2, 0), _int(L, 3, 0), _int(L, 4, 0), true, line, hasFill, fill);
	}
	return 0;
}

// gui.drawBox(x1, y1, x2, y2, line, background)
static int gui_drawBox(lua_State* L) {
	const struct IronmonGui* g = _gui(L);
	int x1 = _int(L, 1, 0), y1 = _int(L, 2, 0), x2 = _int(L, 3, 0), y2 = _int(L, 4, 0);
	uint32_t line = 0xFFFFFFFF, fill = 0;
	_color(L, 5, &line);
	bool hasFill = _color(L, 6, &fill);
	if (g && g->rect) {
		int x = x1 < x2 ? x1 : x2, y = y1 < y2 ? y1 : y2;
		g->rect(g->ctx, x, y, abs(x2 - x1), abs(y2 - y1), true, line, hasFill, fill);
	}
	return 0;
}

// gui.drawLine(x1, y1, x2, y2, color)
static int gui_drawLine(lua_State* L) {
	const struct IronmonGui* g = _gui(L);
	uint32_t color = 0xFFFFFFFF;
	_color(L, 5, &color);
	if (g && g->line) {
		g->line(g->ctx, _int(L, 1, 0), _int(L, 2, 0), _int(L, 3, 0), _int(L, 4, 0), color);
	}
	return 0;
}

// gui.drawPixel(x, y, color)
static int gui_drawPixel(lua_State* L) {
	const struct IronmonGui* g = _gui(L);
	uint32_t color = 0xFFFFFFFF;
	_color(L, 3, &color);
	if (g && g->pixel) {
		g->pixel(g->ctx, _int(L, 1, 0), _int(L, 2, 0), color);
	}
	return 0;
}

// gui.drawEllipse(x, y, width, height, line, background)
static int gui_drawEllipse(lua_State* L) {
	const struct IronmonGui* g = _gui(L);
	uint32_t line = 0xFFFFFFFF, fill = 0;
	_color(L, 5, &line);
	bool hasFill = _color(L, 6, &fill);
	if (g && g->ellipse) {
		g->ellipse(g->ctx, _int(L, 1, 0), _int(L, 2, 0), _int(L, 3, 0), _int(L, 4, 0), true, line, hasFill, fill);
	}
	return 0;
}

static int _style(const char* s) {
	if (!s) {
		return 0;
	}
	int style = 0;
	if (strstr(s, "bold") || strstr(s, "Bold")) style |= IRONMON_TEXT_BOLD;
	if (strstr(s, "italic") || strstr(s, "Italic")) style |= IRONMON_TEXT_ITALIC;
	if (strstr(s, "underline") || strstr(s, "Underline")) style |= IRONMON_TEXT_UNDERLINE;
	if (strstr(s, "strikethrough") || strstr(s, "Strikeout")) style |= IRONMON_TEXT_STRIKEOUT;
	return style;
}

// ironmon-3ds: the tracker places coloured overlays (e.g. the "(16)" after "Lv.5") using its own width model of
// BizHawk's Franklin Gothic 9 px font: Utils.calcWordPixelLength = sum(Constants.Char[c].width + 1) - 1. Our font
// has different widths, so we space glyphs by that same model. Read-only rawget; no tracker code is changed.
// Returns the number of code points, or -1 when the model is unavailable (then natural layout is used).
static int _textAdvances(lua_State* L, const char* msg, int size, float* adv) {
	lua_getglobal(L, "Constants");
	if (!lua_istable(L, -1)) {
		lua_pop(L, 1);
		return -1;
	}
	lua_pushliteral(L, "Char");
	lua_rawget(L, -2);
	if (!lua_istable(L, -1)) {
		lua_pop(L, 2);
		return -1;
	}
	int n = 0;
	const unsigned char* p = (const unsigned char*) msg;
	while (*p && n < IRONMON_TEXT_MAX_ADVANCES) {
		int len = *p < 0x80 ? 1 : (*p >> 5) == 6 ? 2 : (*p >> 4) == 14 ? 3 : (*p >> 3) == 30 ? 4 : 1;
		for (int i = 1; i < len; ++i) {
			if (!p[i]) { len = i; break; }
		}
		lua_pushlstring(L, (const char*) p, len);
		lua_rawget(L, -2);
		float a = -1;
		if (lua_istable(L, -1)) {
			lua_pushliteral(L, "width");
			lua_rawget(L, -2);
			if (lua_isnumber(L, -1)) {
				a = ((float) lua_tonumber(L, -1) + 1) * size / IRONMON_TEXT_MODEL_SIZE;
			}
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
		adv[n++] = a;
		p += len;
	}
	lua_pop(L, 2);
	return *p ? -1 : n; // too long for the buffer: fall back to natural layout
}

// gui.drawText(x, y, message, forecolor, backcolor, fontsize, fontfamily, fontstyle, horizalign, vertalign)
static int gui_drawText(lua_State* L) {
	const struct IronmonGui* g = _gui(L);
	lua_settop(L, 10); // pad missing args with nil first: luaL_tolstring pushes onto the stack
	const char* msg = luaL_tolstring(L, 3, NULL);
	uint32_t fore = 0xFFFFFFFF, back = 0;
	_color(L, 4, &fore);
	bool hasBack = _color(L, 5, &back);
	if (!hasBack) {
		lua_getfield(L, LUA_REGISTRYINDEX, TEXTBG_KEY);
		if (!lua_isnil(L, -1)) {
			back = (uint32_t) lua_tointeger(L, -1);
			hasBack = (back >> 24) != 0;
		}
		lua_pop(L, 1);
	}
	int size = _int(L, 6, 12);
	int style = lua_isstring(L, 8) ? _style(lua_tostring(L, 8)) : 0;
	if (g && g->text) {
		float adv[IRONMON_TEXT_MAX_ADVANCES];
		int n = _textAdvances(L, msg, size, adv);
		g->text(g->ctx, _int(L, 1, 0), _int(L, 2, 0), msg, fore, hasBack, back, size, style, n >= 0 ? adv : NULL, n);
	}
	return 0;
}

// gui.defaultTextBackground(color)
static int gui_defaultTextBackground(lua_State* L) {
	uint32_t c;
	if (_color(L, 1, &c)) {
		lua_pushinteger(L, c);
	} else {
		lua_pushnil(L);
	}
	lua_setfield(L, LUA_REGISTRYINDEX, TEXTBG_KEY);
	return 0;
}

// gui.drawImage(path, x, y, width, height, cache)
static int gui_drawImage(lua_State* L) {
	const struct IronmonGui* g = _gui(L);
	const char* path = luaL_checkstring(L, 1);
	if (g && g->image) {
		g->image(g->ctx, path, 0, 0, -1, -1, _int(L, 2, 0), _int(L, 3, 0), _int(L, 4, -1), _int(L, 5, -1));
	}
	return 0;
}

// gui.drawImageRegion(path, sx, sy, sw, sh, dx, dy, dw, dh)
static int gui_drawImageRegion(lua_State* L) {
	const struct IronmonGui* g = _gui(L);
	const char* path = luaL_checkstring(L, 1);
	int sw = _int(L, 4, -1), sh = _int(L, 5, -1);
	if (g && g->image) {
		g->image(g->ctx, path, _int(L, 2, 0), _int(L, 3, 0), sw, sh, _int(L, 6, 0), _int(L, 7, 0),
		         _int(L, 8, sw), _int(L, 9, sh));
	}
	return 0;
}

static int gui_clearGraphics(lua_State* L) {
	const struct IronmonGui* g = _gui(L);
	if (g && g->clear) {
		g->clear(g->ctx);
	}
	return 0;
}

static int gui_clearImageCache(lua_State* L) {
	const struct IronmonGui* g = _gui(L);
	if (g && g->clearImageCache) {
		g->clearImageCache(g->ctx);
	}
	return 0;
}

static const luaL_Reg GUI[] = {
	{ "drawRectangle", gui_drawRectangle },
	{ "drawBox", gui_drawBox },
	{ "drawLine", gui_drawLine },
	{ "drawPixel", gui_drawPixel },
	{ "drawEllipse", gui_drawEllipse },
	{ "drawText", gui_drawText },
	{ "drawString", gui_drawText },
	{ "defaultTextBackground", gui_defaultTextBackground },
	{ "drawImage", gui_drawImage },
	{ "drawImageRegion", gui_drawImageRegion },
	{ "clearGraphics", gui_clearGraphics },
	{ "clearImageCache", gui_clearImageCache },
	{ NULL, NULL }
};

// ---------------------------------------------------------------- console.*, event.*

static int console_log(lua_State* L) {
	int n = lua_gettop(L); // count arguments BEFORE buffinit, which may push a helper onto the stack
	luaL_Buffer b;
	luaL_buffinit(L, &b);
	int i;
	for (i = 1; i <= n; ++i) {
		if (i > 1) {
			luaL_addchar(&b, ' ');
		}
		luaL_tolstring(L, i, NULL);
		luaL_addvalue(&b);
	}
	luaL_pushresult(&b);
	_logf(_script(L), "%s", lua_tostring(L, -1));
	return 0;
}

static int console_clear(lua_State* L) {
	(void) L;
	return 0;
}

static const luaL_Reg CONSOLE[] = {
	{ "log", console_log },
	{ "writeline", console_log },
	{ "write", console_log },
	{ "clear", console_clear },
	{ NULL, NULL }
};

static int _registerHandler(lua_State* L, const char* key) {
	luaL_checktype(L, 1, LUA_TFUNCTION);
	lua_getfield(L, LUA_REGISTRYINDEX, key);
	lua_pushvalue(L, 1);
	lua_rawseti(L, -2, (lua_Integer) lua_rawlen(L, -2) + 1);
	lua_pop(L, 1);
	lua_pushstring(L, lua_isstring(L, 2) ? lua_tostring(L, 2) : "handler");
	return 1;
}

static int event_onexit(lua_State* L) {
	return _registerHandler(L, EXIT_KEY);
}

static const luaL_Reg EVENT[] = {
	{ "onexit", event_onexit },
	{ "onconsoleclose", event_onexit },
	{ NULL, NULL }
};

// ---------------------------------------------------------------- os overrides

// There is no shell on a 3DS. The tracker shells out with exactly two command shapes on
// non-Windows systems (FileManager.createFolder / getFilesFromDirectory), redirecting stdout
// to a file it then reads. We emulate those two; everything else reports failure, which the
// tracker already handles (e.g. the update check).

// mkdir -p: creates each missing component; true if the folder exists afterwards.
static int helper_mkdirp(lua_State* L) {
	char path[512];
	snprintf(path, sizeof(path), "%s", luaL_checkstring(L, 1));
	char* p;
	for (p = path + 1; *p; ++p) {
		if (*p == '/') {
			*p = '\0';
			mkdir(path, 0777);
			*p = '/';
		}
	}
	mkdir(path, 0777);
	struct stat st;
	lua_pushboolean(L, stat(path, &st) == 0 && S_ISDIR(st.st_mode));
	return 1;
}

// ls -A: entry names (no "." or ".."), or nil if the folder can't be opened.
static int helper_listdir(lua_State* L) {
	DIR* dir = opendir(luaL_checkstring(L, 1));
	if (!dir) {
		lua_pushnil(L);
		return 1;
	}
	lua_newtable(L);
	lua_Integer n = 0;
	struct dirent* e;
	while ((e = readdir(dir)) != NULL) {
		if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) {
			continue;
		}
		lua_pushstring(L, e->d_name);
		lua_rawseti(L, -2, ++n);
	}
	closedir(dir);
	return 1;
}

static int helper_log(lua_State* L) {
	_logf(_script(L), "%s", luaL_checkstring(L, 1));
	return 0;
}

static int helper_isdir(lua_State* L) {
	struct stat st;
	lua_pushboolean(L, stat(luaL_checkstring(L, 1), &st) == 0 && S_ISDIR(st.st_mode));
	return 1;
}

// ---------------------------------------------------------------- forms.* pop-up layer (forms.lua)

static const struct IronmonGui* _overlay(lua_State* L) {
	return _script(L)->host.gui;
}

static int ov_clear(lua_State* L) {
	const struct IronmonGui* g = _overlay(L);
	if (g && g->overlayClear) {
		g->overlayClear(g->ctx);
	}
	return 0;
}

static int ov_rect(lua_State* L) {
	const struct IronmonGui* g = _overlay(L);
	if (g && g->overlayRect) {
		g->overlayRect(g->ctx, (int) luaL_checknumber(L, 1), (int) luaL_checknumber(L, 2), (int) luaL_checknumber(L, 3),
		               (int) luaL_checknumber(L, 4), (uint32_t) luaL_checkinteger(L, 5));
	}
	return 0;
}

static int ov_text(lua_State* L) {
	const struct IronmonGui* g = _overlay(L);
	if (g && g->overlayText) {
		g->overlayText(g->ctx, (int) luaL_checknumber(L, 1), (int) luaL_checknumber(L, 2), luaL_checkstring(L, 3),
		               (uint32_t) luaL_checkinteger(L, 4), (int) luaL_checkinteger(L, 5), lua_toboolean(L, 6));
	}
	return 0;
}

static int ov_measure(lua_State* L) {
	const struct IronmonGui* g = _overlay(L);
	const char* text = luaL_checkstring(L, 1);
	int size = (int) luaL_checkinteger(L, 2);
	float w;
	if (g && g->measureText) {
		w = g->measureText(g->ctx, text, size, lua_toboolean(L, 3));
	} else {
		w = (float) (strlen(text) * size / 2); // no backend: rough estimate so layout still works
	}
	lua_pushnumber(L, w);
	return 1;
}

static int helper_requestKeyboard(lua_State* L) {
	struct IronmonScript* s = _script(L);
	struct IronmonKeyboardRequest* k = &s->keyboard;
	memset(k, 0, sizeof(*k));
	snprintf(k->initial, sizeof(k->initial), "%s", luaL_checkstring(L, 1));
	snprintf(k->hint, sizeof(k->hint), "%s", luaL_checkstring(L, 2));
	k->numeric = lua_toboolean(L, 3);
	k->multiline = lua_toboolean(L, 4);
	k->maxLength = (int) luaL_optinteger(L, 5, 0);
	s->keyboardPending = true;
	lua_pushboolean(L, 1);
	return 1;
}

static void _installForms(lua_State* L) {
	struct IronmonScript* s = _script(L);
	if (luaL_loadbuffer(L, IRONMON_FORMS_LUA, sizeof(IRONMON_FORMS_LUA) - 1, "=forms.lua") != LUA_OK) {
		_logf(s, "[shim] forms.lua failed to load: %s", lua_tostring(L, -1));
		lua_pop(L, 1);
		return;
	}
	static const luaL_Reg HELPERS[] = {
		{ "log", helper_log },
		{ "listdir", helper_listdir },
		{ "isdir", helper_isdir },
		{ "ovClear", ov_clear },
		{ "ovRect", ov_rect },
		{ "ovText", ov_text },
		{ "measure", ov_measure },
		{ "requestKeyboard", helper_requestKeyboard },
		{ NULL, NULL }
	};
	luaL_newlib(L, HELPERS);
	if (lua_pcall(L, 1, 1, 0) != LUA_OK) {
		_logf(s, "[shim] forms.lua failed to start: %s", lua_tostring(L, -1));
		lua_pop(L, 1);
		return;
	}
	lua_setfield(L, LUA_REGISTRYINDEX, FORMS_KEY);
}

// Pushes forms.lua's M[name]; returns false (pushing nothing) if unavailable.
static bool _formsFunction(lua_State* L, const char* name) {
	lua_getfield(L, LUA_REGISTRYINDEX, FORMS_KEY);
	if (!lua_istable(L, -1)) {
		lua_pop(L, 1);
		return false;
	}
	lua_getfield(L, -1, name);
	lua_remove(L, -2);
	if (!lua_isfunction(L, -1)) {
		lua_pop(L, 1);
		return false;
	}
	return true;
}

bool ironmonScriptFormsFrame(struct IronmonScript* s, bool down, int x, int y) {
	lua_State* L = s->L;
	if (!_formsFunction(L, "frame")) {
		return false;
	}
	lua_pushboolean(L, down);
	lua_pushinteger(L, x);
	lua_pushinteger(L, y);
	if (lua_pcall(L, 3, 1, 0) != LUA_OK) {
		_logf(s, "[shim] forms frame error: %s", lua_tostring(L, -1));
		lua_pop(L, 1);
		return false;
	}
	bool active = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return active;
}

bool ironmonScriptTakeKeyboardRequest(struct IronmonScript* s, struct IronmonKeyboardRequest* out) {
	if (!s->keyboardPending) {
		return false;
	}
	*out = s->keyboard;
	s->keyboardPending = false;
	return true;
}

void ironmonScriptKeyboardDone(struct IronmonScript* s, const char* text) {
	lua_State* L = s->L;
	if (!_formsFunction(L, "keyboardDone")) {
		return;
	}
	if (text) {
		lua_pushstring(L, text);
	} else {
		lua_pushnil(L);
	}
	if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
		_logf(s, "[shim] keyboard result error: %s", lua_tostring(L, -1));
		lua_pop(L, 1);
	}
}

// h.randomize({args after "cli"}) -> exit code, stdout text, stderr text (the native randomizer port)
static int helper_randomize(lua_State* L) {
	struct IronmonScript* s = _script(L);
	luaL_checktype(L, 1, LUA_TTABLE);
	int argc = (int) luaL_len(L, 1);
	if (argc > 32) argc = 32;
	const char* argv[32];
	for (int i = 0; i < argc; ++i) {
		lua_geti(L, 1, i + 1);
		argv[i] = lua_tostring(L, -1); // the strings stay alive in the args table
		lua_pop(L, 1);
		if (!argv[i]) argv[i] = "";
	}
	char* out = NULL;
	char* err = NULL;
	int64_t seed = 0;
	uint32_t ms = 0, phase[4] = { 0, 0, 0, 0 };
	_logf(s, "[shim] New Run: native randomizer (UPR ZX 4.6.1 port) starting");
	int code = ironmonRandomize(argc, argv, &out, &err, &seed, &ms, phase);
	if (code == 0) {
		_logf(s, "[shim] New Run: randomized seed %lld in %u ms (read %u, load %u, randomize %u, write %u)", (long long) seed,
		      (unsigned) ms, (unsigned) phase[0], (unsigned) phase[1], (unsigned) phase[2], (unsigned) phase[3]);
		_logf(s, "[shim] New Run: write phase: %s", ironmonRandomizeWriteDetail());
	} else {
		_logf(s, "[shim] New Run: randomizer failed (exit %d, %u ms): %s", code, (unsigned) ms, err ? err : "");
	}
	lua_pushinteger(L, code);
	lua_pushstring(L, out ? out : "");
	lua_pushstring(L, err ? err : "");
	free(out);
	free(err);
	return 3;
}

static const char* const OS_EXECUTE_LUA =
	"local h = ...\n"
	"return function(cmd)\n"
	"  if cmd == nil then return false end\n" // "is a shell available?" -> no
	"  local out = cmd:match('>%s*\"([^\"]+)\"')\n"
	"  local function finish(lines)\n"
	"    if out then\n"
	"      local f = io.open(out, 'w')\n"
	"      if f then for _, l in ipairs(lines) do f:write(l, '\\n') end f:close() end\n"
	"    end\n"
	"    return true, 'exit', 0\n"
	"  end\n"
	"  local dir = cmd:match('^mkdir %-p \"([^\"]+)\"')\n"
	"  if dir then\n"
	"    if h.mkdirp(dir) then return finish({}) end\n"
	"    return nil, 'exit', 1\n"
	"  end\n"
	"  dir = cmd:match('^ls %-A \"([^\"]+)\"')\n"
	"  if dir then\n"
	"    local names = h.listdir(dir)\n"
	"    if not names then return nil, 'exit', 2 end\n"
	"    table.sort(names)\n"
	"    return finish(names)\n"
	"  end\n"
	// The tracker's New Run ("Generate ROM each time"): java -Xmx4608M -jar "<jar>" cli -s .. -i .. -o .. -l >out 2>err
	"  local cli = cmd:match('%-jar%s+\"[^\"]*\"%s+cli%s+(.*)$') or cmd:match('%-jar%s+%S+%s+cli%s+(.*)$')\n"
	"  if cli then\n"
	"    local args, outFile, errFile, i = {}, nil, nil, 1\n"
	"    while i <= #cli do\n"
	"      if cli:sub(i, i):match('%s') then i = i + 1 else\n"
	"        local redirect\n"
	"        if cli:sub(i, i + 1) == '2>' then redirect = 'err'; i = i + 2\n"
	"        elseif cli:sub(i, i) == '>' then redirect = 'out'; i = i + 1 end\n"
	"        while cli:sub(i, i) ~= '' and cli:sub(i, i):match('%s') do i = i + 1 end\n"
	"        local tok\n"
	"        if cli:sub(i, i) == '\"' then\n"
	"          local j = cli:find('\"', i + 1, true) or (#cli + 1)\n"
	"          tok = cli:sub(i + 1, j - 1); i = j + 1\n"
	"        else\n"
	"          local j = cli:find('%s', i) or (#cli + 1)\n"
	"          tok = cli:sub(i, j - 1); i = j\n"
	"        end\n"
	"        if redirect == 'out' then outFile = tok elseif redirect == 'err' then errFile = tok\n"
	"        else args[#args + 1] = tok end\n"
	"      end\n"
	"    end\n"
	"    local code, so, se = h.randomize(args)\n"
	"    for _, pair in ipairs({ { outFile, so }, { errFile, se } }) do\n"
	"      if pair[1] then local f = io.open(pair[1], 'w'); if f then f:write(pair[2] or ''); f:close() end end\n"
	"    end\n"
	"    if code == 0 then return true, 'exit', 0 end\n"
	"    return nil, 'exit', code\n"
	"  end\n"
	"  h.log('[shim] os.execute not available: ' .. cmd)\n"
	"  return nil, 'exit', 1\n"
	"end\n";

// ---------------------------------------------------------------- fast binary writes (3DS)
//
// The tracker copies the 16 MB ROM (and its log) to "PreviousAttempt" files on every New Run, in 8 KB pieces
// (FileManager.CopyFile). This SD card path writes ~1.2 MB/s but reads ~10 MB/s, so io.open(path, "wb") gets a
// handle that compares each write with what the file already holds and rewrites only the 4 KB blocks that differ,
// then trims the file to its new length on close. Same bytes on disk as a plain "wb" write. Only write/flush/
// setvbuf/close are offered: all the tracker uses on "wb" handles. Other modes are untouched; "rb" gets a 64 KB
// buffer. Off the 3DS the plain io.open is used.
#ifdef __3DS__
#include <3ds.h>
#define FSW_META "ironmon.fsw"
struct Fsw {
	Handle h;
	FS_Archive arch;
	bool open;
	bool ok;
	u64 oldSize, off, changed;
	u64 startMs;
	u64 cacheAt;   // file offset of cache[0]
	u32 cacheLen;  // valid bytes in cache (0 = empty)
	uint8_t* cache; // 64 KB read-ahead of the old contents
	char path[256];
};
#define FSW_CACHE (64 * 1024)

static int fsw_open(lua_State* L) {
	const char* path = luaL_checkstring(L, 1);
	const char* p = strncmp(path, "sdmc:", 5) == 0 ? path + 5 : path;
	if (p[0] != '/' || strlen(p) >= sizeof(((struct Fsw*) 0)->path)) {
		return 0; // relative or very long path: plain io.open
	}
	struct Fsw* w = lua_newuserdatauv(L, sizeof(*w), 0);
	memset(w, 0, sizeof(*w));
	if (R_FAILED(FSUSER_OpenArchive(&w->arch, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")))) {
		return 0;
	}
	if (R_FAILED(FSUSER_OpenFile(&w->h, w->arch, fsMakePath(PATH_ASCII, p), FS_OPEN_READ | FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) {
		FSUSER_CloseArchive(w->arch);
		return 0;
	}
	if (R_FAILED(FSFILE_GetSize(w->h, &w->oldSize))) {
		w->oldSize = 0;
	}
	w->open = true;
	w->ok = true;
	w->startMs = osGetTime();
	snprintf(w->path, sizeof(w->path), "%s", p);
	luaL_setmetatable(L, FSW_META);
	return 1;
}

static bool _fswPut(struct Fsw* w, u64 at, const void* data, size_t n) {
	u32 done = 0;
	bool ok = R_SUCCEEDED(FSFILE_Write(w->h, &done, at, data, n, 0)) && done == n;
	w->changed += n;
	return ok;
}

// Old contents at [at, at + n) (n <= 4096, inside the old size), via the read-ahead cache. NULL on a read error.
static const uint8_t* _fswOld(struct Fsw* w, u64 at, size_t n) {
	if (!w->cache) {
		w->cache = malloc(FSW_CACHE);
		if (!w->cache) {
			return NULL;
		}
	}
	if (!w->cacheLen || at < w->cacheAt || at + n > w->cacheAt + w->cacheLen) {
		u64 left = w->oldSize - at;
		u32 want = left < FSW_CACHE ? (u32) left : FSW_CACHE, got = 0;
		if (R_FAILED(FSFILE_Read(w->h, &got, at, w->cache, want)) || got < n) {
			w->cacheLen = 0;
			return NULL;
		}
		w->cacheAt = at;
		w->cacheLen = got;
	}
	return w->cache + (at - w->cacheAt);
}

static int fsw_write(lua_State* L) {
	struct Fsw* w = luaL_checkudata(L, 1, FSW_META);
	int n = lua_gettop(L);
	enum { BLOCK = 4096 };
	for (int a = 2; a <= n && w->open; ++a) {
		size_t len;
		const uint8_t* data = (const uint8_t*) luaL_checklstring(L, a, &len); // numbers convert like file:write
		size_t i = 0;
		while (i < len && w->ok) {
			u64 at = w->off + i;
			if (at >= w->oldSize) { // past the old end: plain write of the rest
				w->ok = _fswPut(w, at, data + i, len - i);
				break;
			}
			size_t b = len - i < BLOCK ? len - i : BLOCK;
			if (at + b > w->oldSize) {
				b = (size_t) (w->oldSize - at);
			}
			const uint8_t* old = _fswOld(w, at, b);
			if (!old || memcmp(old, data + i, b)) {
				w->ok = _fswPut(w, at, data + i, b);
			}
			i += b;
		}
		w->off += len;
	}
	lua_settop(L, 1);
	return 1; // the handle, like file:write
}

static int fsw_flush(lua_State* L) {
	luaL_checkudata(L, 1, FSW_META);
	lua_settop(L, 1);
	return 1;
}

static int fsw_setvbuf(lua_State* L) {
	luaL_checkudata(L, 1, FSW_META);
	lua_pushboolean(L, 1);
	return 1;
}

static bool _fswClose(struct Fsw* w) {
	if (!w->open) {
		return w->ok;
	}
	w->open = false;
	if (w->ok && w->off != w->oldSize) {
		w->ok = R_SUCCEEDED(FSFILE_SetSize(w->h, w->off));
	}
	w->ok = R_SUCCEEDED(FSFILE_Close(w->h)) && w->ok;
	FSUSER_CloseArchive(w->arch);
	free(w->cache);
	w->cache = NULL;
	return w->ok;
}

static int fsw_close(lua_State* L) {
	struct Fsw* w = luaL_checkudata(L, 1, FSW_META);
	bool wasOpen = w->open;
	bool ok = _fswClose(w);
	if (wasOpen && w->off >= (1u << 20)) {
		struct IronmonScript* s = _script(L);
		if (s) {
			_logf(s, "[shim] fast write: %s, %llu KB, %llu KB changed, %llu ms%s", w->path, (unsigned long long) (w->off >> 10),
			      (unsigned long long) (w->changed >> 10), (unsigned long long) (osGetTime() - w->startMs), ok ? "" : " FAILED");
		}
	}
	if (!ok) {
		lua_pushnil(L);
		lua_pushstring(L, "write failed");
		return 2;
	}
	lua_pushboolean(L, 1);
	return 1;
}

static int fsw_gc(lua_State* L) {
	_fswClose(luaL_checkudata(L, 1, FSW_META));
	return 0;
}

static void _installFastWrite(lua_State* L) {
	static const luaL_Reg methods[] = {
		{ "write", fsw_write }, { "flush", fsw_flush }, { "setvbuf", fsw_setvbuf }, { "close", fsw_close }, { NULL, NULL }
	};
	luaL_newmetatable(L, FSW_META);
	luaL_newlib(L, methods);
	lua_setfield(L, -2, "__index");
	lua_pushcfunction(L, fsw_gc);
	lua_setfield(L, -2, "__gc");
	lua_pushcfunction(L, fsw_gc);
	lua_setfield(L, -2, "__close");
	lua_pop(L, 1);
	lua_pushcfunction(L, fsw_open);
	lua_setglobal(L, "__ironmon_fsw_open");
	static const char* const WRAP =
	    "do\n"
	    "  local rawopen, rawclose, fswopen = io.open, io.close, __ironmon_fsw_open\n"
	    "  __ironmon_fsw_open = nil\n"
	    "  io.open = function(path, mode)\n"
	    "    if mode == 'wb' and type(path) == 'string' then\n"
	    "      local w = fswopen(path)\n"
	    "      if w then return w end\n"
	    "    end\n"
	    "    local f, e, c = rawopen(path, mode)\n"
	    "    if f and mode == 'rb' then f:setvbuf('full', 65536) end\n"
	    "    return f, e, c\n"
	    "  end\n"
	    "  io.close = function(f, ...)\n"
	    "    if f ~= nil and io.type(f) == nil and type(f) == 'userdata' then return f:close() end\n"
	    "    return rawclose(f, ...)\n"
	    "  end\n"
	    "end\n";
	if (luaL_dostring(L, WRAP) != LUA_OK) {
		lua_pop(L, 1);
	}
}
#endif

static void _installOsExecute(lua_State* L) {
	if (luaL_loadstring(L, OS_EXECUTE_LUA) != LUA_OK) {
		lua_pop(L, 1);
		return;
	}
	lua_newtable(L);
	lua_pushcfunction(L, helper_mkdirp);
	lua_setfield(L, -2, "mkdirp");
	lua_pushcfunction(L, helper_listdir);
	lua_setfield(L, -2, "listdir");
	lua_pushcfunction(L, helper_log);
	lua_setfield(L, -2, "log");
	lua_pushcfunction(L, helper_randomize);
	lua_setfield(L, -2, "randomize");
	if (lua_pcall(L, 1, 1, 0) != LUA_OK) {
		lua_pop(L, 1);
		return;
	}
	lua_getglobal(L, "os");
	lua_insert(L, -2);
	lua_setfield(L, -2, "execute");
	lua_pop(L, 1);
}

// ---------------------------------------------------------------- not-yet-implemented APIs

// Names the tracker uses for feature detection: these must stay nil, never a stub.
static const char* const MUST_STAY_NIL[] = {
	"console.createBuffer", // its presence means "running on mGBA"
	NULL
};

static int _stub(lua_State* L) {
	const char* name = lua_tostring(L, lua_upvalueindex(1));
	if (!lua_toboolean(L, lua_upvalueindex(2))) {
		_logf(_script(L), "[shim] not implemented yet: %s", name);
		lua_pushboolean(L, 1);
		lua_replace(L, lua_upvalueindex(2));
	}
	return 0;
}

// __index for each API table: unknown functions become logged no-ops, cached in the table.
static int _missingIndex(lua_State* L) {
	const char* ns = lua_tostring(L, lua_upvalueindex(1));
	const char* key = lua_tostring(L, 2);
	if (!key) {
		return 0;
	}
	char full[128];
	snprintf(full, sizeof(full), "%s.%s", ns, key);
	size_t i;
	for (i = 0; MUST_STAY_NIL[i]; ++i) {
		if (strcmp(MUST_STAY_NIL[i], full) == 0) {
			return 0;
		}
	}
	lua_pushstring(L, full);
	lua_pushboolean(L, 0);
	lua_pushcclosure(L, _stub, 2); // stack: t, key, stub
	lua_pushvalue(L, 2);
	lua_pushvalue(L, -2);
	lua_rawset(L, 1); // cache: t[key] = stub
	return 1;          // the stub (still on top after rawset popped key + copy)
}

static void _installTable(lua_State* L, const char* name, const luaL_Reg* funcs) {
	lua_newtable(L);
	if (funcs) {
		luaL_setfuncs(L, funcs, 0);
	}
	lua_newtable(L);
	lua_pushstring(L, name);
	lua_pushcclosure(L, _missingIndex, 1);
	lua_setfield(L, -2, "__index");
	lua_setmetatable(L, -2);
	lua_setglobal(L, name);
}

// ---------------------------------------------------------------- lifecycle

struct IronmonScript* ironmonScriptCreate(const struct IronmonHost* host) {
	struct IronmonScript* s = calloc(1, sizeof(*s));
	if (!s) {
		return NULL;
	}
	s->host = *host;
	s->coRef = LUA_NOREF;
	s->L = luaL_newstate();
	if (!s->L) {
		free(s);
		return NULL;
	}
	lua_State* L = s->L;
	luaL_openlibs(L);

	lua_pushlightuserdata(L, s);
	lua_setfield(L, LUA_REGISTRYINDEX, HOST_KEY);
	lua_newtable(L);
	lua_setfield(L, LUA_REGISTRYINDEX, EXIT_KEY);

	_installTable(L, "memory", MEMORY);
	_installTable(L, "emu", EMU);
	_installTable(L, "client", CLIENT);
	_installTable(L, "gameinfo", GAMEINFO);
	_installTable(L, "console", CONSOLE);
	_installTable(L, "event", EVENT);
	_installTable(L, "gui", GUI);
	_installTable(L, "forms", NULL);
	_installTable(L, "joypad", JOYPAD);
	_installTable(L, "input", INPUT);
	_installTable(L, "savestate", SAVESTATE);
	_installTable(L, "memorysavestate", MEMORYSAVESTATE);
	_installTable(L, "comm", NULL);

	// print -> console.log (the tracker does the same once it detects BizHawk)
	lua_pushcfunction(L, console_log);
	lua_setglobal(L, "print");

	_installOsExecute(L);
	_installForms(L); // after the forms table exists: fills in forms.* (unknown names stay logged stubs)
	lua_getglobal(L, "io");
	lua_pushnil(L);
	lua_setfield(L, -2, "popen");
	lua_pop(L, 1);
#ifdef __3DS__
	_installFastWrite(L);
#endif
	return s;
}

void ironmonScriptDestroy(struct IronmonScript* s) {
	if (!s) {
		return;
	}
	lua_close(s->L);
	free(s);
}

struct lua_State* ironmonScriptLuaState(struct IronmonScript* s) {
	return s->L;
}

static bool _prepare(struct IronmonScript* s, int loadStatus) {
	if (loadStatus != LUA_OK) {
		_logf(s, "[shim] failed to load script: %s", lua_tostring(s->co, -1));
		s->state = IRONMON_SCRIPT_ERROR;
		return false;
	}
	s->state = IRONMON_SCRIPT_RUNNING;
	return true;
}

static void _newCoroutine(struct IronmonScript* s) {
	if (s->coRef != LUA_NOREF) {
		luaL_unref(s->L, LUA_REGISTRYINDEX, s->coRef);
	}
	s->co = lua_newthread(s->L);
	s->coRef = luaL_ref(s->L, LUA_REGISTRYINDEX);
}

bool ironmonScriptLoadFile(struct IronmonScript* s, const char* path) {
	_newCoroutine(s);
	return _prepare(s, luaL_loadfile(s->co, path));
}

bool ironmonScriptLoadString(struct IronmonScript* s, const char* code, const char* chunkName) {
	_newCoroutine(s);
	return _prepare(s, luaL_loadbuffer(s->co, code, strlen(code), chunkName));
}

static enum IronmonScriptState _scriptFrame(struct IronmonScript* s);

enum IronmonScriptState ironmonScriptFrame(struct IronmonScript* s) {
	enum IronmonScriptState state = _scriptFrame(s);
	if (s->injectedFrames > 0 && --s->injectedFrames == 0) {
		s->injectedKeys = 0;
	}
	return state;
}

bool ironmonScriptPressControl(struct IronmonScript* s, const char* control) {
	lua_State* L = s->L;
	uint32_t keys = 0;
	lua_getglobal(L, "Options");
	if (lua_istable(L, -1)) {
		lua_getfield(L, -1, "CONTROLS");
		if (lua_istable(L, -1)) {
			lua_getfield(L, -1, control);
			const char* binding = lua_tostring(L, -1);
			// "A, B, Start" -> bits, by the names joypad.get() uses
			while (binding && *binding) {
				while (*binding == ' ' || *binding == ',') {
					++binding;
				}
				size_t len = strcspn(binding, ",");
				while (len && binding[len - 1] == ' ') {
					--len;
				}
				size_t i;
				for (i = 0; i < sizeof(GBA_BUTTONS) / sizeof(*GBA_BUTTONS); ++i) {
					if (len && strlen(GBA_BUTTONS[i]) == len && !strncmp(GBA_BUTTONS[i], binding, len)) {
						keys |= 1u << i;
					}
				}
				binding += strcspn(binding, ",");
			}
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
	}
	lua_pop(L, 1);
	if (!keys) {
		_logf(s, "[shim] no button bound to tracker control '%s'", control);
		return false;
	}
	s->injectedKeys = keys;
	s->injectedFrames = IRONMON_PRESS_FRAMES;
	return true;
}

int ironmonScriptCompile(struct IronmonScript* s, const char* code) {
	if (luaL_loadstring(s->L, code) != LUA_OK) {
		_logf(s, "[shim] compile error: %s", lua_tostring(s->L, -1));
		lua_pop(s->L, 1);
		return -1;
	}
	return luaL_ref(s->L, LUA_REGISTRYINDEX);
}

bool ironmonScriptCallBool(struct IronmonScript* s, int handle) {
	if (handle < 0) {
		return false;
	}
	lua_State* L = s->L;
	lua_rawgeti(L, LUA_REGISTRYINDEX, handle);
	if (lua_pcall(L, 0, 1, 0) != LUA_OK) {
		lua_pop(L, 1); // checks run every frame: errors (e.g. tracker not loaded yet) just mean false
		return false;
	}
	bool result = lua_toboolean(L, -1);
	lua_pop(L, 1);
	return result;
}

static enum IronmonScriptState _scriptFrame(struct IronmonScript* s) {
	if (s->state != IRONMON_SCRIPT_RUNNING) {
		return s->state;
	}
	int nresults = 0;
	int status = lua_resume(s->co, s->L, 0, &nresults);
	if (status == LUA_YIELD) {
		lua_pop(s->co, nresults);
		return s->state;
	}
	if (status == LUA_OK) {
		s->state = IRONMON_SCRIPT_FINISHED;
		_logf(s, "[shim] script finished");
		return s->state;
	}
	const char* msg = lua_tostring(s->co, -1);
	luaL_traceback(s->L, s->co, msg ? msg : "(error object is not a string)", 0);
	_logf(s, "[shim] script error: %s", lua_tostring(s->L, -1));
	lua_pop(s->L, 1);
	s->state = IRONMON_SCRIPT_ERROR;
	return s->state;
}

enum IronmonScriptState ironmonScriptState(const struct IronmonScript* s) {
	return s->state;
}

bool ironmonScriptRunString(struct IronmonScript* s, const char* code) {
	if (luaL_dostring(s->L, code) != LUA_OK) {
		_logf(s, "[shim] lua error: %s", lua_tostring(s->L, -1));
		lua_pop(s->L, 1);
		return false;
	}
	return true;
}

void ironmonScriptRunExitHandlers(struct IronmonScript* s) {
	lua_State* L = s->L;
	lua_getfield(L, LUA_REGISTRYINDEX, EXIT_KEY);
	lua_Integer n = (lua_Integer) lua_rawlen(L, -1);
	lua_Integer i;
	for (i = 1; i <= n; ++i) {
		lua_rawgeti(L, -1, i);
		if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
			_logf(s, "[shim] onexit handler error: %s", lua_tostring(L, -1));
			lua_pop(L, 1);
		}
	}
	lua_pop(L, 1);
}
