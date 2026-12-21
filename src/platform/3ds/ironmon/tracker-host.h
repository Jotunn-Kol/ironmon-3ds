/* ironmon-3ds: runs the Ironmon-Tracker Lua script against the running mGBA core.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef IRONMON_TRACKER_HOST_H
#define IRONMON_TRACKER_HOST_H

#include <stdbool.h>
#include <stdint.h>

struct mCore;

// Where the unmodified tracker lives on the SD card, and where the host writes its log.
#define IRONMON_TRACKER_SCRIPT "/ironmon/Ironmon-Tracker/Ironmon-Tracker.lua"
#define IRONMON_HOST_LOG "/ironmon/tracker-host.log"
// Path of the ROM the tracker last switched to (New Run); the app boots it next launch if it still exists.
#define IRONMON_CURRENT_ROM_FILE "/ironmon/current-rom.txt"

// Call when a game has been loaded (not on unpause). romPath may be NULL.
void ironmonTrackerStart(struct mCore* core, const char* romPath);
// Call once per emulated frame, after the core ran it.
void ironmonTrackerFrame(void);
// Call before polling game input each frame (outside any GPU frame): shows the system keyboard if a
// pop-up asked for one. Blocks until the user closes it.
void ironmonTrackerPollKeyboard(void);
// Testing aid: GBA buttons the touch-script holds for the game this frame (mGBA bit order: A B Select Start Right
// Left Up Down R L). Call once per frame from game input polling.
uint32_t ironmonTrackerScriptedGameKeys(void);
// Touch strip right of the tracker: buttons that press a tracker control for the tracker only.
#define IRONMON_STRIP_X 226 // bottom-screen x where the strip starts (tracker is 0..224)
#define IRONMON_STRIP_BUTTONS 5 // at most; Team only shows while the tracker's Show Team View option is on
struct IronmonStripState {
	const char* labels[IRONMON_STRIP_BUTTONS];
	bool enabled[IRONMON_STRIP_BUTTONS]; // false = the control does nothing right now (e.g. not in battle)
	int pressed;                         // index under the finger, or -1
	bool visible;                        // tracker running and no pop-up open
	int count;                           // buttons shown (labels/enabled hold that many, top to bottom)
};
void ironmonTrackerStrip(struct IronmonStripState* out);
// ROM switching (client.openrom). Call ironmonTrackerTakeRomSwitch() between frames, outside the GPU frame:
// non-NULL = switch the core to that file now, then report with ironmonTrackerRomSwitched().
const char* ironmonTrackerTakeRomSwitch(void);
const char* ironmonTrackerCurrentRom(void);
void ironmonTrackerRomSwitched(struct mCore* core, const char* path, bool ok);
// Call when the game is unloaded, while the core is still alive.
void ironmonTrackerStop(void);

#endif
