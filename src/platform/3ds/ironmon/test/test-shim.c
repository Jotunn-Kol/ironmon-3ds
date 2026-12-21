/* ironmon-3ds: off-device unit tests for the BizHawk shim (runs on a PC, no 3DS needed).
 * Usage: test-shim <path to Ironmon-Tracker checkout>
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "../bizhawk-shim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "lauxlib.h"
#include "lua.h"

// ---- fake GBA memory -------------------------------------------------------------
static uint8_t ewram[0x40000];
static uint8_t iwram[0x8000];
static uint8_t rom[0x200];
static uint32_t frames;
static char lastLog[1024];
static int logCount;

static uint8_t* _ptr(uint32_t a) {
	switch (a >> 24) {
	case 0x02: return &ewram[a & 0x3FFFF];
	case 0x03: return &iwram[a & 0x7FFF];
	case 0x08: return (a & 0xFFFFFF) < sizeof(rom) ? &rom[a & 0xFFFFFF] : NULL;
	default: return NULL;
	}
}
static uint32_t r8(void* c, uint32_t a) { (void) c; uint8_t* p = _ptr(a); return p ? *p : 0; }
static uint32_t r16(void* c, uint32_t a) { return r8(c, a) | (r8(c, a + 1) << 8); }
static uint32_t r32(void* c, uint32_t a) { return r16(c, a) | (r16(c, a + 2) << 16); }
static void w8(void* c, uint32_t a, uint8_t v) { (void) c; uint8_t* p = _ptr(a); if (p) *p = v; }
static void w16(void* c, uint32_t a, uint16_t v) { w8(c, a, v & 0xFF); w8(c, a + 1, v >> 8); }
static void w32(void* c, uint32_t a, uint32_t v) { w16(c, a, v & 0xFFFF); w16(c, a + 2, v >> 16); }
static uint32_t fc(void* c) { (void) c; return frames; }
static const char* name(void* c) { (void) c; return "POKEMON EMER"; }
static const char* hash(void* c) { (void) c; return "F3AE088181BF583E55DAF962A92BB46F4F1D07B7"; }
static void logLine(void* c, const char* l) { (void) c; ++logCount; snprintf(lastLog, sizeof(lastLog), "%s", l); }

static uint32_t heldKeys;
static uint32_t keys(void* c) { (void) c; return heldKeys; }
static bool mouse(void* c, int* x, int* y) { (void) c; *x = 12; *y = 34; return true; }

// Recording gui backend: remembers the last call of each kind.
static struct {
	char kind[16];
	int a, b, c, d, e, f, g, h;
	bool hasLine, hasFill, hasBack;
	uint32_t c1, c2;
	char text[128];
	int size, style;
	int nAdv;
	float adv[8];
} rec;
static void gRect(void* x, int a, int b, int c, int d, bool hl, uint32_t l, bool hf, uint32_t f) {
	(void) x; snprintf(rec.kind, sizeof(rec.kind), "rect"); rec.a = a; rec.b = b; rec.c = c; rec.d = d;
	rec.hasLine = hl; rec.c1 = l; rec.hasFill = hf; rec.c2 = f;
}
static void gText(void* x, int a, int b, const char* t, uint32_t fore, bool hb, uint32_t back, int size, int style,
                  const float* adv, int nAdv) {
	rec.nAdv = adv ? nAdv : -1;
	for (int i = 0; adv && i < nAdv && i < 8; ++i) rec.adv[i] = adv[i];
	(void) x; snprintf(rec.kind, sizeof(rec.kind), "text"); rec.a = a; rec.b = b; snprintf(rec.text, sizeof(rec.text), "%s", t);
	rec.c1 = fore; rec.hasBack = hb; rec.c2 = back; rec.size = size; rec.style = style;
}
static void gImage(void* x, const char* p, int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh) {
	(void) x; snprintf(rec.kind, sizeof(rec.kind), "image"); snprintf(rec.text, sizeof(rec.text), "%s", p);
	rec.a = sx; rec.b = sy; rec.c = sw; rec.d = sh; rec.e = dx; rec.f = dy; rec.g = dw; rec.h = dh;
}
// Recording overlay (forms pop-ups): counts rects, joins every drawn string with '|'.
static int ovRects;
static char ovTexts[8192];
static void oClear(void* x) { (void) x; ovRects = 0; ovTexts[0] = 0; }
static void oRect(void* x, int a, int b, int c, int d, uint32_t col) { (void) x; (void) a; (void) b; (void) c; (void) d; (void) col; ++ovRects; }
static void oText(void* x, int a, int b, const char* s, uint32_t col, int size, bool bold) {
	(void) x; (void) a; (void) b; (void) col; (void) size; (void) bold;
	size_t n = strlen(ovTexts);
	snprintf(ovTexts + n, sizeof(ovTexts) - n, "%s|", s);
}
static float oMeasure(void* x, const char* s, int size, bool bold) { (void) x; (void) bold; return (float) (strlen(s) * 6 * size / 12); }
static const struct IronmonGui GUI_REC = {
	.rect = gRect, .text = gText, .image = gImage,
	.overlayClear = oClear, .overlayRect = oRect, .overlayText = oText, .measureText = oMeasure,
};

static const struct IronmonHost HOST = {
	.read8 = r8, .read16 = r16, .read32 = r32, .write8 = w8, .write16 = w16, .write32 = w32,
	.frameCount = fc, .romName = name, .romHash = hash, .log = logLine, .gbaKeys = keys, .mouse = mouse, .gui = &GUI_REC,
};

// ---- tiny test harness -----------------------------------------------------------
static int passed, failed;
#define CHECK(cond, what) do { if (cond) { ++passed; } else { ++failed; printf("FAIL: %s  (%s:%d)\n", what, __FILE__, __LINE__); } } while (0)

// Runs a Lua snippet that must return a value; returns it as an integer (or -999999 on error).
static long long evalInt(struct IronmonScript* s, const char* code) {
	lua_State* L = ironmonScriptLuaState(s);
	if (luaL_dostring(L, code) != LUA_OK) {
		printf("  lua error in [%s]: %s\n", code, lua_tostring(L, -1));
		lua_pop(L, 1);
		return -999999;
	}
	long long v = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return v;
}

static const char* evalStr(struct IronmonScript* s, const char* code, char* out, size_t n) {
	lua_State* L = ironmonScriptLuaState(s);
	if (luaL_dostring(L, code) != LUA_OK) {
		snprintf(out, n, "ERROR: %s", lua_tostring(L, -1));
		lua_pop(L, 1);
		return out;
	}
	snprintf(out, n, "%s", lua_isnil(L, -1) ? "nil" : lua_tostring(L, -1));
	lua_pop(L, 1);
	return out;
}

static void testMemoryReads(void) {
	struct IronmonScript* s = ironmonScriptCreate(&HOST);
	// Known bytes at EWRAM 0x02024284: 11 22 33 44 55 66
	const uint8_t bytes[] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };
	memcpy(&ewram[0x24284], bytes, sizeof(bytes));

	CHECK(evalInt(s, "return memory.read_u8(0x24284, 'EWRAM')") == 0x11, "read_u8 EWRAM offset");
	CHECK(evalInt(s, "return memory.read_u8(0x02024284)") == 0x11, "read_u8 full bus address, no domain");
	CHECK(evalInt(s, "return memory.read_u16_le(0x24284, 'EWRAM')") == 0x2211, "read_u16_le aligned");
	CHECK(evalInt(s, "return memory.read_u32_le(0x24284, 'EWRAM')") == 0x44332211, "read_u32_le aligned");
	CHECK(evalInt(s, "return memory.read_u16_le(0x24285, 'EWRAM')") == 0x3322, "read_u16_le unaligned");
	CHECK(evalInt(s, "return memory.read_u32_le(0x24285, 'EWRAM')") == 0x55443322, "read_u32_le unaligned");
	CHECK(evalInt(s, "return memory.read_u16_be(0x24284, 'EWRAM')") == 0x1122, "read_u16_be");
	CHECK(evalInt(s, "return memory.read_u32_be(0x24284, 'EWRAM')") == 0x11223344, "read_u32_be");

	ewram[0x100] = 0xFE; ewram[0x101] = 0xFF;
	CHECK(evalInt(s, "return memory.read_s8(0x100, 'EWRAM')") == -2, "read_s8 sign");
	CHECK(evalInt(s, "return memory.read_s16_le(0x100, 'EWRAM')") == -2, "read_s16_le sign");
	CHECK(evalInt(s, "return memory.read_u16_le(0x100, 'EWRAM')") == 0xFFFE, "read_u16_le unsigned");

	iwram[0x5D8C] = 0x78; iwram[0x5D8D] = 0x56; iwram[0x5D8E] = 0x34; iwram[0x5D8F] = 0x12;
	CHECK(evalInt(s, "return memory.read_u32_le(0x5D8C, 'IWRAM')") == 0x12345678, "IWRAM domain");
	rom[0xAC] = 'B'; rom[0xAD] = 'P'; rom[0xAE] = 'E'; rom[0xAF] = 'E';
	CHECK(evalInt(s, "return memory.read_u32_le(0xAC, 'ROM')") == 0x45455042, "ROM domain (game code bytes)");

	// Addresses built with float math, as the tracker does
	CHECK(evalInt(s, "return memory.read_u8(2^25 + 0x24284)") == 0x11, "float address accepted");
	CHECK(evalInt(s, "return math.type(memory.read_u8(0x02024284)) == 'integer' and 1 or 0") == 1, "results are integers");

	int before = logCount;
	CHECK(evalInt(s, "return memory.read_u32_le(0x3FFFE, 'EWRAM')") == 0, "out of range read returns 0");
	CHECK(logCount == before + 1 && strstr(lastLog, "out of range"), "out of range read is logged");

	char buf[256];
	CHECK(strstr(evalStr(s, "return memory.read_u8(0, 'VRAM')", buf, sizeof(buf)), "unknown domain") != NULL, "unknown domain raises error");
	ironmonScriptDestroy(s);
}

static void testMemoryWrites(void) {
	struct IronmonScript* s = ironmonScriptCreate(&HOST);
	evalInt(s, "memory.write_u32_le(0x200, 0xCAFEBABE, 'EWRAM') return 0");
	CHECK(ewram[0x200] == 0xBE && ewram[0x203] == 0xCA, "write_u32_le bytes");
	evalInt(s, "memory.write_u16_le(0x301, 0xBEEF, 'EWRAM') return 0");
	CHECK(ewram[0x301] == 0xEF && ewram[0x302] == 0xBE, "write_u16_le unaligned");
	evalInt(s, "memory.write_u8(0x02000400, 0x1FF) return 0");
	CHECK(ewram[0x400] == 0xFF, "write_u8 masks to 8 bits");
	CHECK(evalInt(s, "memory.write_u16_be(0x500, 0x1234, 'EWRAM') return memory.read_u16_be(0x500, 'EWRAM')") == 0x1234, "write/read u16_be round trip");
	ironmonScriptDestroy(s);
}

static void testEnvironment(void) {
	struct IronmonScript* s = ironmonScriptCreate(&HOST);
	char buf[256];
	CHECK(strcmp(evalStr(s, "return console.createBuffer == nil and 'nil' or 'set'", buf, sizeof(buf)), "nil") == 0,
	      "console.createBuffer stays nil (BizHawk detection)");
	CHECK(strcmp(evalStr(s, "return client.getversion()", buf, sizeof(buf)), IRONMON_BIZHAWK_VERSION) == 0, "client.getversion");
	CHECK(strcmp(evalStr(s, "return gameinfo.getromname()", buf, sizeof(buf)), "POKEMON EMER") == 0, "gameinfo.getromname");
	CHECK(strcmp(evalStr(s, "return gameinfo.getromhash()", buf, sizeof(buf)), "F3AE088181BF583E55DAF962A92BB46F4F1D07B7") == 0, "gameinfo.getromhash");

	int before = logCount;
	evalInt(s, "forms.setlocation(1, 2, 3) forms.setlocation(4, 5, 6) return 0");
	CHECK(logCount == before + 1 && strstr(lastLog, "forms.setlocation"), "unimplemented API is a no-op, logged once");

	evalInt(s, "console.log('hello', 42, true) return 0");
	CHECK(strcmp(lastLog, "hello 42 true") == 0, "console.log joins arguments");
	evalInt(s, "print('via print') return 0");
	CHECK(strcmp(lastLog, "via print") == 0, "print goes to the log");

	CHECK(evalInt(s, "local ok = os.execute('dir /b') return ok == nil and 1 or 0") == 1, "os.execute reports failure for unknown commands");
	CHECK(evalInt(s, "return os.execute() == false and 1 or 0") == 1, "os.execute() says no shell");
	CHECK(evalInt(s, "return client.get_approx_framerate()") == 60, "client.get_approx_framerate");

	heldKeys = (1 << 0) | (1 << 1) | (1 << 3); // A + B + Start: the tracker's default New Run combo
	CHECK(evalInt(s, "local j = joypad.get() return (j.A and j.B and j.Start and not j.Select and not j.L) and 1 or 0") == 1,
	      "joypad.get maps mGBA key bits to BizHawk button names");
	heldKeys = 0;
	CHECK(evalInt(s, "local m = input.getmouse() return (m.X == 12 and m.Y == 34 and m.Left == true and m.Wheel == 0) and 1 or 0") == 1,
	      "input.getmouse returns BizHawk's mouse table");

	// The exact command shapes FileManager.createFolder / getFilesFromDirectory build on Linux
	const char* fsTest =
		"local base = os.tmpname() os.remove(base)\n"
		"local ok = os.execute(string.format('mkdir -p \"%s/a/b\" >\"%s.out\"', base, base))\n"
		"if not ok then return 'mkdir failed' end\n"
		"io.open(base .. '/a/b/Emerald2.gba', 'w'):close()\n"
		"io.open(base .. '/a/b/Emerald1.gba', 'w'):close()\n"
		"ok = os.execute(string.format('ls -A \"%s/a/b\" >\"%s.out\" 2>\"%s.err\"', base, base, base))\n"
		"if not ok then return 'ls failed' end\n"
		"local lines = {} for l in io.lines(base .. '.out') do lines[#lines + 1] = l end\n"
		"local missing = os.execute(string.format('ls -A \"%s/nope\" >\"%s.out\"', base, base))\n"
		"os.remove(base .. '/a/b/Emerald1.gba') os.remove(base .. '/a/b/Emerald2.gba')\n"
		"os.remove(base .. '/a/b') os.remove(base .. '/a') os.remove(base) os.remove(base .. '.out') os.remove(base .. '.err')\n"
		"if missing ~= nil then return 'ls on missing folder should fail' end\n"
		"return table.concat(lines, ',')\n";
	CHECK(strcmp(evalStr(s, fsTest, buf, sizeof(buf)), "Emerald1.gba,Emerald2.gba") == 0, "os.execute mkdir -p + ls -A emulation");
	if (strcmp(buf, "Emerald1.gba,Emerald2.gba") != 0) {
		printf("  got: %s\n", buf);
	}
	CHECK(evalInt(s, "return io.popen == nil and 1 or 0") == 1, "io.popen removed");
	// New Run: the tracker's java command line goes to the native randomizer (arguments + redirects parsed like a shell)
	static const char* const javaMissing =
		"local base = os.tmpname()\n"
		"local ok, how, code = os.execute(string.format('java -Xmx4608M -jar \"%s/q/PokeRandoZX.jar\" cli -s \"%s/none.rnqs\" "
		"-i \"%s/none.gba\" -o \"%s/out.gba\" -l >\"%s.out\" 2>\"%s.err\"', base, base, base, base, base, base))\n"
		"local e = io.open(base .. '.err'):read('a') local o = io.open(base .. '.out'):read('a')\n"
		"os.remove(base .. '.out') os.remove(base .. '.err') os.remove(base)\n"
		"return tostring(ok) .. '|' .. tostring(code) .. '|' .. o .. '|' .. e:match('^[^\\n]*')\n";
	CHECK(strcmp(evalStr(s, javaMissing, buf, sizeof(buf)), "nil|1||ERROR: Could not read settings file") == 0,
	      "New Run java command: missing settings file -> exit 1 + the jar's error text in the 2> file");
	if (strcmp(buf, "nil|1||ERROR: Could not read settings file") != 0) {
		printf("  got: %s\n", buf);
	}
	// Full run when the oracle files are available (env IRONMON_TEST_SOURCE = a Source ROM, IRONMON_TEST_RNQS = settings)
	if (getenv("IRONMON_TEST_SOURCE") && getenv("IRONMON_TEST_RNQS")) {
		static const char* const javaRun =
			"local base = os.tmpname()\n"
			"local cmd = string.format('java -Xmx4608M -jar \"C:/x/PokeRandoZX.jar\" cli -s \"%s\" -i \"%s\" -o \"%s AutoRandomized.gba\" -l "
			">\"%s.out\" 2>\"%s.err\"', os.getenv('IRONMON_TEST_RNQS'), os.getenv('IRONMON_TEST_SOURCE'), base, base, base)\n"
			"local ok = os.execute(cmd)\n"
			"local o = io.open(base .. '.out'):read('a')\n"
			"local rom = io.open(base .. ' AutoRandomized.gba', 'rb') local size = rom and rom:seek('end') or -1 if rom then rom:close() end\n"
			"local log = io.open(base .. ' AutoRandomized.gba.log', 'rb') local head = log and log:read(40) or '' if log then log:close() end\n"
			"os.remove(base .. '.out') os.remove(base .. '.err') os.remove(base .. ' AutoRandomized.gba') os.remove(base .. ' AutoRandomized.gba.log') os.remove(base)\n"
			"return tostring(ok) .. '|' .. o:gsub('%s+$', '') .. '|' .. size .. '|' .. head:gsub('\\r?\\n.*', '')\n";
		CHECK(strcmp(evalStr(s, javaRun, buf, sizeof(buf)),
		             "true|Randomized successfully!|16777216|\xEF\xBB\xBFRandomizer Version: 4.6.1") == 0,
		      "New Run java command: full native randomization writes ROM, BOM log and the success line");
		if (strncmp(buf, "true|Randomized successfully!", 29) != 0) {
			printf("  got: %s\n", buf);
		}
	}
	ironmonScriptDestroy(s);
}

static void testGui(void) {
	struct IronmonScript* s = ironmonScriptCreate(&HOST);
	evalInt(s, "gui.drawRectangle(1, 2, 3, 4) return 0");
	CHECK(!strcmp(rec.kind, "rect") && rec.a == 1 && rec.d == 4 && rec.hasLine && rec.c1 == 0xFFFFFFFF && !rec.hasFill,
	      "drawRectangle defaults: white outline, no fill");
	evalInt(s, "gui.drawRectangle(240.7, 0, 10, 10, 0xFF112233, 0x80445566) return 0");
	CHECK(rec.a == 240 && rec.c1 == 0xFF112233 && rec.hasFill && rec.c2 == 0x80445566, "drawRectangle colors + float x floors");
	evalInt(s, "gui.drawRectangle(0, 0, 1, 1, 'Red', '#123456') return 0");
	CHECK(rec.c1 == 0xFFFF0000 && rec.c2 == 0xFF123456, "named color (case-insensitive) and #RRGGBB");
	evalInt(s, "gui.drawRectangle(0, 0, 1, 1, '#80123456') return 0");
	CHECK(rec.c1 == 0x80123456, "#AARRGGBB");
	char buf[256];
	CHECK(strstr(evalStr(s, "gui.drawRectangle(0, 0, 1, 1, 'notacolor') return 'x'", buf, sizeof(buf)), "unknown color") != NULL,
	      "unknown color name raises an error");

	evalInt(s, "gui.drawText(250, 10, 'Treecko', 0xFFFFFFFF, nil, 9, 'Franklin Gothic Medium', 'bold') return 0");
	CHECK(!strcmp(rec.kind, "text") && !strcmp(rec.text, "Treecko") && rec.size == 9 && rec.style == IRONMON_TEXT_BOLD && !rec.hasBack,
	      "drawText args, bold style, no background");
	evalInt(s, "gui.drawText(0, 0, 42) return 0");
	CHECK(!strcmp(rec.text, "42") && rec.size == 12 && rec.c1 == 0xFFFFFFFF, "drawText number message + defaults");
	evalInt(s, "gui.defaultTextBackground(0xFF000000) gui.drawText(0, 0, 'x') return 0");
	CHECK(rec.hasBack && rec.c2 == 0xFF000000, "defaultTextBackground applies");
	evalInt(s, "gui.defaultTextBackground(0) gui.drawText(0, 0, 'x') return 0");
	CHECK(!rec.hasBack, "transparent defaultTextBackground means none");
	CHECK(rec.nAdv == -1, "no Constants.Char model: natural layout (NULL advances)");
	evalInt(s, "Constants = { Char = { ['L'] = { width = 3 }, ['\\u{e9}'] = { width = 4 } } } gui.drawText(0, 0, 'L\\u{e9}?', nil, nil, 9) return 0");
	CHECK(rec.nAdv == 3 && rec.adv[0] == 4.0f && rec.adv[1] == 5.0f && rec.adv[2] < 0, "width model: (width + 1) per code point, UTF-8 aware, unknown < 0");
	evalInt(s, "gui.drawText(0, 0, 'L', nil, nil, 18) Constants = nil return 0");
	CHECK(rec.nAdv == 1 && rec.adv[0] == 8.0f, "width model scales with font size");

	evalInt(s, "gui.drawImage('/a/b.png', 245, 30) return 0");
	CHECK(!strcmp(rec.kind, "image") && !strcmp(rec.text, "/a/b.png") && rec.c == -1 && rec.e == 245 && rec.f == 30 && rec.g == -1,
	      "drawImage natural size");
	evalInt(s, "gui.drawImageRegion('/a/c.png', 8, 16, 32, 32, 300, 40) return 0");
	CHECK(rec.a == 8 && rec.b == 16 && rec.c == 32 && rec.e == 300 && rec.g == 32 && rec.h == 32,
	      "drawImageRegion: dest size defaults to source size");
	ironmonScriptDestroy(s);
}

static void testFrameLoop(void) {
	struct IronmonScript* s = ironmonScriptCreate(&HOST);
	// Same shape as the tracker's Main.Run loop: a blocking loop with xpcall + emu.frameadvance()
	const char* loop =
		"count = 0\n"
		"while count < 3 do\n"
		"  xpcall(function() count = count + 1 end, print)\n"
		"  emu.frameadvance()\n"
		"end\n";
	CHECK(ironmonScriptLoadString(s, loop, "=loop"), "loop script loads");
	CHECK(evalInt(s, "return count") == 0, "script does not run before the first frame");
	frames = 1;
	CHECK(ironmonScriptFrame(s) == IRONMON_SCRIPT_RUNNING, "frame 1 yields");
	CHECK(evalInt(s, "return count") == 1, "one loop pass per frame (1)");
	ironmonScriptFrame(s);
	CHECK(evalInt(s, "return count") == 2, "one loop pass per frame (2)");
	ironmonScriptFrame(s);
	CHECK(ironmonScriptFrame(s) == IRONMON_SCRIPT_FINISHED, "loop ends after 3 passes");

	// Yield from inside a pcall'd function (tracker code calls frameadvance from nested calls)
	CHECK(ironmonScriptLoadString(s, "pcall(function() emu.frameadvance() end) done = 1", "=nested"), "nested script loads");
	CHECK(ironmonScriptFrame(s) == IRONMON_SCRIPT_RUNNING, "yield across pcall works");
	CHECK(ironmonScriptFrame(s) == IRONMON_SCRIPT_FINISHED && evalInt(s, "return done") == 1, "resumes after pcall yield");

	CHECK(ironmonScriptLoadString(s, "error('boom')", "=bad"), "error script loads");
	CHECK(ironmonScriptFrame(s) == IRONMON_SCRIPT_ERROR && strstr(lastLog, "boom"), "script error is caught and logged");

	evalInt(s, "event.onexit(function() exited = 7 end, 'x') return 0");
	ironmonScriptRunExitHandlers(s);
	CHECK(evalInt(s, "return exited") == 7, "event.onexit handlers run");
	ironmonScriptDestroy(s);
}

// Runs the tracker's own Utils.lua + Memory.lua through the shim, unmodified.
static void testRealTrackerMemory(const char* trackerDir) {
	struct IronmonScript* s = ironmonScriptCreate(&HOST);
	lua_State* L = ironmonScriptLuaState(s);
	char code[1024];
	snprintf(code, sizeof(code),
		"Main = { IsOnBizhawk = function() return true end }\n"
		"dofile('%s/ironmon_tracker/Utils.lua')\n"
		"dofile('%s/ironmon_tracker/Memory.lua')\n"
		"Memory.initialize()\n", trackerDir, trackerDir);
	if (luaL_dostring(L, code) != LUA_OK) {
		printf("  could not load tracker files: %s\n", lua_tostring(L, -1));
		CHECK(0, "load tracker Utils.lua + Memory.lua");
		ironmonScriptDestroy(s);
		return;
	}
	const uint8_t party[] = { 0xEF, 0xBE, 0xAD, 0xDE };
	memcpy(&ewram[0x244EC], party, 4); // gPlayerParty in Emerald (pret: 0x020244EC)
	CHECK(evalInt(s, "return Memory.readdword(0x020244EC)") == 0xDEADBEEF, "tracker Memory.readdword (EWRAM)");
	CHECK(evalInt(s, "return Memory.readword(0x020244EE)") == 0xDEAD, "tracker Memory.readword");
	CHECK(evalInt(s, "return Memory.readbyte(0x020244EF)") == 0xDE, "tracker Memory.readbyte");
	iwram[0x5D90] = 0x44; iwram[0x5D91] = 0x33; iwram[0x5D92] = 0x22; iwram[0x5D93] = 0x11;
	CHECK(evalInt(s, "return Memory.readdword(0x03005D90)") == 0x11223344, "tracker Memory.readdword (IWRAM, gSaveBlock2Ptr)");
	CHECK(evalInt(s, "return Utils.reverseEndian32(Memory.read32(0x080000AC))") == 0x42504545,
	      "tracker reads Emerald game code BPEE = 0x42504545");
	evalInt(s, "Memory.writeword(0x02000600, 0x1234) return 0");
	CHECK(ewram[0x600] == 0x34 && ewram[0x601] == 0x12, "tracker Memory.writeword");
	ironmonScriptDestroy(s);
}

// ---- forms.* pop-ups (forms.lua) ------------------------------------------------------

static bool tapAt(struct IronmonScript* s, int x, int y) {
	ironmonScriptFormsFrame(s, true, x, y);
	return ironmonScriptFormsFrame(s, false, x, y);
}

static void testForms(void) {
	struct IronmonScript* s = ironmonScriptCreate(&HOST);
	char buf[512];
	CHECK(!ironmonScriptFormsFrame(s, false, 0, 0), "no pop-up: forms frame inactive");
	CHECK(evalInt(s, "local p = client.transformPoint(3, 4) return client.xpos() + client.ypos() + p.x * 10 + p.y") == 34,
	      "client.xpos/ypos = 0, transformPoint is identity (ExternalUI.setWindowLocation)");
	evalInt(s,
		"clicked = 0 closed = 0\n"
		"f = forms.newform(300, 100, 'Lookup', function() closed = closed + 1 end)\n"
		"l = forms.label(f, 'Choose a Pokemon', 10, 10)\n"
		"d = forms.dropdown(f, { 'Pikachu', 'abra', 'Zubat' }, 10, 30, 150, 20)\n"
		"b = forms.button(f, 'Info', function() clicked = clicked + 1 end, 200, 30)\n"
		"c = forms.checkbox(f, 'Shiny', 10, 60)\n"
		"t = forms.textbox(f, 'note', 100, 20, nil, 100, 60)\n"
		"return 0");
	CHECK(evalInt(s, "return (f > 0 and l > 0 and d > 0 and b > 0 and c > 0 and t > 0) and 1 or 0") == 1, "controls get handles");
	CHECK(strcmp(evalStr(s, "return forms.gettext(d)", buf, sizeof(buf)), "abra") == 0, "dropdown: items sorted (case-insensitive), first selected");
	evalInt(s, "forms.setproperty(c, 'Checked', true) return 0");
	CHECK(evalInt(s, "return forms.ischecked(c) and 1 or 0") == 1, "setproperty Checked -> ischecked");
	CHECK(strcmp(evalStr(s, "return forms.getproperty(c, 'Checked')", buf, sizeof(buf)), "True") == 0, "getproperty bool is .NET style");
	evalInt(s, "forms.setproperty(c, 'Checked', 'False') return 0");
	CHECK(evalInt(s, "return forms.ischecked(c) and 1 or 0") == 0, "setproperty accepts 'False' string");
	CHECK(strcmp(evalStr(s, "return forms.gettext(t)", buf, sizeof(buf)), "note") == 0, "textbox gettext");
	CHECK(evalInt(s, "return forms.gettext(9999) == '' and 1 or 0") == 1, "gettext of unknown handle is empty");

	CHECK(ironmonScriptFormsFrame(s, false, 0, 0), "pop-up open: forms frame active");
	CHECK(strstr(ovTexts, "Lookup|") && strstr(ovTexts, "Choose a Pokemon|") && strstr(ovTexts, "Info|") && strstr(ovTexts, "abra|"),
	      "pop-up drawn: title, label, button, dropdown text");
	// Layout (6 px per char): label row at y 30; dropdown + button row at y 50..76, button x 240..314.
	tapAt(s, 270, 60);
	CHECK(evalInt(s, "return clicked") == 1, "tap on button runs its click handler");
	ironmonScriptFormsFrame(s, true, 270, 60);
	ironmonScriptFormsFrame(s, true, 270, 90); // drag: not a tap
	ironmonScriptFormsFrame(s, false, 270, 90);
	CHECK(evalInt(s, "return clicked") == 1, "a drag is not a tap");

	tapAt(s, 50, 60); // dropdown -> list picker
	CHECK(strstr(ovTexts, "Pikachu|") && strstr(ovTexts, "Zubat|") && strstr(ovTexts, "Search (tap to type)|"), "dropdown opens a searchable list");
	tapAt(s, 100, 62 + 26 + 10); // second row
	CHECK(strcmp(evalStr(s, "return forms.gettext(d)", buf, sizeof(buf)), "Pikachu") == 0, "picking a list row sets the dropdown");
	CHECK(strstr(ovTexts, "Info|") != NULL, "back on the pop-up after picking");

	tapAt(s, 50, 60); // search filters the list
	tapAt(s, 100, 24 + 6 + 10);
	struct IronmonKeyboardRequest kb;
	CHECK(ironmonScriptTakeKeyboardRequest(s, &kb) && !kb.numeric, "search field asks for the keyboard");
	CHECK(!ironmonScriptTakeKeyboardRequest(s, &kb), "a request is taken once");
	ironmonScriptKeyboardDone(s, "ZU");
	ironmonScriptFormsFrame(s, false, 0, 0);
	CHECK(strstr(ovTexts, "Zubat|") && !strstr(ovTexts, "Pikachu|"), "search filters case-insensitively");
	tapAt(s, 305, 10); // X closes the picker only
	CHECK(strcmp(evalStr(s, "return forms.gettext(d)", buf, sizeof(buf)), "Pikachu") == 0, "closing the list keeps the value");

	tapAt(s, 200, 90); // textbox -> keyboard
	CHECK(ironmonScriptTakeKeyboardRequest(s, &kb) && !strcmp(kb.initial, "note") && !strcmp(kb.hint, "Lookup"),
	      "textbox asks for the keyboard with its text and a hint");
	ironmonScriptKeyboardDone(s, NULL);
	CHECK(strcmp(evalStr(s, "return forms.gettext(t)", buf, sizeof(buf)), "note") == 0, "cancelled keyboard keeps the text");
	tapAt(s, 200, 90);
	ironmonScriptTakeKeyboardRequest(s, &kb);
	ironmonScriptKeyboardDone(s, "hello");
	CHECK(strcmp(evalStr(s, "return forms.gettext(t)", buf, sizeof(buf)), "hello") == 0, "typed text lands in the textbox");
	tapAt(s, 30, 94); // checkbox
	CHECK(evalInt(s, "return forms.ischecked(c) and 1 or 0") == 1, "tap toggles a checkbox");

	CHECK(!tapAt(s, 305, 10), "X closes the pop-up");
	CHECK(evalInt(s, "return closed") == 1, "closing runs the form's onclose");
	CHECK(evalInt(s, "return forms.gettext(t) == '' and 1 or 0") == 1, "closed form's controls are gone");
	evalInt(s, "forms.destroy(f) return 0"); // the tracker's own close path destroys again: harmless

	// Error in a callback is logged, never raised.
	evalInt(s, "g = forms.newform(100, 50, 'E') forms.button(g, 'Boom', function() error('boom') end, 5, 5) return 0");
	ironmonScriptFormsFrame(s, false, 0, 0);
	tapAt(s, 100, 40);
	CHECK(strstr(lastLog, "callback error") && strstr(lastLog, "boom"), "callback errors are logged");
	evalInt(s, "forms.destroyall() return 0");
	CHECK(!ironmonScriptFormsFrame(s, false, 0, 0), "destroyall closes everything");

	// forms.openfile waits (the tracker's coroutine keeps yielding) until a file is picked.
	const char* dir = "/tmp/ironmon-forms-test";
	mkdir(dir, 0755);
	mkdir("/tmp/ironmon-forms-test/sub", 0755);
	fclose(fopen("/tmp/ironmon-forms-test/a.gba", "w"));
	fclose(fopen("/tmp/ironmon-forms-test/b.txt", "w"));
	ironmonScriptLoadString(s,
		"picked = forms.openfile('SELECT A ROM', '/tmp/ironmon-forms-test', 'GBA File (*.GBA)|*.gba|All files (*.*)|*.*')\n"
		"while true do emu.frameadvance() end", "openfile-test");
	ironmonScriptFrame(s);
	CHECK(ironmonScriptFormsFrame(s, false, 0, 0), "openfile shows a file browser");
	CHECK(strstr(ovTexts, "sub/|") && strstr(ovTexts, "a.gba|") && !strstr(ovTexts, "b.txt|"), "browser: folders + matching files only");
	tapAt(s, 100, 62 + 26 + 10); // second row: a.gba (folders first)
	ironmonScriptFrame(s);
	CHECK(strcmp(evalStr(s, "return picked", buf, sizeof(buf)), "/tmp/ironmon-forms-test/a.gba") == 0, "openfile returns the picked path");
	CHECK(!ironmonScriptFormsFrame(s, false, 0, 0), "browser closes after picking");
	CHECK(strcmp(evalStr(s, "return forms.openfile('x', '/', '')", buf, sizeof(buf)), "") == 0,
	      "openfile outside a coroutine returns empty");
	remove("/tmp/ironmon-forms-test/a.gba");
	remove("/tmp/ironmon-forms-test/b.txt");
	rmdir("/tmp/ironmon-forms-test/sub");
	rmdir(dir);
	ironmonScriptDestroy(s);
}

// The tracker's own pop-up wrapper (ExternalUI.lua) against forms.lua: catches API gaps like the
// client.xpos() nil that stopped every pop-up in Azahar (2026-12-20).
static void testRealTrackerForms(const char* trackerDir) {
	struct IronmonScript* s = ironmonScriptCreate(&HOST);
	lua_State* L = ironmonScriptLuaState(s);
	char code[2048];
	snprintf(code, sizeof(code),
		"Main = { IsOnBizhawk = function() return true end, EMU = { BIZHAWK28 = 1, BIZHAWK29 = 2, BIZHAWK_FUTURE = 3 },\n"
		"         emulator = 3 }\n"
		"Input = {}\n"
		"dofile('%s/ironmon_tracker/Utils.lua')\n"
		"dofile('%s/ironmon_tracker/ExternalUI.lua')\n"
		"looked = nil\n"
		"form = ExternalUI.BizForms.createForm('Look up', 360, 105)\n"
		"form:createLabel('Choose a Pokemon to look up:', 49, 10)\n"
		"dd = form:createDropdown({ 'Treecko', 'Mudkip', 'Torchic' }, 50, 30, 145, 30, 'Treecko')\n"
		"form:createButton('Look up', 212, 29, function() looked = ExternalUI.BizForms.getText(dd) form:destroy() end)\n",
		trackerDir, trackerDir);
	if (luaL_dostring(L, code) != LUA_OK) {
		printf("  tracker ExternalUI failed: %s\n", lua_tostring(L, -1));
		CHECK(0, "tracker ExternalUI.createForm + controls run without errors");
		ironmonScriptDestroy(s);
		return;
	}
	CHECK(1, "tracker ExternalUI.createForm + controls run without errors");
	CHECK(evalInt(s, "return Input.allowMouse == false and 1 or 0") == 1, "pop-up blocks the tracker's mouse (BlockInput)");
	CHECK(ironmonScriptFormsFrame(s, false, 0, 0) && strstr(ovTexts, "Look up|") && strstr(ovTexts, "Treecko|"),
	      "tracker pop-up drawn with its start item");
	tapAt(s, 100, 63);               // dropdown -> list (sorted: Mudkip, Torchic, Treecko)
	tapAt(s, 100, 62 + 13);          // first row
	tapAt(s, 265, 63);               // Look up
	char buf[64];
	CHECK(strcmp(evalStr(s, "return looked", buf, sizeof(buf)), "Mudkip") == 0, "tracker callback reads the picked item");
	CHECK(!ironmonScriptFormsFrame(s, false, 0, 0), "tracker's form:destroy() closes the pop-up");
	CHECK(evalInt(s, "return Input.resumeMouse and 1 or 0") == 1, "closing hands the mouse back (resumeMouse)");
	ironmonScriptDestroy(s);
}

static char openedRom[128], savedState[128];
static bool hostOpenRom(void* c, const char* path) { (void) c; snprintf(openedRom, sizeof(openedRom), "%s", path); return strstr(path, "missing") == NULL; }
static bool hostSaveState(void* c, const char* path) { (void) c; snprintf(savedState, sizeof(savedState), "%s", path); return true; }

static void testOpenRom(void) {
	struct IronmonHost host = HOST;
	host.openRom = hostOpenRom;
	host.saveState = hostSaveState;
	struct IronmonScript* s = ironmonScriptCreate(&host);
	char buf[64];
	ironmonScriptLoadString(s,
		"savestate.save('/backup.State', true)\n"
		"bad = client.openrom('/missing.gba')\n"
		"ok = client.openrom('/seed2.gba') after = emu.framecount() done = true\n"
		"while true do emu.frameadvance() end", "openrom");
	ironmonScriptFrame(s);
	CHECK(!strcmp(savedState, "/backup.State"), "savestate.save reaches the host");
	CHECK(evalInt(s, "return bad == false and 1 or 0") == 1, "openrom of a file the host rejects returns false at once");
	CHECK(!strcmp(openedRom, "/seed2.gba") && ironmonScriptRomSwitchPending(s), "openrom asks the host and waits");
	ironmonScriptFrame(s);
	CHECK(strcmp(evalStr(s, "return tostring(done)", buf, sizeof(buf)), "nil") == 0, "still waiting while the switch is pending");
	ironmonScriptRomSwitched(s, true);
	ironmonScriptFrame(s);
	CHECK(evalInt(s, "return (done and ok) and 1 or 0") == 1, "openrom returns true after the host switched");
	CHECK(evalInt(s, "return client.openrom('/x.gba') and 1 or 0") == 1 && ironmonScriptRomSwitchPending(s),
	      "openrom outside a coroutine still requests the switch");
	ironmonScriptDestroy(s);
}

static void testPressControl(void) {
	struct IronmonScript* s = ironmonScriptCreate(&HOST);
	heldKeys = 0;
	evalInt(s, "Options = { CONTROLS = { ['Toggle view'] = 'Start', ['Load next seed'] = 'A, B, Start', ['Bad'] = 'Turbo' } } return 0");
	ironmonScriptLoadString(s, "seen = {} while true do local j = joypad.get() seen[#seen + 1] = (j.Start and 'S' or '-') .. (j.A and 'A' or '-') emu.frameadvance() end", "press");
	ironmonScriptFrame(s);
	CHECK(ironmonScriptPressControl(s, "Toggle view"), "press a bound control");
	ironmonScriptFrame(s);
	ironmonScriptFrame(s);
	ironmonScriptFrame(s);
	char buf[64];
	CHECK(strcmp(evalStr(s, "return table.concat(seen, ' ')", buf, sizeof(buf)), "-- S- S- --") == 0,
	      "tracker-only press: held for 2 frames then released");
	CHECK(heldKeys == 0, "game keys untouched");
	evalInt(s, "seen = {} return 0");
	CHECK(ironmonScriptPressControl(s, "Load next seed"), "multi-button binding");
	ironmonScriptFrame(s);
	CHECK(strcmp(evalStr(s, "return seen[1]", buf, sizeof(buf)), "SA") == 0, "'A, B, Start' presses A and Start (and B)");
	CHECK(!ironmonScriptPressControl(s, "Bad") && !ironmonScriptPressControl(s, "Missing"), "unknown button or control: no press");
	int ok = ironmonScriptCompile(s, "return Options.CONTROLS['Toggle view'] == 'Start'");
	int err = ironmonScriptCompile(s, "return Nope.x");
	CHECK(ok >= 0 && ironmonScriptCallBool(s, ok), "compiled check returns true");
	CHECK(err >= 0 && !ironmonScriptCallBool(s, err), "runtime error in a check is false, not a crash");
	CHECK(ironmonScriptCompile(s, "return (") == -1, "syntax error -> -1");
	ironmonScriptDestroy(s);
}

int main(int argc, char** argv) {
	testMemoryReads();
	testMemoryWrites();
	testEnvironment();
	testGui();
	testFrameLoop();
	testForms();
	testPressControl();
	testOpenRom();
	if (argc > 1) {
		testRealTrackerMemory(argv[1]);
		testRealTrackerForms(argv[1]);
	} else {
		printf("(skipping real-tracker test: no tracker path given)\n");
	}
	printf("%d passed, %d failed\n", passed, failed);
	return failed ? 1 : 0;
}
