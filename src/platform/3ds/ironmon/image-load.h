/* ironmon-3ds: decodes the tracker's PNG and GIF images (GIF: first frame, as BizHawk draws).
 * Portable C (libpng + giflib), so it is unit-tested on a PC.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef IRONMON_IMAGE_LOAD_H
#define IRONMON_IMAGE_LOAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct IronmonImage {
	int width;
	int height;
	// width * height pixels, row-major from the top-left. Each is 0xRRGGBBAA with straight
	// (non-premultiplied) alpha, which is also the 3DS GPU's RGBA8 texel value.
	uint32_t* pixels;
};

// Loads a .png or .gif (decided by the file's signature, not its name).
bool ironmonImageLoad(const char* path, struct IronmonImage* out, char* err, size_t errLen);
void ironmonImageFree(struct IronmonImage* image);

#endif
