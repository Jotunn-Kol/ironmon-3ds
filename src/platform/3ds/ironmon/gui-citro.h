/* ironmon-3ds: gui.* backend on citro2d. The tracker draws into a persistent off-screen canvas
 * (BizHawk keeps drawings until the next redraw); the canvas is shown on the bottom screen.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef IRONMON_GUI_CITRO_H
#define IRONMON_GUI_CITRO_H

#include <stdbool.h>

struct IronmonGui;

// Tracker panel geometry: BizHawk draws the tracker in client x 240..390, y 0..160.
#define IRONMON_TRACKER_ORIGIN_X 240
#define IRONMON_TRACKER_W 150
#define IRONMON_TRACKER_H 160
// Scale from tracker pixels to 3DS bottom-screen pixels (150x160 -> 225x240).
#define IRONMON_TRACKER_SCALE 1.5f

#define IRONMON_FONT_REGULAR "/ironmon/fonts/regular.bcfnt"
#define IRONMON_FONT_BOLD "/ironmon/fonts/bold.bcfnt"

// After C3D/citro2d are initialized. Safe to call again after Deinit.
bool ironmonGuiInit(void (*log)(const char* line));
void ironmonGuiDeinit(void);
const struct IronmonGui* ironmonGuiBackend(void);

// Call after each tracker step, inside the GPU frame: finishes canvas drawing and hands the GPU
// back to mGBA's renderer.
void ironmonGuiEndFrame(void);
// Clears the canvas (new tracker session).
void ironmonGuiReset(void);
// Drawing calls are ignored while disabled (e.g. exit handlers running outside the GPU frame).
void ironmonGuiSetEnabled(bool enabled);
// Draws the canvas at (x, y) into the current citro2d scene. False if there is nothing to show.
bool ironmonGuiPresent(float x, float y);
// Draws the forms.* pop-up overlay (bottom-screen pixels) into the current citro2d scene. False if no
// pop-up is open.
bool ironmonGuiPresentOverlay(void);
// Draws n stacked buttons filling x0..319 of the bottom screen into the current citro2d scene. Labels may hold
// "\n". pressed = index drawn as held, or -1.
void ironmonGuiPresentStrip(float x0, const char* const* labels, const bool* enabled, int n, int pressed);

// Debug: if /ironmon/dump-canvas exists, saves the canvas as /ironmon/canvas.png (225x240) and
// deletes the trigger file. Call at the start of a frame, before any drawing (the GPU has
// finished the previous frame by then).
// C2D_Prepare plus this app's fixed state (depth test off, standard blending). Use instead of C2D_Prepare.
void ironmonC2DPrepare(void);
// Team page (Team View as a 3x2 grid in the tracker area). Switching clears the canvas; the caller asks the tracker to
// redraw. ironmonGuiTeamPoint maps a bottom-screen point on the grid to tracker coordinates (false = off the grid).
void ironmonGuiSetTeamPage(bool on);
bool ironmonGuiTeamPage(void);
bool ironmonGuiTeamPoint(int px, int py, int* tx, int* ty);
// Call right after every C2D_SceneBegin (test/fix hook, ironmonDiagFix bit 64).
void ironmonC2DSettle(void);
// Diagnostics bits (test aid): 1 = objects per frame in the log, 2 = timed canvas dumps.
extern int ironmonGuiDiag;
extern int ironmonGuiFix;
void ironmonGuiUnbindCanvas(void);
void ironmonGuiFlushLinear(const char* where);
// Clears the current citro2d target without splitting the GPU frame (see gui-citro.c).
void ironmonGuiClearCurrentTarget(int w, int h);

#define IRONMON_DUMP_TRIGGER "/ironmon/dump-canvas"
#define IRONMON_DUMP_PATH "/ironmon/canvas.png"
// Writes the canvas as it was after the last finished frame to a PNG at path (debug/testing aid).
bool ironmonGuiDumpCanvas(const char* path);
void ironmonGuiDebugDump(void);
// Whole bottom screen (tracker + pop-up) as a 320x240 PNG: request it, then the panel draws its next frame a
// second time into ironmonGuiScreenDumpTarget() (non-NULL only then); the file is written next frame by
// ironmonGuiDebugDump().
struct C3D_RenderTarget_tag;
void ironmonGuiRequestScreenDump(const char* path);
struct C3D_RenderTarget_tag* ironmonGuiScreenDumpTarget(void);

#endif
