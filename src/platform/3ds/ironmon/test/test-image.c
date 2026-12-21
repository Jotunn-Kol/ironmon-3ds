/* ironmon-3ds: decodes every tracker image on a PC to prove the PNG/GIF loader handles them all.
 * Usage: test-image <path to Ironmon-Tracker checkout>
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "../image-load.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static int files, ok, bad, maxW, maxH;
static size_t totalBytes;

static void walk(const char* dir) {
	DIR* d = opendir(dir);
	if (!d) {
		return;
	}
	struct dirent* e;
	while ((e = readdir(d))) {
		if (e->d_name[0] == '.') {
			continue;
		}
		char path[2048];
		snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
		struct stat st;
		if (stat(path, &st) != 0) {
			continue;
		}
		if (S_ISDIR(st.st_mode)) {
			walk(path);
			continue;
		}
		const char* ext = strrchr(e->d_name, '.');
		if (!ext || (strcmp(ext, ".png") && strcmp(ext, ".gif"))) {
			continue;
		}
		++files;
		struct IronmonImage img;
		char err[256];
		if (ironmonImageLoad(path, &img, err, sizeof(err)) && img.width > 0 && img.height > 0) {
			++ok;
			if (img.width > maxW) maxW = img.width;
			if (img.height > maxH) maxH = img.height;
			totalBytes += (size_t) img.width * img.height * 4;
			ironmonImageFree(&img);
		} else {
			++bad;
			printf("FAIL: %s: %s\n", path, err);
		}
	}
	closedir(d);
}

int main(int argc, char** argv) {
	if (argc < 2) {
		printf("usage: test-image <tracker dir>\n");
		return 2;
	}
	char images[1024];
	snprintf(images, sizeof(images), "%s/ironmon_tracker/images", argv[1]);
	walk(images);
	printf("images: %d files, %d decoded, %d failed; largest %dx%d; all decoded = %.1f MB RGBA\n",
	       files, ok, bad, maxW, maxH, totalBytes / 1048576.0);

	// Spot check: a GIF Pokemon icon (default icon set) has a transparent corner and opaque pixels
	char gifPath[2048];
	snprintf(gifPath, sizeof(gifPath), "%s/pokemon/1.gif", images);
	struct IronmonImage img;
	char err[256];
	int checks = 0, passed = 0;
	if (ironmonImageLoad(gifPath, &img, err, sizeof(err))) {
		int opaque = 0, i;
		for (i = 0; i < img.width * img.height; ++i) {
			opaque += (img.pixels[i] & 0xFF) == 0xFF;
		}
		++checks; passed += (img.pixels[0] & 0xFF) == 0;
		++checks; passed += opaque > 0;
		printf("pokemon/1.gif: %dx%d, corner alpha %u, %d opaque pixels\n", img.width, img.height,
		       img.pixels[0] & 0xFF, opaque);
		ironmonImageFree(&img);
	} else {
		printf("FAIL: %s\n", err);
		++checks;
	}
	printf("spot checks: %d/%d\n", passed, checks);
	return (bad || passed != checks) ? 1 : 0;
}
