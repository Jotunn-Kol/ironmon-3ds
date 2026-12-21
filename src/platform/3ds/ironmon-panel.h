/* ironmon-3ds: bottom-screen tracker panel.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef IRONMON_PANEL_H
#define IRONMON_PANEL_H

#include <3ds.h>
#include <citro3d.h>

// Call once after the GPU (citro3d) is initialized. Returns false if citro2d failed to start.
bool ironmonPanelInit(void);
void ironmonPanelDeinit(void);

// Draws the panel onto `target` (the bottom screen) inside the current frame, then hands the GPU
// back to mGBA's renderer. `faded` dims it while mGBA's pause menu is open.
void ironmonPanelDraw(C3D_RenderTarget* target, bool faded);

#endif
