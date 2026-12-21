/* ironmon-3ds: fuzz test: uprSearch (memchr + memcmp) against the Java's KMP loop (RomFunctions.search), kept here
 * verbatim from the first port. Random haystacks over a 3-letter alphabet give many overlapping/partial matches.
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds. GPL-3.0-or-later.
 */
#include "../upr-alloc.h"
#include "../upr-gen3-base.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void kmpSearch(const uint8_t* haystack, int32_t begin, int32_t end, const uint8_t* needle, int32_t needleSize,
               struct UprIntList* out) {
	if (needleSize < 2) {
		return; // the Java table builder throws for a 1-byte needle
	}
	int32_t* table = malloc(sizeof(int32_t) * (size_t) needleSize);
	int32_t pos = 2, j = 0;
	table[0] = -1;
	table[1] = 0;
	while (pos < needleSize) {
		if (needle[pos - 1] == needle[j]) {
			table[pos] = j + 1;
			++pos;
			++j;
		} else if (j > 0) {
			j = table[j];
		} else {
			table[pos] = 0;
			++pos;
		}
	}
	int32_t currentMatchStart = begin, currentCharacterPosition = 0;
	while (currentMatchStart + currentCharacterPosition < end) {
		if (needle[currentCharacterPosition] == haystack[currentCharacterPosition + currentMatchStart]) {
			++currentCharacterPosition;
			if (currentCharacterPosition == needleSize) {
				uprIntListAdd(out, currentMatchStart);
				currentCharacterPosition = 0;
				currentMatchStart += needleSize;
			}
		} else {
			currentMatchStart = currentMatchStart + currentCharacterPosition - table[currentCharacterPosition];
			if (table[currentCharacterPosition] > -1) {
				currentCharacterPosition = table[currentCharacterPosition];
			} else {
				currentCharacterPosition = 0;
			}
		}
	}
	free(table);
}


static int32_t kmpSearchForFirst(const uint8_t* haystack, int32_t docSize, int32_t begin, const uint8_t* needle, int32_t needleSize) {
	if (needleSize < 2) {
		return -1;
	}
	int32_t* table = malloc(sizeof(int32_t) * (size_t) needleSize);
	int32_t pos = 2, j = 0;
	table[0] = -1;
	table[1] = 0;
	while (pos < needleSize) {
		if (needle[pos - 1] == needle[j]) {
			table[pos] = j + 1;
			++pos;
			++j;
		} else if (j > 0) {
			j = table[j];
		} else {
			table[pos] = 0;
			++pos;
		}
	}
	int32_t currentMatchStart = begin, currentCharacterPosition = 0, result = -1;
	while (currentMatchStart + currentCharacterPosition < docSize) {
		if (needle[currentCharacterPosition] == haystack[currentCharacterPosition + currentMatchStart]) {
			++currentCharacterPosition;
			if (currentCharacterPosition == needleSize) {
				result = currentMatchStart;
				break;
			}
		} else {
			currentMatchStart = currentMatchStart + currentCharacterPosition - table[currentCharacterPosition];
			currentCharacterPosition = table[currentCharacterPosition] > -1 ? table[currentCharacterPosition] : 0;
		}
	}
	free(table);
	return result;
}

static int32_t refFreeSpaceFinder(const uint8_t* data, int32_t size, uint8_t freeSpace, int32_t amount, int32_t offset, bool longAligned) {
	int32_t extra = longAligned ? 5 : 2;
	uint8_t needle[64];
	memset(needle, freeSpace, (size_t) (amount + extra));
	int32_t found = kmpSearchForFirst(data, size, offset, needle, amount + extra);
	return longAligned ? (int32_t) ((uint32_t) (found + 5) & ~3u) : found + 2;
}

int main(void) {
	uint32_t state = 12345u;
#define RND() (state = state * 1103515245u + 12345u, (state >> 16) & 0x7FFF)
	uint8_t hay[2048], needle[8];
	long cases = 0, mismatches = 0, matches = 0;
	for (int iter = 0; iter < 200000; ++iter) {
		int n = 1 + (int) (RND() % 2000);
		for (int i = 0; i < n; ++i) hay[i] = (uint8_t) (RND() % 3);
		int len = 2 + (int) (RND() % 6);
		for (int i = 0; i < len; ++i) needle[i] = (uint8_t) (RND() % 3);
		int begin = (int) (RND() % (unsigned) n);
		int end = begin + (int) (RND() % (unsigned) (n - begin + 1));
		struct UprIntList a = { 0 }, b = { 0 };
		kmpSearch(hay, begin, end, needle, len, &a);
		uprSearch(hay, begin, end, needle, len, &b);
		++cases;
		matches += (long) a.n;
		if (a.n != b.n || (a.n && memcmp(a.v, b.v, sizeof(int32_t) * a.n))) {
			if (++mismatches < 5) printf("MISMATCH n=%d len=%d begin=%d end=%d: kmp %zu vs new %zu\n", n, len, begin, end, a.n, b.n);
		}
		uprIntListFree(&a);
		uprIntListFree(&b);
	}
	printf("search: %ld random cases, %ld matches, %ld mismatches vs the Java KMP\n", cases, matches, mismatches);
	long ffCases = 0, ffMismatch = 0, ffFound = 0;
	for (int iter = 0; iter < 200000; ++iter) {
		int n = 1 + (int) (RND() % 2000);
		int density = 1 + (int) (RND() % 9); // how often a byte is free space
		for (int i = 0; i < n; ++i) hay[i] = (RND() % 10) < (unsigned) density ? 0xFF : (uint8_t) (RND() % 3);
		int amount = 1 + (int) (RND() % 20);
		int offset = (int) (RND() % (unsigned) n);
		bool aligned = RND() & 1;
		struct UprRom rom = { .data = hay, .size = (size_t) n };
		int32_t a = refFreeSpaceFinder(hay, n, 0xFF, amount, offset, aligned);
		int32_t b = uprFreeSpaceFinder(&rom, 0xFF, amount, offset, aligned);
		++ffCases;
		if (a >= 0) ++ffFound;
		if (a != b && ++ffMismatch < 5) printf("FREE SPACE MISMATCH n=%d amount=%d offset=%d aligned=%d: %d vs %d\n", n, amount, offset, aligned, a, b);
	}
	printf("free space: %ld random cases, %ld found, %ld mismatches vs the Java KMP\n", ffCases, ffFound, ffMismatch);
	return mismatches != 0 || ffMismatch != 0;
}
