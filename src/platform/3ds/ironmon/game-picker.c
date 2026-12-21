/* ironmon-3ds: launch picker. See game-picker.h.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "game-picker.h"
#include "gui-citro.h"
#include "../ctr-gpu.h"

#include <3ds.h>
#include <citro2d.h>
#include <stdio.h>
#include <string.h>

#define GAP 6.0f
#define NAV_H 30.0f // "more games" bar, only when the games don't fit on one page

static void _text(C2D_Font font, C2D_TextBuf buf, const char* s, float x, float y, float size, u32 color, int flags) {
	C2D_Text t;
	C2D_TextFontParse(&t, font, buf, s);
	C2D_TextOptimize(&t);
	float scale = size / 24.0f; // the .bcfnt glyphs were generated at 24 pt
	C2D_DrawText(&t, C2D_WithColor | flags, x, y, 0, scale, scale, color);
}

static void _subtitle(const struct IronmonGame* g, char* out, size_t n) {
	const char* file = strrchr(g->path, '/');
	file = file ? file + 1 : g->path;
	char seed[256];
	if (!ironmonGameProfileName(g->kind)) {
		snprintf(out, n, "%s  -  play + track (no New Run)", file);
	} else if (ironmonGameCurrentSeed(g->code, seed, sizeof(seed))) {
		int a = ironmonGameAttempts(g->kind);
		if (a > 0) {
			snprintf(out, n, "%s  -  attempt %d, continue", file, a);
		} else {
			snprintf(out, n, "%s  -  continue current seed", file);
		}
	} else {
		snprintf(out, n, "%s  -  no run yet", file);
	}
}

int ironmonGamePicker(C3D_RenderTarget* top, C3D_RenderTarget* bottom, const struct IronmonGame* games, int n) {
	C2D_Font bold = C2D_FontLoad(IRONMON_FONT_BOLD);
	C2D_Font regular = C2D_FontLoad(IRONMON_FONT_REGULAR);
	C2D_Font titleFont = bold ? bold : regular;
	C2D_Font bodyFont = regular ? regular : bold;
	C2D_TextBuf buf = C2D_TextBufNew(2048);
	char subs[IRONMON_GAMES_MAX][320];
	for (int i = 0; i < n && i < IRONMON_GAMES_MAX; ++i) _subtitle(&games[i], subs[i], sizeof(subs[i]));
	C3D_RenderTargetSetOutput(top, GFX_TOP, GFX_LEFT, GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8));
	C3D_RenderTargetSetOutput(bottom, GFX_BOTTOM, GFX_LEFT, GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8));
	const float topW = 400; // citro2d's top-screen space is 400 wide, also in the 800-pixel wide mode (New 3DS)
	// All five Gen 3 games fit on one page (5 rows); with more, 4 rows per page plus a Prev/Next bar at the bottom
	const int perPage = n <= 5 ? 5 : 4;
	const float listH = 240.0f - (n > perPage ? NAV_H : 0);
	const float rowH = (listH - (perPage + 1) * GAP) / perPage;
	const int pages = (n + perPage - 1) / perPage;

	// Test aid: /ironmon/picker-choice holding a row number picks that row after ~3 s (file is then removed)
	int autoChoice = -1, frames = 0;
	FILE* tf = fopen("/ironmon/picker-choice", "r");
	if (tf) {
		if (fscanf(tf, "%d", &autoChoice) != 1) autoChoice = -1;
		fclose(tf);
		remove("/ironmon/picker-choice");
	}
	int sel = 0, pressed = -1, chosen = -1;
	while (chosen < 0 && aptMainLoop()) {
		if (autoChoice >= 0 && autoChoice < n && ++frames > 180) {
			chosen = autoChoice;
			break;
		}
		hidScanInput();
		u32 down = hidKeysDown(), held = hidKeysHeld();
		int page = sel / perPage;
		if (down & KEY_DOWN) sel = sel + 1 < n ? sel + 1 : sel;
		if (down & KEY_UP) sel = sel > 0 ? sel - 1 : 0;
		if (down & KEY_RIGHT) sel = sel + perPage < n ? sel + perPage : n - 1;
		if (down & KEY_LEFT) sel = sel >= perPage ? sel - perPage : 0;
		if (down & KEY_A) chosen = sel;
		page = sel / perPage;
		// Touch: a row is chosen when the finger lifts on the same row it went down on
		if ((down & KEY_TOUCH) && pages > 1) {
			touchPosition tp;
			hidTouchRead(&tp);
			if (tp.py >= listH) { // Prev / Next bar
				int target = tp.px < 160 ? page - 1 : page + 1;
				if (target >= 0 && target < pages) {
					sel = target * perPage;
					page = target;
				}
				pressed = -1;
			}
		}
		if (held & KEY_TOUCH) {
			touchPosition tp;
			hidTouchRead(&tp);
			int row = tp.py < listH ? (int) ((tp.py - GAP / 2) / (rowH + GAP)) : -1;
			int idx = page * perPage + row;
			if (row >= 0 && row < perPage && idx < n) {
				if (down & KEY_TOUCH) pressed = idx;
				else if (pressed != idx) pressed = -1;
				sel = pressed >= 0 ? pressed : sel;
			} else {
				pressed = -1;
			}
		} else if (pressed >= 0) {
			chosen = pressed;
		}

		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C3D_RenderTargetClear(top, C3D_CLEAR_COLOR, 0, 0);
		C3D_RenderTargetClear(bottom, C3D_CLEAR_COLOR, 0, 0);
		ironmonC2DPrepare();
		C2D_TextBufClear(buf);
		const u32 background = C2D_Color32(0x10, 0x12, 0x16, 0xFF);
		C2D_SceneBegin(top);
		C2D_DrawRectSolid(0, 0, 0, topW, 240, background);
		if (titleFont) {
			_text(titleFont, buf, "Ironmon 3DS", topW / 2, 70, 30, C2D_Color32(0xFF, 0xD5, 0x4F, 0xFF), C2D_AlignCenter);
			_text(bodyFont, buf, "Choose a game", topW / 2, 115, 20, C2D_Color32(0xE8, 0xE8, 0xE8, 0xFF), C2D_AlignCenter);
			_text(bodyFont, buf, "Tap a game below, or use the D-pad and A", topW / 2, 160, 14, C2D_Color32(0x9A, 0xA0, 0xA8, 0xFF),
			      C2D_AlignCenter);
			if (pages > 1) {
				char p[64];
				snprintf(p, sizeof(p), "Page %d of %d (%d games)", page + 1, pages, n);
				_text(bodyFont, buf, p, topW / 2, 190, 14, C2D_Color32(0x9A, 0xA0, 0xA8, 0xFF), C2D_AlignCenter);
			}
		}
		C2D_SceneBegin(bottom);
		C2D_DrawRectSolid(0, 0, 0, 320, 240, background);
		for (int r = 0; r < perPage; ++r) {
			int i = page * perPage + r;
			if (i >= n) break;
			float y = GAP + r * (rowH + GAP);
			bool on = i == sel;
			C2D_DrawRectSolid(GAP, y, 0, 320 - 2 * GAP, rowH, on ? C2D_Color32(0x7A, 0x9C, 0xC6, 0xFF) : C2D_Color32(0x5C, 0x66, 0x78, 0xFF));
			C2D_DrawRectSolid(GAP + 1, y + 1, 0, 320 - 2 * GAP - 2, rowH - 2,
			                  i == pressed ? C2D_Color32(0x34, 0x50, 0x6E, 0xFF) : C2D_Color32(0x2B, 0x31, 0x3C, 0xFF));
			if (titleFont) {
				float ty = y + (rowH - 34) / 2;
				_text(titleFont, buf, ironmonGameTitle(games[i].kind), GAP + 12, ty, 17, C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF), 0);
				_text(bodyFont, buf, subs[i], GAP + 12, ty + 21, 11, C2D_Color32(0xB8, 0xBE, 0xC6, 0xFF), 0);
			}
		}
		if (pages > 1) { // "more games" bar: Prev on the left half, Next on the right half
			float y = listH;
			u32 on = C2D_Color32(0xE8, 0xE8, 0xE8, 0xFF), off = C2D_Color32(0x4A, 0x50, 0x58, 0xFF);
			C2D_DrawRectSolid(0, y, 0, 320, NAV_H, C2D_Color32(0x1C, 0x1F, 0x24, 0xFF));
			C2D_DrawRectSolid(0, y, 0, 320, 1, C2D_Color32(0x5C, 0x66, 0x78, 0xFF));
			u32 cp = page > 0 ? on : off, cn = page + 1 < pages ? on : off;
			C2D_DrawTriangle(14, y + 20, cp, 24, y + 9, cp, 34, y + 20, cp, 0);        // up: previous page
			C2D_DrawTriangle(286, y + 9, cn, 306, y + 9, cn, 296, y + 20, cn, 0);      // down: next page
			if (bodyFont) {
				char p[64];
				snprintf(p, sizeof(p), page + 1 < pages ? "Page %d of %d  -  more games below" : "Page %d of %d", page + 1, pages);
				_text(bodyFont, buf, p, 160, y + 8, 12, on, C2D_AlignCenter);
			}
		}
		C2D_Flush();
		C3D_FrameEnd(0);
	}
	C2D_TextBufDelete(buf);
	if (bold) C2D_FontFree(bold);
	if (regular) C2D_FontFree(regular);
	ctrRestoreState();
	return chosen;
}
