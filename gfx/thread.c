/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// The device of gfx-thread.h. Calls go into blocks of memory as records, each with a header and whatever
// its call is given. The caller's thread fills a block and the device's empties it. An emptied one goes on
// top of a pile that the next is taken from, so few are in use and they stay in the processor's cache.
//
// Buffers, textures and the rest are boxes: the caller has the box at once, and the thread puts the real
// thing in it when it gets to that call. Only the thread ever looks inside, so nothing is locked.

#include "gfx-thread.h"

#include "gfx-backend.h"

#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	BLOCK = 128 * 1024,       // a block's usual size. A call with more gets one of its own
	WAKE = 16 * 1024,         // the thread is woken for this much, or when a pass ends and the like
	PLACES = 1024,            // stream places that are made at a time
};

struct Box { void* real; };
struct Buffer { void* real; size_t offset; };   // a buffer, or the place in one where gfxStream's memory went
struct Texture { void* real; size_t bytes; };   // and a pixel's size

struct Block {
	_Atomic(size_t) filled;       // how far the thread may go
	size_t size;
	struct Block* _Atomic below;  // on the pile
	struct Block* next;           // the caller's: where it went on, and how far this one was filled
	size_t end;
	_Alignas(16) uint8_t bytes[];
};

struct Dev {
	GfxDevice base;
	GfxDevice* real;
	struct GfxThreadOptions options;
	pthread_t thread;
	pthread_mutex_t mutex;
	pthread_cond_t wake, done;

	// The caller's
	struct Block* block;
	size_t at, told;              // how much is written, and how much of it the thread was last woken for
	struct Block* untold;         // the first block that the thread doesn't have all of
	struct Buffer** places;       // the turn's places for streams, PLACES in each
	uint32_t placeBlocks, place;
	uint32_t flushes, runs;

	// Both threads'
	struct Block* _Atomic pile;
	atomic_bool asleep, waited;       // the thread is, and the caller waits for it
	_Atomic(uint32_t) ran, flushed;   // gfxThreadRun's calls, and the turns, that the thread is done with
	atomic_bool lost;

	// The thread's
	struct Block* reading;
	size_t readAt;
	bool noPass;                  // in a pass whose target couldn't be made
};

#define DEV(device) ((struct Dev*) (device))

enum Op {
	OP_NEXT, OP_QUIT, OP_RUN, OP_POST, OP_FLUSH,
	OP_CREATE_BUFFER, OP_DESTROY_BUFFER, OP_UPDATE_BUFFER, OP_STREAM, OP_COPY_BUFFER,
	OP_CREATE_TEXTURE, OP_DESTROY_TEXTURE, OP_UPLOAD, OP_COPY, OP_BLIT, OP_RESOLVE, OP_CLEAR_TEXTURE,
	OP_DESTROY_PROGRAM, OP_PREPARE, OP_BEGIN_PASS, OP_END_PASS, OP_VIEWPORT, OP_SCISSOR, OP_BLEND_COLOR, OP_STENCIL_REFERENCE,
	OP_DEPTH_BIAS, OP_CLEAR_RECT, OP_USE, OP_CONSTANTS, OP_BIND_BUFFER, OP_BIND_TEXTURE, OP_BIND_STORAGE_TEXTURE, OP_BIND_VERTICES,
	OP_BIND_INDICES, OP_DRAW, OP_DRAW_INDEXED, OP_DISPATCH, OP_CREATE_READBACK, OP_DESTROY_READBACK, OP_READ_TEXTURE, OP_READ_BUFFER,
	OP_CREATE_TIMER, OP_DESTROY_TIMER, OP_TIMER_START, OP_TIMER_STOP,
};

// A record: this, and then its data (at 16 bytes' alignment)
struct Record {
	_Alignas(16) uint32_t op;
	uint32_t size;                // with everything after it
	void* a;
	void* b;
	size_t n, m;
	union {
		int i[9];
		float f[4];
		GfxRef refs[2];
		struct { float value[4]; int target, x, y, width, height; } clear;
		struct GfxSampler sampler;
		struct GfxTextureInfo texture;
		struct GfxBufferInfo buffer;
		void (*what)(GfxDevice* real, void* arg);
	};
};
_Static_assert(sizeof(struct Record) % 16 == 0, "data after a record is aligned");

// ---- The caller's side

// Lets the thread have all that's written, and wakes it when there's enough or it has to be now
static void tell(struct Dev* d, bool now) {
	for (struct Block* b = d->untold; b != d->block;) {
		struct Block* const next = b->next;   // (once it's told, the thread may empty it and give it back)
		atomic_store_explicit(&b->filled, b->end, memory_order_release);
		b = next;
		now = true;
	}
	d->untold = d->block;
	atomic_store(&d->block->filled, d->at);
	if (now || d->at - d->told >= WAKE) {
		d->told = d->at;
		if (atomic_load(&d->asleep)) {
			pthread_mutex_lock(&d->mutex);
			pthread_cond_signal(&d->wake);
			pthread_mutex_unlock(&d->mutex);
		}
	}
}

static struct Block* blockTake(struct Dev* d, size_t size) {
	// (Only this side takes from the pile, so the one on top can't go and come back in between)
	struct Block* b = size <= BLOCK ? atomic_load(&d->pile) : NULL;
	while (b && !atomic_compare_exchange_weak(&d->pile, &b, atomic_load(&b->below))) {
	}
	if (!b) {
		void* room;
		size = size < BLOCK ? BLOCK : size;
		if (posix_memalign(&room, 64, sizeof(*b) + size)) {
			return NULL;
		}
		b = room;
		b->size = size;
	}
	atomic_store_explicit(&b->filled, 0, memory_order_relaxed);
	return b;
}

// A record with room for extra bytes after it, or NULL without memory
static struct Record* put(struct Dev* d, enum Op op, size_t extra) {
	size_t const size = (sizeof(struct Record) + extra + 15) & ~(size_t) 15;
	if (d->at + size + sizeof(struct Record) > d->block->size) {   // (the way on has to fit as well)
		struct Block* const next = blockTake(d, size + sizeof(struct Record));
		if (!next) {
			gfxFail(&d->base, "out of memory");
			return NULL;
		}
		struct Record* const on = (struct Record*) (d->block->bytes + d->at);
		on->op = OP_NEXT;
		on->size = sizeof(*on);
		on->a = next;
		d->block->next = next;
		d->block->end = d->at + sizeof(*on);
		d->block = next;
		d->at = d->told = 0;
	}
	struct Record* const r = (struct Record*) (d->block->bytes + d->at);
	r->op = op;
	r->size = (uint32_t) size;
	d->at += size;
	return r;
}
static void put2(struct Dev* d, enum Op op, void* a, void* b) {
	struct Record* const r = put(d, op, 0);
	if (r) {
		r->a = a;
		r->b = b;
	}
}

static bool reached(const _Atomic(uint32_t)* count, uint32_t wanted) { return (int32_t) (atomic_load(count) - wanted) >= 0; }
static void waitFor(struct Dev* d, const _Atomic(uint32_t)* count, uint32_t wanted) {
	tell(d, true);
	for (int i = 0; i < 50 && !reached(count, wanted); ++i) {
		sched_yield();
	}
	if (!reached(count, wanted)) {
		pthread_mutex_lock(&d->mutex);
		atomic_store(&d->waited, true);
		while (!reached(count, wanted)) {
			pthread_cond_wait(&d->done, &d->mutex);
		}
		atomic_store(&d->waited, false);
		pthread_mutex_unlock(&d->mutex);
	}
	if (atomic_load(&d->lost)) {
		d->base.lost = true;
	}
}

void gfxThreadRun(GfxDevice* device, void (*what)(GfxDevice* real, void* arg), void* arg) {
	struct Dev* const d = DEV(device);
	struct Record* const r = put(d, OP_RUN, 0);
	if (r) {
		r->what = what;
		r->a = arg;
		waitFor(d, &d->ran, ++d->runs);
	}
}
void gfxThreadPost(GfxDevice* device, void (*what)(GfxDevice* real, void* arg), const void* arg, size_t size) {
	struct Dev* const d = DEV(device);
	struct Record* const r = put(d, OP_POST, size);
	if (r) {
		r->what = what;
		memcpy(r + 1, arg, size);
		tell(d, true);
	}
}

// What a call gives back, with what it's given, for gfxThreadRun
struct Asked {
	struct Dev* d;
	void *a, *b;
	const void *c, *e;
	void* given;
	bool yes;
	struct GfxMemoryUse use;
};

static void onMemoryUse(GfxDevice* real, void* arg) { ((struct Asked*) arg)->use = gfxMemoryUse(real); }
static struct GfxMemoryUse threadMemoryUse(GfxDevice* device) {
	struct Asked q = { 0 };
	gfxThreadRun(device, onMemoryUse, &q);
	return q.use;
}

static GfxBuffer* threadCreateBuffer(GfxDevice* device, const struct GfxBufferInfo* info) {
	struct Buffer* const b = calloc(1, sizeof(*b));
	struct Record* const r = b ? put(DEV(device), OP_CREATE_BUFFER, 0) : NULL;
	if (!r) {
		free(b);
		return NULL;
	}
	r->a = b;
	r->buffer = *info;
	return (GfxBuffer*) b;
}
static void threadDestroyBuffer(GfxDevice* device, GfxBuffer* buffer) {
	if (buffer) {
		put2(DEV(device), OP_DESTROY_BUFFER, buffer, NULL);
	}
}
static void onMapBuffer(GfxDevice* real, void* arg) {
	struct Asked* const q = arg;
	void* const b = ((struct Buffer*) q->a)->real;
	q->given = b ? gfxMapBuffer(real, b) : NULL;
}
static void* threadMapBuffer(GfxDevice* device, GfxBuffer* buffer) {
	struct Asked q = { .a = buffer };
	gfxThreadRun(device, onMapBuffer, &q);
	return q.given;
}
static void threadUpdateBuffer(GfxDevice* device, GfxBuffer* buffer, size_t offset, const void* data, size_t size) {
	struct Record* const r = put(DEV(device), OP_UPDATE_BUFFER, size);
	if (r) {
		r->a = buffer;
		r->n = offset;
		r->m = size;
		memcpy(r + 1, data, size);
	}
}
static void* threadStream(GfxDevice* device, size_t size, size_t align, GfxRef* ref) {
	struct Dev* const d = DEV(device);
	if (d->place == d->placeBlocks * PLACES) {
		struct Buffer** const more = realloc(d->places, (d->placeBlocks + 1) * sizeof(*more));
		struct Buffer* const block = more ? calloc(PLACES, sizeof(*block)) : NULL;
		d->places = more ? more : d->places;
		if (!block) {
			gfxFail(device, "out of memory");
			return NULL;
		}
		d->places[d->placeBlocks++] = block;
	}
	struct Record* const r = put(d, OP_STREAM, size);
	if (!r) {
		return NULL;
	}
	r->a = &d->places[d->place / PLACES][d->place % PLACES];
	r->n = size;
	r->m = align;
	d->place++;
	*ref = (GfxRef) { r->a, 0 };
	return r + 1;
}
static void threadCopyBuffer(GfxDevice* device, GfxRef to, GfxRef from, size_t size) {
	struct Record* const r = put(DEV(device), OP_COPY_BUFFER, 0);
	if (r) {
		r->refs[0] = to;
		r->refs[1] = from;
		r->n = size;
	}
}

static GfxTexture* threadCreateTexture(GfxDevice* device, const struct GfxTextureInfo* info) {
	struct Texture* const t = calloc(1, sizeof(*t));
	struct Record* const r = t ? put(DEV(device), OP_CREATE_TEXTURE, 0) : NULL;
	if (!r) {
		free(t);
		return NULL;
	}
	t->bytes = (size_t) gfxFormatBytes(info->format);
	r->a = t;
	r->texture = *info;
	return (GfxTexture*) t;
}
GfxTexture* gfxThreadTextureEmpty(GfxDevice* device) {
	struct Texture* const t = calloc(1, sizeof(*t));
	if (t) {
		t->bytes = 4;
	}
	return (GfxTexture*) t;
}
GfxTexture* gfxThreadTexture(GfxTexture* texture) { return ((struct Texture*) texture)->real; }
void gfxThreadTextureSet(GfxTexture* texture, GfxTexture* real) { ((struct Texture*) texture)->real = real; }
static void threadDestroyTexture(GfxDevice* device, GfxTexture* texture) {
	if (texture) {
		put2(DEV(device), OP_DESTROY_TEXTURE, texture, NULL);
	}
}
static void threadUploadTexture(GfxDevice* device, GfxTexture* texture, int x, int y, int width, int height, const void* pixels, size_t pitch) {
	size_t const row = (size_t) width * ((struct Texture*) texture)->bytes;
	struct Record* const r = width > 0 && height > 0 ? put(DEV(device), OP_UPLOAD, row * (size_t) height) : NULL;
	if (!r) {
		return;
	}
	r->a = texture;
	r->i[0] = x, r->i[1] = y, r->i[2] = width, r->i[3] = height;
	if (!pitch || pitch == row) {
		memcpy(r + 1, pixels, row * (size_t) height);
	} else {
		for (int i = 0; i < height; ++i) {
			memcpy((uint8_t*) (r + 1) + (size_t) i * row, (const uint8_t*) pixels + (size_t) i * pitch, row);
		}
	}
	tell(DEV(device), false);
}
static void threadCopyTexture(GfxDevice* device, GfxTexture* to, int toX, int toY, GfxTexture* from, int fromX, int fromY, int width, int height) {
	struct Record* const r = put(DEV(device), OP_COPY, 0);
	if (r) {
		r->a = to;
		r->b = from;
		r->i[0] = toX, r->i[1] = toY, r->i[2] = fromX, r->i[3] = fromY, r->i[4] = width, r->i[5] = height;
	}
}
static void threadBlitTexture(GfxDevice* device, GfxTexture* to, const int toRect[4], GfxTexture* from, const int fromRect[4], enum GfxFilter filter) {
	struct Record* const r = put(DEV(device), OP_BLIT, 0);
	if (r) {
		r->a = to;
		r->b = from;
		memcpy(r->i, toRect, 4 * sizeof(int));
		memcpy(r->i + 4, fromRect, 4 * sizeof(int));
		r->i[8] = filter;
	}
}
static void threadResolveTexture(GfxDevice* device, GfxTexture* to, GfxTexture* from, int x, int y, int width, int height) {
	struct Record* const r = put(DEV(device), OP_RESOLVE, 0);
	if (r) {
		r->a = to;
		r->b = from;
		r->i[0] = x, r->i[1] = y, r->i[2] = width, r->i[3] = height;
	}
}
static void threadClearTexture(GfxDevice* device, GfxTexture* texture, const float value[4]) {
	struct Record* const r = put(DEV(device), OP_CLEAR_TEXTURE, 0);
	if (r) {
		r->a = texture;
		memcpy(r->f, value, sizeof(r->f));
	}
}

static void onCreateProgram(GfxDevice* real, void* arg) {
	struct Asked* const q = arg;
	if (!(q->given = gfxCreateProgram(real, q->c))) {
		snprintf(q->d->base.error, sizeof(q->d->base.error), "%s", real->error);
	}
}
static GfxProgram* threadCreateProgram(GfxDevice* device, const struct GfxProgramInfo* info) {
	struct Box* const p = calloc(1, sizeof(*p));
	struct Asked q = { .d = DEV(device), .c = info };
	if (p) {
		gfxThreadRun(device, onCreateProgram, &q);
	}
	if (!q.given) {
		free(p);
		return NULL;
	}
	p->real = q.given;   // (the thread has it with the next record)
	return (GfxProgram*) p;
}
static void threadDestroyProgram(GfxDevice* device, GfxProgram* program) {
	if (program) {
		put2(DEV(device), OP_DESTROY_PROGRAM, program, NULL);
	}
}
static void threadPrepare(GfxDevice* device, GfxProgram* program, const struct GfxState* state, const struct GfxLayout* layout) {
	struct Record* const r = put(DEV(device), OP_PREPARE, sizeof(*state) + sizeof(*layout));
	if (r) {
		r->a = program;
		r->m = state != NULL;
		r->n = layout != NULL;
		if (state) {
			memcpy(r + 1, state, sizeof(*state));
		}
		if (layout) {
			memcpy((uint8_t*) (r + 1) + sizeof(*state), layout, sizeof(*layout));
		}
		tell(DEV(device), true);
	}
}
static void onPrepared(GfxDevice* real, void* arg) {
	struct Asked* const q = arg;
	q->yes = gfxPrepared(real, ((struct Box*) q->a)->real, q->c, q->e);
}
static bool threadPrepared(GfxDevice* device, GfxProgram* program, const struct GfxState* state, const struct GfxLayout* layout) {
	struct Asked q = { .a = program, .c = state, .e = layout };
	gfxThreadRun(device, onPrepared, &q);
	return q.yes;
}

static void threadBeginPass(GfxDevice* device, const struct GfxPass* pass) {
	struct Record* const r = put(DEV(device), OP_BEGIN_PASS, sizeof(*pass));
	if (r) {
		memcpy(r + 1, pass, sizeof(*pass));
	}
}
static void threadEndPass(GfxDevice* device) {
	put2(DEV(device), OP_END_PASS, NULL, NULL);
	tell(DEV(device), true);
}
static void putFloats(GfxDevice* device, enum Op op, float a, float b, float c, float e) {
	struct Record* const r = put(DEV(device), op, 0);
	if (r) {
		r->f[0] = a, r->f[1] = b, r->f[2] = c, r->f[3] = e;
	}
}
static void putInts(GfxDevice* device, enum Op op, int a, int b, int c, int e) {
	struct Record* const r = put(DEV(device), op, 0);
	if (r) {
		r->i[0] = a, r->i[1] = b, r->i[2] = c, r->i[3] = e;
	}
}
static void threadViewport(GfxDevice* device, float x, float y, float width, float height) { putFloats(device, OP_VIEWPORT, x, y, width, height); }
static void threadScissor(GfxDevice* device, int x, int y, int width, int height) { putInts(device, OP_SCISSOR, x, y, width, height); }
static void threadBlendColor(GfxDevice* device, const float color[4]) { putFloats(device, OP_BLEND_COLOR, color[0], color[1], color[2], color[3]); }
static void threadStencilReference(GfxDevice* device, int reference) { putInts(device, OP_STENCIL_REFERENCE, reference, 0, 0, 0); }
static void threadDepthBias(GfxDevice* device, float constant, float slope) { putFloats(device, OP_DEPTH_BIAS, constant, slope, 0, 0); }
static void threadClearRect(GfxDevice* device, int target, int x, int y, int width, int height, const float value[4]) {
	struct Record* const r = put(DEV(device), OP_CLEAR_RECT, 0);
	if (r) {
		memcpy(r->clear.value, value, sizeof(r->clear.value));
		r->clear.target = target;
		r->clear.x = x, r->clear.y = y, r->clear.width = width, r->clear.height = height;
		tell(DEV(device), false);
	}
}
static void threadUse(GfxDevice* device, GfxProgram* program, const struct GfxState* state) {
	struct Record* const r = put(DEV(device), OP_USE, sizeof(*state));
	if (r) {
		r->a = program;
		r->m = state != NULL;
		if (state) {
			memcpy(r + 1, state, sizeof(*state));
		}
	}
}
static void threadConstants(GfxDevice* device, const void* data, int size) {
	struct Record* const r = put(DEV(device), OP_CONSTANTS, (size_t) size);
	if (r) {
		r->n = (size_t) size;
		memcpy(r + 1, data, (size_t) size);
	}
}
static void putRef(GfxDevice* device, enum Op op, GfxRef ref, int which, size_t size) {
	struct Record* const r = put(DEV(device), op, 0);
	if (r) {
		r->refs[0] = ref;
		r->n = (size_t) which;
		r->m = size;
	}
}
static void threadBindBuffer(GfxDevice* device, int binding, GfxRef ref, size_t size) { putRef(device, OP_BIND_BUFFER, ref, binding, size); }
static void threadBindVertices(GfxDevice* device, GfxRef ref) { putRef(device, OP_BIND_VERTICES, ref, 0, 0); }
static void threadBindIndices(GfxDevice* device, GfxRef ref, bool wide) { putRef(device, OP_BIND_INDICES, ref, wide, 0); }
static void threadBindTexture(GfxDevice* device, int binding, GfxTexture* texture, struct GfxSampler sampler) {
	struct Record* const r = put(DEV(device), OP_BIND_TEXTURE, 0);
	if (r) {
		r->a = texture;
		r->n = (size_t) binding;
		r->sampler = sampler;
	}
}
static void threadBindStorageTexture(GfxDevice* device, int binding, GfxTexture* texture) {
	struct Record* const r = put(DEV(device), OP_BIND_STORAGE_TEXTURE, 0);
	if (r) {
		r->a = texture;
		r->n = (size_t) binding;
	}
}
static void threadDraw(GfxDevice* device, int vertices, int first) {
	putInts(device, OP_DRAW, vertices, first, 0, 0);
	tell(DEV(device), false);
}
static void threadDrawIndexed(GfxDevice* device, int indices, int first, int vertexOffset) {
	putInts(device, OP_DRAW_INDEXED, indices, first, vertexOffset, 0);
	tell(DEV(device), false);
}
static void threadDispatch(GfxDevice* device, int x, int y, int z) {
	putInts(device, OP_DISPATCH, x, y, z, 0);
	tell(DEV(device), false);
}

static GfxReadback* threadCreateReadback(GfxDevice* device, size_t size) {
	struct Box* const b = calloc(1, sizeof(*b));
	struct Record* const r = b ? put(DEV(device), OP_CREATE_READBACK, 0) : NULL;
	if (!r) {
		free(b);
		return NULL;
	}
	r->a = b;
	r->n = size;
	return (GfxReadback*) b;
}
static void threadDestroyReadback(GfxDevice* device, GfxReadback* readback) {
	if (readback) {
		put2(DEV(device), OP_DESTROY_READBACK, readback, NULL);
	}
}
static void threadReadTexture(GfxDevice* device, GfxReadback* readback, GfxTexture* texture, int x, int y, int width, int height) {
	struct Record* const r = put(DEV(device), OP_READ_TEXTURE, 0);
	if (r) {
		r->a = readback;
		r->b = texture;
		r->i[0] = x, r->i[1] = y, r->i[2] = width, r->i[3] = height;
		tell(DEV(device), true);
	}
}
static void threadReadBuffer(GfxDevice* device, GfxReadback* readback, GfxRef ref, size_t size) {
	struct Record* const r = put(DEV(device), OP_READ_BUFFER, 0);
	if (r) {
		r->a = readback;
		r->refs[0] = ref;
		r->n = size;
		tell(DEV(device), true);
	}
}
static void onReadbackWait(GfxDevice* real, void* arg) {
	struct Asked* const q = arg;
	void* const b = ((struct Box*) q->a)->real;
	q->c = b ? gfxReadbackWait(real, b) : NULL;
}
static const void* threadReadbackWait(GfxDevice* device, GfxReadback* readback) {
	struct Asked q = { .a = readback };
	gfxThreadRun(device, onReadbackWait, &q);
	return q.c;
}

static GfxTimer* threadCreateTimer(GfxDevice* device) {
	struct Box* const t = calloc(1, sizeof(*t));
	if (t) {
		put2(DEV(device), OP_CREATE_TIMER, t, NULL);
	}
	return (GfxTimer*) t;
}
static void threadDestroyTimer(GfxDevice* device, GfxTimer* timer) {
	if (timer) {
		put2(DEV(device), OP_DESTROY_TIMER, timer, NULL);
	}
}
static void threadTimerStart(GfxDevice* device, GfxTimer* timer) { put2(DEV(device), OP_TIMER_START, timer, NULL); }
static void threadTimerStop(GfxDevice* device, GfxTimer* timer) { put2(DEV(device), OP_TIMER_STOP, timer, NULL); }
static void onTimerTake(GfxDevice* real, void* arg) {
	struct Asked* const q = arg;
	void* const t = ((struct Box*) q->a)->real;
	q->yes = t && gfxTimerTake(real, t, q->b);
}
static bool threadTimerTake(GfxDevice* device, GfxTimer* timer, uint64_t* nanoseconds) {
	struct Asked q = { .a = timer, .b = nanoseconds };
	gfxThreadRun(device, onTimerTake, &q);
	return q.yes;
}

static void threadFlush(GfxDevice* device) {
	struct Dev* const d = DEV(device);
	if (put(d, OP_FLUSH, 0)) {
		d->flushes++;
		// The places can be used again right away: the thread comes to all that use the old ones first
		d->place = 0;
		waitFor(d, &d->flushed, d->flushes - 1);
	}
}
static void onFinish(GfxDevice* real, void* arg) { gfxFinish(real); }
static void threadFinish(GfxDevice* device) {
	gfxThreadRun(device, onFinish, NULL);
	DEV(device)->place = 0;
}

// ---- The thread's side

static GfxRef refOf(GfxRef ref) {
	const struct Buffer* const b = (const struct Buffer*) ref.buffer;
	return b ? (GfxRef) { b->real, b->offset + ref.offset } : ref;
}
static void* realOf(void* box) { return box ? *(void**) box : NULL; }

// The pass with the real targets in it, or false when one isn't there
static bool passOf(struct GfxPass* pass) {
	bool all = true;
	for (int i = 0; i <= GFX_TARGETS_MAX; ++i) {
		struct GfxTarget* const t = i < GFX_TARGETS_MAX ? &pass->colors[i] : &pass->depth;
		if (t->texture && !(t->texture = realOf(t->texture))) {
			all = false;
		}
	}
	for (int i = 0; i < GFX_TARGETS_MAX; ++i) {
		if (pass->resolves[i] && !(pass->resolves[i] = realOf(pass->resolves[i]))) {
			all = false;
		}
	}
	return all;
}

static void countUp(struct Dev* d, _Atomic(uint32_t)* count) {
	if (d->real->lost) {
		atomic_store(&d->lost, true);
	}
	atomic_fetch_add(count, 1);
	if (atomic_load(&d->waited)) {
		pthread_mutex_lock(&d->mutex);
		pthread_cond_signal(&d->done);
		pthread_mutex_unlock(&d->mutex);
	}
}

static void play(struct Dev* d, struct Record* r) {
	GfxDevice* const g = d->real;
	void* const data = r + 1;
	void* const a = r->a;
	switch ((enum Op) r->op) {
	case OP_RUN: r->what(g, a); countUp(d, &d->ran); return;
	case OP_POST: r->what(g, data); return;
	case OP_FLUSH: gfxFlush(g); countUp(d, &d->flushed); return;
	case OP_CREATE_BUFFER: ((struct Buffer*) a)->real = gfxCreateBuffer(g, &r->buffer); return;
	case OP_DESTROY_BUFFER: gfxDestroyBuffer(g, realOf(a)); free(a); return;
	case OP_UPDATE_BUFFER:
		if (realOf(a)) {
			gfxUpdateBuffer(g, realOf(a), r->n, data, r->m);
		}
		return;
	case OP_STREAM: {
		GfxRef ref = { 0 };
		void* const to = gfxStream(g, r->n, r->m, &ref);
		if (to) {
			memcpy(to, data, r->n);
		}
		*(struct Buffer*) a = (struct Buffer) { to ? ref.buffer : NULL, ref.offset };
		return;
	}
	case OP_COPY_BUFFER: {
		GfxRef const to = refOf(r->refs[0]), from = refOf(r->refs[1]);
		if (to.buffer && from.buffer) {
			gfxCopyBuffer(g, to, from, r->n);
		}
		return;
	}
	case OP_CREATE_TEXTURE: ((struct Texture*) a)->real = gfxCreateTexture(g, &r->texture); return;
	case OP_DESTROY_TEXTURE:
		if (realOf(a)) {
			gfxDestroyTexture(g, realOf(a));
		}
		free(a);
		return;
	case OP_UPLOAD:
		if (realOf(a)) {
			gfxUploadTexture(g, realOf(a), r->i[0], r->i[1], r->i[2], r->i[3], data, 0);
		}
		return;
	case OP_COPY:
		if (realOf(a) && realOf(r->b)) {
			gfxCopyTexture(g, realOf(a), r->i[0], r->i[1], realOf(r->b), r->i[2], r->i[3], r->i[4], r->i[5]);
		}
		return;
	case OP_BLIT:
		if (realOf(a) && realOf(r->b)) {
			gfxBlitTexture(g, realOf(a), r->i, realOf(r->b), r->i + 4, (enum GfxFilter) r->i[8]);
		}
		return;
	case OP_RESOLVE:
		if (realOf(a) && realOf(r->b)) {
			gfxResolveTexture(g, realOf(a), realOf(r->b), r->i[0], r->i[1], r->i[2], r->i[3]);
		}
		return;
	case OP_CLEAR_TEXTURE:
		if (realOf(a)) {
			gfxClearTexture(g, realOf(a), r->f);
		}
		return;
	case OP_DESTROY_PROGRAM: gfxDestroyProgram(g, realOf(a)); free(a); return;
	case OP_PREPARE: {
		struct GfxState state;
		struct GfxLayout layout;
		memcpy(&state, data, sizeof(state));
		memcpy(&layout, (const uint8_t*) data + sizeof(state), sizeof(layout));
		gfxPrepare(g, realOf(a), r->m ? &state : NULL, r->n ? &layout : NULL);
		return;
	}
	case OP_CREATE_READBACK: ((struct Box*) a)->real = gfxCreateReadback(g, r->n); return;
	case OP_DESTROY_READBACK:
		if (realOf(a)) {
			gfxDestroyReadback(g, realOf(a));
		}
		free(a);
		return;
	case OP_READ_TEXTURE:
		if (realOf(a) && realOf(r->b)) {
			gfxReadTexture(g, realOf(a), realOf(r->b), r->i[0], r->i[1], r->i[2], r->i[3]);
		}
		return;
	case OP_READ_BUFFER:
		if (realOf(a) && refOf(r->refs[0]).buffer) {
			gfxReadBuffer(g, realOf(a), refOf(r->refs[0]), r->n);
		}
		return;
	case OP_CREATE_TIMER: ((struct Box*) a)->real = gfxCreateTimer(g); return;
	case OP_DESTROY_TIMER:
		if (realOf(a)) {
			gfxDestroyTimer(g, realOf(a));
		}
		free(a);
		return;
	case OP_TIMER_START:
		if (realOf(a)) {
			gfxTimerStart(g, realOf(a));
		}
		return;
	case OP_TIMER_STOP:
		if (realOf(a)) {
			gfxTimerStop(g, realOf(a));
		}
		return;
	case OP_BEGIN_PASS: {
		struct GfxPass pass;
		memcpy(&pass, data, sizeof(pass));
		d->noPass = !passOf(&pass);
		if (!d->noPass) {
			gfxBeginPass(g, &pass);
		}
		return;
	}
	case OP_END_PASS:
		if (!d->noPass) {
			gfxEndPass(g);
		}
		d->noPass = false;
		return;
	default:
		break;
	}
	if (d->noPass) {
		return;
	}
	switch ((enum Op) r->op) {
	case OP_VIEWPORT: gfxViewport(g, r->f[0], r->f[1], r->f[2], r->f[3]); break;
	case OP_SCISSOR: gfxScissor(g, r->i[0], r->i[1], r->i[2], r->i[3]); break;
	case OP_BLEND_COLOR: gfxBlendColor(g, r->f); break;
	case OP_STENCIL_REFERENCE: gfxStencilReference(g, r->i[0]); break;
	case OP_DEPTH_BIAS: gfxDepthBias(g, r->f[0], r->f[1]); break;
	case OP_CLEAR_RECT: gfxClearRect(g, r->clear.target, r->clear.x, r->clear.y, r->clear.width, r->clear.height, r->clear.value); break;
	case OP_USE: gfxUse(g, realOf(a), r->m ? data : NULL); break;
	case OP_CONSTANTS: gfxConstants(g, data, (int) r->n); break;
	case OP_BIND_BUFFER: gfxBindBuffer(g, (int) r->n, refOf(r->refs[0]), r->m); break;
	case OP_BIND_TEXTURE: gfxBindTexture(g, (int) r->n, realOf(a), r->sampler); break;
	case OP_BIND_STORAGE_TEXTURE: gfxBindStorageTexture(g, (int) r->n, realOf(a)); break;
	case OP_BIND_VERTICES: gfxBindVertices(g, refOf(r->refs[0])); break;
	case OP_BIND_INDICES: gfxBindIndices(g, refOf(r->refs[0]), r->n != 0); break;
	case OP_DRAW: gfxDraw(g, r->i[0], r->i[1]); break;
	case OP_DRAW_INDEXED: gfxDrawIndexed(g, r->i[0], r->i[1], r->i[2]); break;
	case OP_DISPATCH: gfxDispatch(g, r->i[0], r->i[1], r->i[2]); break;
	default: break;
	}
}

static void blockGiveBack(struct Dev* d, struct Block* b) {
	if (b->size > BLOCK) {
		free(b);
		return;
	}
	struct Block* top = atomic_load(&d->pile);
	do {
		atomic_store(&b->below, top);
	} while (!atomic_compare_exchange_weak(&d->pile, &top, b));
}

static void* threadMain(void* arg) {
	struct Dev* const d = arg;
	char error[sizeof(d->base.error)] = "";
	d->real = d->options.make(d->options.user, error, sizeof(error));
	if (d->real) {
		d->base.caps = d->real->caps;
	} else {
		memcpy(d->base.error, error, sizeof(error));
	}
	atomic_fetch_add(&d->ran, 1);
	pthread_mutex_lock(&d->mutex);
	pthread_cond_signal(&d->done);
	pthread_mutex_unlock(&d->mutex);
	for (bool quit = !d->real; !quit;) {
		size_t filled = atomic_load_explicit(&d->reading->filled, memory_order_acquire);
		for (int i = 0; i < 50 && filled == d->readAt; ++i) {
			sched_yield();
			filled = atomic_load_explicit(&d->reading->filled, memory_order_acquire);
		}
		if (filled == d->readAt) {
			pthread_mutex_lock(&d->mutex);
			atomic_store(&d->asleep, true);
			while ((filled = atomic_load(&d->reading->filled)) == d->readAt) {
				pthread_cond_wait(&d->wake, &d->mutex);
			}
			atomic_store(&d->asleep, false);
			pthread_mutex_unlock(&d->mutex);
		}
		while (d->readAt < filled) {
			struct Record* const r = (struct Record*) (d->reading->bytes + d->readAt);
			d->readAt += r->size;
			if (r->op == OP_NEXT) {
				struct Block* const was = d->reading;
				d->reading = r->a;
				d->readAt = 0;
				blockGiveBack(d, was);
				break;
			}
			if (r->op == OP_QUIT) {
				quit = true;
				break;
			}
			play(d, r);
		}
	}
	if (d->real) {
		d->options.drop(d->options.user, d->real);
	}
	return NULL;
}

// ---- Making it

static void devFree(struct Dev* d) {
	for (struct Block* b = atomic_load(&d->pile); b;) {
		struct Block* const below = atomic_load(&b->below);
		free(b);
		b = below;
	}
	free(d->block);
	for (uint32_t i = 0; i < d->placeBlocks; ++i) {
		free(d->places[i]);
	}
	free(d->places);
	pthread_cond_destroy(&d->wake);
	pthread_cond_destroy(&d->done);
	pthread_mutex_destroy(&d->mutex);
	gfxCallTimes(&d->base, false);
	free(d);
}
static void threadDestroy(GfxDevice* device) {
	struct Dev* const d = DEV(device);
	if (!put(d, OP_QUIT, 0)) {
		return;   // (without memory for that, it stays)
	}
	tell(d, true);
	pthread_join(d->thread, NULL);
	devFree(d);
}

#define GFX_R(ret, name, params, args) .name = thread##name,
#define GFX_V(name, params, args) .name = thread##name,
static const struct GfxBackend threadBackend = { .Destroy = threadDestroy, GFX_CALLS(GFX_R, GFX_V) };
#undef GFX_R
#undef GFX_V

GfxDevice* gfxThreadCreate(const struct GfxThreadOptions* options, char* error, size_t errorSize) {
	struct Dev* const d = calloc(1, sizeof(*d));
	if (!d) {
		snprintf(error, errorSize, "out of memory");
		return NULL;
	}
	d->base.backend = &threadBackend;
	d->options = *options;
	pthread_mutex_init(&d->mutex, NULL);
	pthread_cond_init(&d->wake, NULL);
	pthread_cond_init(&d->done, NULL);
	d->block = d->untold = d->reading = blockTake(d, 0);
	if (!d->block || pthread_create(&d->thread, NULL, threadMain, d)) {
		snprintf(error, errorSize, "no thread for the GPU");
		devFree(d);
		return NULL;
	}
	waitFor(d, &d->ran, ++d->runs);
	if (!d->real) {
		pthread_join(d->thread, NULL);
		snprintf(error, errorSize, "%s", d->base.error);
		devFree(d);
		return NULL;
	}
	d->base.log = d->real->log;
	d->base.user = d->real->user;
	return &d->base;
}
