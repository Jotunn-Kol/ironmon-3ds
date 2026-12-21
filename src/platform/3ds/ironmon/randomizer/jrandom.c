/* ironmon-3ds: java.util.Random and Collections.shuffle. See jrandom.h.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "upr-alloc.h" // first: tracked allocations (see upr-alloc.h)
#include "jrandom.h"

#include <string.h>

#define MULTIPLIER 0x5DEECE66DULL
#define ADDEND 0xBULL
#define MASK ((1ULL << 48) - 1)

void jrandomSetSeed(struct JRandom* r, int64_t seed) {
	r->seed = ((uint64_t) seed ^ MULTIPLIER) & MASK;
}

int32_t jrandomNext(struct JRandom* r, int bits) {
	r->seed = (r->seed * MULTIPLIER + ADDEND) & MASK;
	return (int32_t) (uint32_t) (r->seed >> (48 - bits));
}

int32_t jrandomNextInt(struct JRandom* r) {
	return jrandomNext(r, 32);
}

int32_t jrandomNextIntBound(struct JRandom* r, int32_t bound) {
	int32_t rv = jrandomNext(r, 31);
	int32_t m = bound - 1;
	if ((bound & m) == 0) { // power of two
		return (int32_t) (((int64_t) bound * (int64_t) rv) >> 31);
	}
	// Java: for (int u = r; u - (r = u % bound) + m < 0; u = next(31)); (32-bit wraparound)
	for (int32_t u = rv;; u = jrandomNext(r, 31)) {
		rv = u % bound;
		if ((int32_t) ((uint32_t) u - (uint32_t) rv + (uint32_t) m) >= 0) {
			return rv;
		}
	}
}

double jrandomNextDouble(struct JRandom* r) {
	int64_t hi = jrandomNext(r, 26);
	int64_t lo = jrandomNext(r, 27);
	return (double) ((hi << 27) + lo) * (1.0 / (double) (1ULL << 53));
}

int jrandomNextBoolean(struct JRandom* r) {
	return jrandomNext(r, 1) != 0;
}

int64_t jrandomNextLong(struct JRandom* r) {
	int64_t hi = jrandomNext(r, 32);
	int64_t lo = jrandomNext(r, 32);
	return (int64_t) ((uint64_t) hi << 32) + lo;
}

void jshuffle(void* base, size_t count, size_t elemSize, int32_t (*nextIntBound)(void* ctx, int32_t bound), void* ctx) {
	unsigned char* b = base;
	unsigned char tmp[64];
	if (elemSize > sizeof(tmp)) {
		return;
	}
	for (size_t i = count; i > 1; --i) {
		size_t j = (size_t) nextIntBound(ctx, (int32_t) i);
		if (j != i - 1) {
			memcpy(tmp, b + (i - 1) * elemSize, elemSize);
			memcpy(b + (i - 1) * elemSize, b + j * elemSize, elemSize);
			memcpy(b + j * elemSize, tmp, elemSize);
		}
	}
}
