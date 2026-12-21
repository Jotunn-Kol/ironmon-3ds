/* ironmon-3ds: java.util.Random and Collections.shuffle, bit for bit, for the randomizer port.
 * Written from the algorithms documented in the Java SE API (java.util.Random, java.util.Collections).
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef IRONMON_JRANDOM_H
#define IRONMON_JRANDOM_H

#include <stddef.h>
#include <stdint.h>

struct JRandom {
	uint64_t seed; // 48-bit LCG state
};

void jrandomSetSeed(struct JRandom*, int64_t seed);
int32_t jrandomNext(struct JRandom*, int bits);
int32_t jrandomNextInt(struct JRandom*);                     // nextInt()
int32_t jrandomNextIntBound(struct JRandom*, int32_t bound); // nextInt(bound), bound > 0
double jrandomNextDouble(struct JRandom*);
int jrandomNextBoolean(struct JRandom*);
int64_t jrandomNextLong(struct JRandom*);

// Collections.shuffle(list, rnd): for i = size .. 2, swap(i - 1, rnd.nextInt(i)). Elements of elemSize bytes
// (at most 64). nextIntBound is the generator call used, so the randomizer's call-counting wrapper can be passed.
void jshuffle(void* base, size_t count, size_t elemSize, int32_t (*nextIntBound)(void* ctx, int32_t bound), void* ctx);

#endif
