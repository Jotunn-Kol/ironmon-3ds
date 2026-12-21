/* ironmon-3ds: PNG/GIF decoding. See image-load.h.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "image-load.h"

#include <gif_lib.h>
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t _pack(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
	return ((uint32_t) r << 24) | ((uint32_t) g << 16) | ((uint32_t) b << 8) | a;
}

static bool _loadPng(const char* path, struct IronmonImage* out, char* err, size_t errLen) {
	png_image img;
	memset(&img, 0, sizeof(img));
	img.version = PNG_IMAGE_VERSION;
	if (!png_image_begin_read_from_file(&img, path)) {
		snprintf(err, errLen, "png: %s", img.message);
		return false;
	}
	img.format = PNG_FORMAT_RGBA;
	uint8_t* rgba = malloc(PNG_IMAGE_SIZE(img));
	if (!rgba) {
		png_image_free(&img);
		snprintf(err, errLen, "png: out of memory");
		return false;
	}
	if (!png_image_finish_read(&img, NULL, rgba, 0, NULL)) {
		snprintf(err, errLen, "png: %s", img.message);
		free(rgba);
		return false;
	}
	size_t n = (size_t) img.width * img.height;
	out->pixels = malloc(n * sizeof(uint32_t));
	if (!out->pixels) {
		free(rgba);
		snprintf(err, errLen, "png: out of memory");
		return false;
	}
	size_t i;
	for (i = 0; i < n; ++i) {
		out->pixels[i] = _pack(rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2], rgba[i * 4 + 3]);
	}
	out->width = (int) img.width;
	out->height = (int) img.height;
	free(rgba);
	return true;
}

static bool _loadGif(const char* path, struct IronmonImage* out, char* err, size_t errLen) {
	int code = 0;
	GifFileType* gif = DGifOpenFileName(path, &code);
	if (!gif) {
		snprintf(err, errLen, "gif: %s", GifErrorString(code));
		return false;
	}
	if (DGifSlurp(gif) != GIF_OK || gif->ImageCount < 1) {
		snprintf(err, errLen, "gif: %s", GifErrorString(gif->Error));
		DGifCloseFile(gif, &code);
		return false;
	}
	const SavedImage* frame = &gif->SavedImages[0];
	const ColorMapObject* map = frame->ImageDesc.ColorMap ? frame->ImageDesc.ColorMap : gif->SColorMap;
	if (!map) {
		snprintf(err, errLen, "gif: no color map");
		DGifCloseFile(gif, &code);
		return false;
	}
	int transparent = -1;
	GraphicsControlBlock gcb;
	if (DGifSavedExtensionToGCB(gif, 0, &gcb) == GIF_OK) {
		transparent = gcb.TransparentColor;
	}
	int w = gif->SWidth, h = gif->SHeight;
	out->pixels = calloc((size_t) w * h, sizeof(uint32_t)); // transparent background
	if (!out->pixels) {
		snprintf(err, errLen, "gif: out of memory");
		DGifCloseFile(gif, &code);
		return false;
	}
	// DGifSlurp stores the raster in display order (it de-interlaces), placed at Left/Top.
	const GifImageDesc* d = &frame->ImageDesc;
	int y, x;
	for (y = 0; y < d->Height; ++y) {
		int dy = d->Top + y;
		if (dy < 0 || dy >= h) {
			continue;
		}
		for (x = 0; x < d->Width; ++x) {
			int dx = d->Left + x;
			if (dx < 0 || dx >= w) {
				continue;
			}
			int idx = frame->RasterBits[y * d->Width + x];
			if (idx == transparent || idx >= map->ColorCount) {
				continue;
			}
			const GifColorType* c = &map->Colors[idx];
			out->pixels[dy * w + dx] = _pack(c->Red, c->Green, c->Blue, 0xFF);
		}
	}
	out->width = w;
	out->height = h;
	DGifCloseFile(gif, &code);
	return true;
}

bool ironmonImageLoad(const char* path, struct IronmonImage* out, char* err, size_t errLen) {
	memset(out, 0, sizeof(*out));
	unsigned char sig[6] = { 0 };
	FILE* f = fopen(path, "rb");
	if (!f) {
		snprintf(err, errLen, "cannot open %s", path);
		return false;
	}
	size_t got = fread(sig, 1, sizeof(sig), f);
	fclose(f);
	if (got >= 4 && sig[0] == 0x89 && sig[1] == 'P' && sig[2] == 'N' && sig[3] == 'G') {
		return _loadPng(path, out, err, errLen);
	}
	if (got >= 6 && memcmp(sig, "GIF8", 4) == 0) {
		return _loadGif(path, out, err, errLen);
	}
	snprintf(err, errLen, "unsupported image format: %s", path);
	return false;
}

void ironmonImageFree(struct IronmonImage* image) {
	free(image->pixels);
	image->pixels = NULL;
	image->width = image->height = 0;
}
