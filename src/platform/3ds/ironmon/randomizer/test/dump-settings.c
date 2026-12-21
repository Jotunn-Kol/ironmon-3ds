/* ironmon-3ds: prints all Settings fields the C port reads from a .rnqs file, in DumpSettings.java's format.
 * Usage: dump-settings <file.rnqs>
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds. GPL-3.0-or-later.
 */
#include "../upr-alloc.h" // same allocator as the randomizer sources (strings they return are freed here)
#include "../upr-settings.h"

#include <stdlib.h>

int main(int argc, char** argv) {
	if (argc < 2) return 2;
	FILE* f = fopen(argv[1], "rb");
	if (!f) return 2;
	static uint8_t buf[4096];
	size_t n = fread(buf, 1, sizeof(buf), f);
	fclose(f);
	struct UprSettings s;
	const char* err = NULL;
	if (!uprSettingsRead(&s, buf, n, &err)) {
		printf("ERROR %s\n", err);
		return 1;
	}
	uprSettingsDump(&s);
	char str[512];
	uprSettingsToString(&s, str, sizeof(str));
	printf("toString=%s\n", str);
	return 0;
}
