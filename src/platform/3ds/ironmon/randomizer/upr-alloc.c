/* ironmon-3ds: randomizer port: allocation tracking (see upr-alloc.h). MPL-2.0. */
#define UPR_ALLOC_IMPL
#include "upr-alloc.h"

#include <stdint.h>

union _Hdr {
	struct {
		union _Hdr* prev;
		union _Hdr* next;
		size_t size;
	} h;
	long double ld; // alignment (max_align_t is C11; the build is gnu99)
	long long ll;
	void* vp;
};

static union _Hdr* _head;
static size_t _count, _bytes;

static void _link(union _Hdr* b) {
	b->h.prev = NULL;
	b->h.next = _head;
	if (_head) _head->h.prev = b;
	_head = b;
	++_count;
	_bytes += b->h.size;
}

static void _unlink(union _Hdr* b) {
	if (b->h.prev) b->h.prev->h.next = b->h.next;
	else _head = b->h.next;
	if (b->h.next) b->h.next->h.prev = b->h.prev;
	--_count;
	_bytes -= b->h.size;
}

void* uprMalloc(size_t size) {
	union _Hdr* b = malloc(sizeof(*b) + size);
	if (!b) return NULL;
	b->h.size = size;
	_link(b);
	return b + 1;
}

void* uprCalloc(size_t count, size_t size) {
	if (size && count > SIZE_MAX / size) return NULL;
	void* p = uprMalloc(count * size);
	if (p) memset(p, 0, count * size);
	return p;
}

void* uprRealloc(void* p, size_t size) {
	if (!p) return uprMalloc(size);
	union _Hdr* b = (union _Hdr*) p - 1;
	_unlink(b);
	union _Hdr* nb = realloc(b, sizeof(*nb) + size);
	if (!nb) {
		_link(b);
		return NULL;
	}
	nb->h.size = size;
	_link(nb);
	return nb + 1;
}

void uprFree(void* p) {
	if (!p) return;
	union _Hdr* b = (union _Hdr*) p - 1;
	_unlink(b);
	free(b);
}

char* uprStrdup(const char* s) {
	size_t n = strlen(s) + 1;
	char* d = uprMalloc(n);
	if (d) memcpy(d, s, n);
	return d;
}

void uprAllocFreeAll(void) {
	while (_head) {
		union _Hdr* b = _head;
		_unlink(b);
		free(b);
	}
}

size_t uprAllocLiveCount(void) {
	return _count;
}

size_t uprAllocLiveBytes(void) {
	return _bytes;
}

char* uprStrdupUntracked(const char* s) {
	size_t n = strlen(s) + 1;
	char* d = malloc(n);
	if (d) memcpy(d, s, n);
	return d;
}
