/* ironmon-3ds: randomizer port: allocation tracking. Every randomizer source includes this first, so its
 * malloc/calloc/realloc/free/strdup go through a tracked list; uprAllocFreeAll() then releases everything a run left
 * behind (the Java relies on its garbage collector, and the 3DS app must not leak a ROM-sized heap per New Run).
 * Not thread-safe: one randomization at a time.
 *
 * Copyright (C) ironmon-3ds. MPL-2.0.
 */
#ifndef IRONMON_UPR_ALLOC_H
#define IRONMON_UPR_ALLOC_H

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

void* uprMalloc(size_t size);
void* uprCalloc(size_t count, size_t size);
void* uprRealloc(void* p, size_t size);
void uprFree(void* p);
char* uprStrdup(const char* s);
void uprAllocFreeAll(void);   // frees every tracked block still alive
size_t uprAllocLiveCount(void);
size_t uprAllocLiveBytes(void);
char* uprStrdupUntracked(const char* s); // plain malloc: survives uprAllocFreeAll

#ifndef UPR_ALLOC_IMPL
#define malloc uprMalloc
#define calloc uprCalloc
#define realloc uprRealloc
#define free uprFree
#define strdup uprStrdup
#endif

#endif
