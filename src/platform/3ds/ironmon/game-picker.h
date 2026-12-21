/* ironmon-3ds: launch picker (Kol, 2026-12-20: bottom-screen touch list, one row per game).
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef IRONMON_GAME_PICKER_H
#define IRONMON_GAME_PICKER_H

#include "games.h"

#include <citro3d.h>

// Shows the games and waits for a choice (touch, or D-pad + A). Returns the index, or -1 if the app is closing.
int ironmonGamePicker(C3D_RenderTarget* top, C3D_RenderTarget* bottom, const struct IronmonGame* games, int n);

#endif
