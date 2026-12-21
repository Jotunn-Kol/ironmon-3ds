/* ironmon-3ds: bottom-screen tracker panel.
 *
 * Shows the tracker's canvas (drawn by the gui.* backend) at 1.5x on the left 225x240 of the
 * bottom screen. Until the tracker has drawn anything, shows a placeholder.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "ironmon-panel.h"
#include "ctr-gpu.h"
#include "ironmon/gui-citro.h"
#include "ironmon/tracker-host.h"

#include <citro2d.h>

#define PANEL_W 320
#define PANEL_H 240
// The tracker draws some icons pixel by pixel; the default 4096 objects per frame is too few.
#define MAX_OBJECTS 16384

static bool panelReady = false;
static u32 panelFrame = 0;

bool ironmonPanelInit(void) {
	if (!C2D_Init(MAX_OBJECTS)) {
		return false;
	}
	panelReady = true;
	return true;
}

void ironmonPanelDeinit(void) {
	if (panelReady) {
		ironmonGuiDeinit();
		C2D_Fini();
		panelReady = false;
	}
}

static void _placeholder(void) {
	const u32 header = C2D_Color32(0x2E, 0x7D, 0x32, 0xFF);
	const u32 card = C2D_Color32(0x2B, 0x31, 0x3C, 0xFF);
	const u32 accent = C2D_Color32(0xFF, 0xC1, 0x07, 0xFF);
	C2D_DrawRectSolid(0, 0, 0, PANEL_W, 24, header);
	int i;
	for (i = 0; i < 3; ++i) {
		C2D_DrawRectSolid(8, 32 + i * 64, 0, PANEL_W - 16, 56, card);
	}
	// Moving marker: shows the panel is redrawn every frame while waiting for the tracker
	C2D_DrawRectSolid(8 + (float) (panelFrame % 240), 6, 0, 64, 12, accent);
}

static void _drawContents(bool faded) {
	C2D_DrawRectSolid(0, 0, 0, PANEL_W, PANEL_H, C2D_Color32(0x10, 0x12, 0x16, 0xFF));
	if (!ironmonGuiPresent(0, 0)) {
		_placeholder();
	} else {
		// Strip right of the tracker (225..320): tracker shortcut buttons
		C2D_DrawRectSolid(225, 0, 0, 1, PANEL_H, C2D_Color32(0x30, 0x34, 0x3C, 0xFF));
		struct IronmonStripState strip;
		ironmonTrackerStrip(&strip);
		if (strip.visible) {
			ironmonGuiPresentStrip(IRONMON_STRIP_X, strip.labels, strip.enabled, strip.count, strip.pressed);
		}
	}
	ironmonGuiPresentOverlay(); // forms.* pop-up, full screen, on top

	if (faded) {
		C2D_DrawRectSolid(0, 0, 0, PANEL_W, PANEL_H, C2D_Color32(0, 0, 0, 0xA0));
	}
}

void ironmonPanelDraw(C3D_RenderTarget* target, bool faded) {
	if (!panelReady) {
		return;
	}
	++panelFrame;

	// mGBA batches its quads; send them to the GPU before citro2d takes over the pipeline.
	ctrFlushBatch();
	ironmonC2DPrepare();
	C2D_SceneBegin(target);
	ironmonC2DSettle();
	_drawContents(faded);
	C3D_RenderTarget* capture = ironmonGuiScreenDumpTarget(); // testing aid: same frame, off-screen copy
	if (capture) {
		C2D_SceneBegin(capture);
		ironmonGuiClearCurrentTarget(PANEL_W, PANEL_H);
		_drawContents(faded);
	}

	C2D_Flush();
	ironmonGuiUnbindCanvas(); // no-op unless ironmonDiagFix bit 16
	ironmonGuiFlushLinear("panel"); // no-op unless ironmonDiagFix bit 32
	ctrRestoreState();
}
