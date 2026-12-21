/* ironmon-3ds: checks jrandom.c against vectors printed by tools/oracle/JRandomVectors.java (real JDK).
 * Usage: test-jrandom < vectors.txt
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "../jrandom.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static int32_t viaGen(void* ctx, int32_t bound) {
	return jrandomNextIntBound(ctx, bound);
}

int main(void) {
	char line[512], op[32], res[256];
	long long seed, arg;
	long long curSeed = 0;
	int have = 0;
	struct JRandom r;
	long checked = 0, failed = 0;
	while (fgets(line, sizeof(line), stdin)) {
		if (sscanf(line, "%lld %31s %lld %255s", &seed, op, &arg, res) != 4) {
			continue;
		}
		if (!have || seed != curSeed) {
			jrandomSetSeed(&r, seed);
			curSeed = seed;
			have = 1;
		}
		char mine[256];
		if (!strcmp(op, "nextInt")) {
			snprintf(mine, sizeof(mine), "%" PRId32, jrandomNextIntBound(&r, (int32_t) arg));
		} else if (!strcmp(op, "nextDouble")) {
			double d = jrandomNextDouble(&r);
			int64_t bits;
			memcpy(&bits, &d, 8);
			snprintf(mine, sizeof(mine), "%" PRId64, bits);
		} else if (!strcmp(op, "nextIntU")) {
			snprintf(mine, sizeof(mine), "%" PRId32, jrandomNextInt(&r));
		} else if (!strcmp(op, "nextBoolean")) {
			snprintf(mine, sizeof(mine), "%d", jrandomNextBoolean(&r));
		} else if (!strcmp(op, "nextLong")) {
			snprintf(mine, sizeof(mine), "%" PRId64, jrandomNextLong(&r));
		} else if (!strcmp(op, "shuffle25")) {
			int v[25];
			for (int i = 0; i < 25; ++i) {
				v[i] = i;
			}
			jshuffle(v, 25, sizeof(int), viaGen, &r);
			mine[0] = 0;
			for (int i = 0; i < 25; ++i) {
				snprintf(mine + strlen(mine), sizeof(mine) - strlen(mine), "%d,", v[i]);
			}
		} else {
			continue;
		}
		++checked;
		if (strcmp(mine, res)) {
			if (++failed <= 10) {
				printf("MISMATCH seed %lld %s %lld: java %s, c %s\n", seed, op, arg, res, mine);
			}
		}
	}
	printf("jrandom: %ld values checked against the JDK, %ld mismatches\n", checked, failed);
	return failed != 0 || checked == 0;
}
