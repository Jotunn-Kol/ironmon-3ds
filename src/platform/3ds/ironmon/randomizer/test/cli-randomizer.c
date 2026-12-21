/* ironmon-3ds: drives uprCliInvoke like "java -jar PokeRandoZX.jar cli ...".
 * Usage: cli-randomizer <data dir> <seed> <cli args...>   (seed: a number, or "pick" for RandomSource.pickSeed)
 * Prints the jar-style stdout/stderr, then "exit=N seed=S live-allocs=A".
 *
 * Copyright (C) the UPR-ZX team and Dabomstew (original Java). Port: ironmon-3ds. GPL-3.0-or-later.
 */
#include "../upr-cli.h"
#include "../upr-alloc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef malloc
#undef free

static const char* dataDir;

struct _Cached {
	char name[160];
	uint8_t* data;
	size_t size;
};
static struct _Cached cache[64];
static int nCache;

static const uint8_t* loadData(const char* name, size_t* size) {
	for (int i = 0; i < nCache; ++i) {
		if (!strcmp(cache[i].name, name)) {
			*size = cache[i].size;
			return cache[i].data;
		}
	}
	char path[512];
	snprintf(path, sizeof(path), "%s/%s", dataDir, name);
	FILE* f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t* b = malloc((size_t) n + 1);
	if (fread(b, 1, (size_t) n, f) != (size_t) n) exit(2);
	fclose(f);
	if (nCache < 64) {
		snprintf(cache[nCache].name, sizeof(cache[nCache].name), "%s", name);
		cache[nCache].data = b;
		cache[nCache].size = (size_t) n;
		++nCache;
	}
	*size = (size_t) n;
	return b;
}

static int64_t pickSeed(void) { // RandomSource.pickSeed: 6 random bytes, little endian
	uint8_t by[6];
	FILE* f = fopen("/dev/urandom", "rb");
	if (!f || fread(by, 1, 6, f) != 6) exit(2);
	fclose(f);
	int64_t v = 0;
	for (int i = 0; i < 6; ++i) v |= (int64_t) by[i] << (8 * i);
	return v;
}

int main(int argc, char** argv) {
	if (argc < 3) return 2;
	dataDir = argv[1];
	struct UprCliEnv env = { 0 };
	env.loadData = loadData;
	if (!strcmp(argv[2], "pick")) env.pickSeed = pickSeed;
	else env.forcedSeed = strtoll(argv[2], NULL, 10);
	struct UprCliResult res;
	uprCliInvoke(&env, argc - 3, (const char* const*) argv + 3, &res);
	fputs(res.out, stdout);
	fputs(res.err, stderr);
	printf("exit=%d seed=%lld live-allocs=%zu\n", res.exitCode, (long long) res.seed, uprAllocLiveCount());
	uprCliResultFree(&res);
	return res.exitCode;
}
