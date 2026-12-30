/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// Buffers, streams, textures, copies and readbacks on GL, and the turns that streams cycle through.

#include "gl.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

// ---- Formats

struct GglFormat gglFormat(enum GfxFormat format) {
	switch (format) {
	case GFX_FORMAT_RGBA8:
	case GFX_FORMAT_BGRA8:
		return (struct GglFormat) { GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, false };
	case GFX_FORMAT_RGB565:
		return (struct GglFormat) { GL_RGB565, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, false };
	case GFX_FORMAT_R8:
		return (struct GglFormat) { GL_R8, GL_RED, GL_UNSIGNED_BYTE, false };
	case GFX_FORMAT_R16UI:
		return (struct GglFormat) { GL_R16UI, GL_RED_INTEGER, GL_UNSIGNED_SHORT, true };
	case GFX_FORMAT_R32UI:
		return (struct GglFormat) { GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT, true };
	case GFX_FORMAT_RG32UI:
		return (struct GglFormat) { GL_RG32UI, GL_RG_INTEGER, GL_UNSIGNED_INT, true };
	case GFX_FORMAT_RGBA32UI:
		return (struct GglFormat) { GL_RGBA32UI, GL_RGBA_INTEGER, GL_UNSIGNED_INT, true };
	case GFX_FORMAT_R32F:
		return (struct GglFormat) { GL_R32F, GL_RED, GL_FLOAT, false };
	case GFX_FORMAT_RGBA16F:
		return (struct GglFormat) { GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, false };
	case GFX_FORMAT_DEPTH:
		return (struct GglFormat) { GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT, false };
	case GFX_FORMAT_DEPTH_STENCIL:
		return (struct GglFormat) { GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, false };
	case GFX_FORMAT_DEPTH32F_STENCIL:
		return (struct GglFormat) { GL_DEPTH32F_STENCIL8, GL_DEPTH_STENCIL, GL_FLOAT_32_UNSIGNED_INT_24_8_REV, false };
	default:
		return (struct GglFormat) { 0, 0, 0, false };
	}
}

// Whether GLES 3.0 can draw into the format. Desktop GL can draw into all of them.
static bool renderable(struct GglDev* d, enum GfxFormat format) {
	return !d->es || (format != GFX_FORMAT_R32F && format != GFX_FORMAT_RGBA16F) || gglHas(d, "GL_EXT_color_buffer_float");
}

// ---- Turns and streams

// Anything in a stream may be bound as a uniform or storage buffer, and GL places those at its own
// alignment steps (powers of two).
static size_t streamStep(const struct GglDev* d, size_t align) {
	size_t const step = (size_t) (d->uniformAlign > d->storageAlign ? d->uniformAlign : d->storageAlign);
	return align > step ? align : step;
}

// Sends the turn's streams to GL, up to what the CPU has written, before the commands that read them.
// Where the driver can't map a block persistently, each send's bytes go to a GL buffer of their own,
// with the storage given along with them (glBufferData), so a buffer a draw has read is never written
// again in the turn. Writing a buffer while a draw may still read it is expensive for drivers. A tiler
// only reads a pass's draws once the pass ends, so appending to a block the turn's draws have read
// always hits this. Mali's GLES driver copied the whole block every time, mapped unsynchronized or not,
// which made draws very slow, and freedreno ended its batch. A turn's buffers get storage again once its
// fence shows the GPU is done with them.
void gglSync(struct GglDev* d) {
	struct GglTurn* t = &d->turns[d->turn];
	for (int i = 0; i <= t->current && i < t->blockCount; ++i) {
		struct GglBuf* b = t->blocks[i];
		// A persistently mapped, coherent block already has what the CPU wrote.
		if (b->used <= b->sent || b->persistent) {
			continue;
		}
		if (b->segmentCount == b->segmentRoom) {
			int const room = b->segmentRoom ? 2 * b->segmentRoom : 16;
			struct GglSegment* more = realloc(b->segments, (size_t) room * sizeof *more);
			if (!more) {
				gfxFail(&d->base, "out of memory");
				return;
			}
			memset(more + b->segmentRoom, 0, (size_t) (room - b->segmentRoom) * sizeof *more);
			b->segments = more, b->segmentRoom = room;
		}
		struct GglSegment* s = &b->segments[b->segmentCount++];
		if (!s->name) {
			d->gl.GenBuffers(1, &s->name);
		}
		// Start from the alignment step at or before sent, so offsets in the new buffer keep the steps GL
		// binds uniform and storage buffers at, which gglStream kept from the block's start. The bytes before
		// sent have already gone and haven't changed.
		size_t const step = streamStep(d, 256);
		size_t const start = b->sent / step * step;
		d->gl.BindBuffer(GL_COPY_WRITE_BUFFER, s->name);
		d->gl.BufferData(GL_COPY_WRITE_BUFFER, (GLsizeiptr) (b->used - start), b->bytes + start, GL_STREAM_DRAW);
		s->start = start, s->end = b->used;
		b->sent = b->used;
	}
}

GLuint gglBufferAt(const struct GglBuf* b, size_t offset, GLintptr* at) {
	// Check the newest send first, since that's what draws are bound to now.
	for (int i = b->segmentCount; i-- > 0;) {
		if (offset >= b->segments[i].start && offset < b->segments[i].end) {
			*at = (GLintptr) (offset - b->segments[i].start);
			return b->segments[i].name;
		}
	}
	*at = (GLintptr) offset;
	return b->name;
}

// Makes a stream block. Where the driver has buffer storage, it's mapped persistently and coherently, so
// the CPU writes where the GPU reads and nothing is sent before a draw. A turn's blocks are only written
// again once its fence shows the GPU is done with them. Otherwise the block is the CPU's own memory, sent
// as draws need it.
static struct GglBuf* streamBlock(struct GglDev* d, size_t size) {
	struct GglBuf* b = calloc(1, sizeof *b);
	if (!b) {
		return NULL;
	}
	b->size = size, b->stream = true, b->usage = GFX_BUFFER_VERTEX | GFX_BUFFER_INDEX | GFX_BUFFER_UNIFORM | GFX_BUFFER_STORAGE;
	d->gl.GenBuffers(1, &b->name);
	d->gl.BindBuffer(GL_COPY_WRITE_BUFFER, b->name);
	if (d->bufferStorage) {
		GLbitfield const flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
		d->gl.BufferStorage(GL_COPY_WRITE_BUFFER, (GLsizeiptr) size, NULL, flags);
		b->bytes = d->gl.MapBufferRange(GL_COPY_WRITE_BUFFER, 0, (GLsizeiptr) size, flags);
		b->persistent = b->bytes != NULL;
		if (!b->persistent) {
			// Its storage can't be given again, so use a new buffer for the CPU's bytes.
			d->gl.DeleteBuffers(1, &b->name);
			d->gl.GenBuffers(1, &b->name);
			d->gl.BindBuffer(GL_COPY_WRITE_BUFFER, b->name);
		}
	}
	// Otherwise the CPU keeps the bytes, and gglSync sends them in buffers of their own.
	if (!b->persistent && !(b->bytes = malloc(size))) {
		d->gl.DeleteBuffers(1, &b->name);
		free(b);
		return NULL;
	}
	d->used += size;
	return b;
}

static void blockFree(struct GglDev* d, struct GglBuf* b) {
	gglRefsForget(d, b);
	gglBindingsForgetBuffer(d, b->name);
	if (b->persistent) {
		d->gl.BindBuffer(GL_COPY_WRITE_BUFFER, b->name);
		d->gl.UnmapBuffer(GL_COPY_WRITE_BUFFER);
	} else {
		free(b->bytes);
	}
	for (int i = 0; i < b->segmentRoom; ++i) {
		if (b->segments[i].name) {
			gglBindingsForgetBuffer(d, b->segments[i].name);
			d->gl.DeleteBuffers(1, &b->segments[i].name);
		}
	}
	free(b->segments);
	d->gl.DeleteBuffers(1, &b->name);
	d->used -= b->size;
	free(b);
}

void* gglStream(GfxDevice* device, size_t size, size_t align, GfxRef* ref) {
	struct GglDev* d = GGL(device);
	struct GglTurn* t = &d->turns[d->turn];
	size_t const step = streamStep(d, align);
	struct GglBuf* b = t->current < t->blockCount ? t->blocks[t->current] : NULL;
	size_t offset = b ? (b->used + step - 1) / step * step : 0;
	if (!b || offset + size > b->size) {
		// Use the turn's next block that's large enough, or make a new one as large as the request needs.
		int next = b ? t->current + 1 : 0;
		while (next < t->blockCount && t->blocks[next]->size < size) {
			++next;
		}
		if (next == t->blockCount) {
			size_t want = GGL_STREAM_MIN;
			while (want < size) {
				want *= 2;
			}
			struct GglBuf** more = realloc(t->blocks, (size_t) (t->blockCount + 1) * sizeof *more);
			struct GglBuf* block = more ? streamBlock(d, want) : NULL;
			if (more) {
				t->blocks = more;
			}
			if (!block) {
				gfxFail(device, "no memory for %zu bytes of a stream", size);
				return NULL;
			}
			t->blocks[t->blockCount++] = block;
		}
		// A block skipped for being too small stays empty this turn.
		t->current = next;
		b = t->blocks[next];
		b->used = b->sent = 0;
		offset = 0;
	}
	b->used = offset + size;
	*ref = (GfxRef) { (GfxBuffer*) b, offset };
	return b->bytes + offset;
}

static uint64_t nowNs(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t) t.tv_sec * 1000000000u + (uint64_t) t.tv_nsec;
}

// Waits for a fence. freedreno with its threaded context makes a fence it sends only with a later submit,
// and its ClientWaitSync with the flush bit didn't always send it: the wait never ended. A glFlush does
// send it, so one comes before the wait when the fence isn't done yet (where ClientWaitSync would flush
// anyway, so it costs no submit of its own), and again after each step the wait lasts. It gives
// up after that many steps, where an endless wait would freeze the game.
static GLenum fenceState(struct GglDev* d, GLsync fence, int steps) {
	GLenum state = d->gl.ClientWaitSync(fence, 0, 0);
	if (state != GL_TIMEOUT_EXPIRED) {
		return state;
	}
	d->gl.Flush();
	// Both the steps and the clock, which stands still while a machine sleeps: a wait cut short by sleep, or by
	// a driver that comes back early, isn't one the GPU didn't answer.
	uint64_t const until = nowNs() + (uint64_t) steps * GGL_FENCE_STEP_MS * 1000000u;
	for (int i = 0; state == GL_TIMEOUT_EXPIRED && (i < steps || nowNs() < until); ++i) {
		state = d->gl.ClientWaitSync(fence, GL_SYNC_FLUSH_COMMANDS_BIT, GGL_FENCE_STEP_MS * 1000000ull);
		if (state == GL_TIMEOUT_EXPIRED) {
			d->gl.Flush();
		}
	}
	return state;
}

// The same, and what comes of it. A fence that fails or never comes isn't proof on its own (it may be one of
// a context since replaced), so a new one is asked: GL finishes work in order, and if that one comes, all
// before it is done. The GPU is lost when that one doesn't come either, or when the context says a reset took
// it (which only one made to be told of resets does). It isn't waited for again then.
static bool fenceWait(struct GglDev* d, GLsync fence) {
	if (d->base.lost) {
		return false;
	}
	GLenum state = fenceState(d, fence, GGL_FENCE_STEPS);
	GLenum const reset = d->gl.GetGraphicsResetStatus ? d->gl.GetGraphicsResetStatus() : GL_NO_ERROR;
	if (reset == GL_NO_ERROR && (state == GL_TIMEOUT_EXPIRED || state == GL_WAIT_FAILED)) {
		// (the failed wait's own error)
		d->gl.GetError();
		GLsync const again = d->gl.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
		state = again ? fenceState(d, again, GGL_FENCE_RETRY_STEPS) : GL_WAIT_FAILED;
		if (again) {
			d->gl.DeleteSync(again);
		}
	}
	bool const done = state != GL_TIMEOUT_EXPIRED && state != GL_WAIT_FAILED;
	if (!done || reset != GL_NO_ERROR || gfxLoseNow(&d->base)) {
		gfxLose(&d->base, reset != GL_NO_ERROR ? "the GPU was reset" : "the GPU never finished its work", (int) (reset ? reset : state));
		return false;
	}
	return true;
}

// Moves on to the next turn. Once that turn's last use is done, its streams are written from the start
// again, or after enough quiet turns they're freed, to be made again as large as they're needed. While not
// running ahead it also waits for the turn after, as with one turn fewer, and times the waits.
static void turnNext(struct GglDev* d) {
	struct GglTurn* t = &d->turns[d->turn];
	size_t used = 0, room = 0;
	for (int i = 0; i < t->blockCount; ++i) {
		used += t->blocks[i]->used, room += t->blocks[i]->size;
	}
	t->quiet = room > GGL_STREAM_MIN && used < room / 4 ? t->quiet + 1 : 0;
	if (t->fence) {
		d->gl.DeleteSync(t->fence);
	}
	t->fence = d->gl.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
	d->turn = (d->turn + 1) % GGL_TURNS;
	t = &d->turns[d->turn];
	uint64_t const start = d->ahead ? 0 : nowNs();
	if (t->fence) {
		fenceWait(d, t->fence);
		d->gl.DeleteSync(t->fence);
		t->fence = NULL;
	}
	if (!d->ahead) {
		struct GglTurn* after = &d->turns[(d->turn + 1) % GGL_TURNS];
		if (after->fence) {
			fenceWait(d, after->fence);
		}
		d->waited += nowNs() - start;
	}
	if (t->quiet >= GGL_STREAM_QUIET) {
		for (int i = 0; i < t->blockCount; ++i) {
			blockFree(d, t->blocks[i]);
		}
		t->blockCount = 0;
		t->quiet = 0;
	}
	for (int i = 0; i < t->blockCount; ++i) {
		t->blocks[i]->used = t->blocks[i]->sent = 0;
		t->blocks[i]->segmentCount = 0;
	}
	t->current = 0;
	d->pushSent = false;
}

void gglTurnsFree(struct GglDev* d) {
	for (int i = 0; i < GGL_TURNS; ++i) {
		struct GglTurn* t = &d->turns[i];
		if (t->fence) {
			d->gl.DeleteSync(t->fence);
		}
		for (int b = 0; b < t->blockCount; ++b) {
			blockFree(d, t->blocks[b]);
		}
		free(t->blocks);
		memset(t, 0, sizeof *t);
	}
}

void gglFlush(GfxDevice* device) {
	struct GglDev* d = GGL(device);
	gglSync(d);
	if (gfxLoseNow(device)) {
		gfxLose(device, "the GPU took no more work", 0);
	}
	turnNext(d);
	gglRenew(d);
	// freedreno holds a small flush back to send it with later ones, which then finish together, so the CPU
	// and the GPU take turns: half the speed or less. A flush that a native fence waits on is sent at once.
	enum { EGL_SYNC_NATIVE_FENCE_ANDROID = 0x3144 };
	void* const fence = d->fences.display ? d->fences.create(d->fences.display, EGL_SYNC_NATIVE_FENCE_ANDROID, NULL) : NULL;
	d->gl.Flush();
	if (fence) {
		d->fences.destroy(d->fences.display, fence);
	}
	++d->flushes;
	// Running a turn ahead pays when the CPU would wait for the GPU, and costs when it wouldn't: the GPU,
	// less busy, may clock down (freedreno's simple_ondemand), and each flush is a submit of its own.
	++d->modeFlushes;
	if (d->ahead) {
		// A driver may hold flushed commands until more come (freedreno does), and a turn's fence is then
		// only sent with the next frame's: waiting for the turn before then waits for the newest, and the
		// CPU and GPU take turns. A wait that ends at once sends them.
		struct GglTurn* last = &d->turns[(d->turn + GGL_TURNS - 1) % GGL_TURNS];
		if (last->fence) {
			d->gl.ClientWaitSync(last->fence, GL_SYNC_FLUSH_COMMANDS_BIT, 0);
		}
		if (d->modeFlushes >= GGL_AHEAD_FLUSHES) {
			d->ahead = false;
			d->modeFlushes = 0;
			d->lookStart = nowNs();
			d->waited = 0;
		}
	} else if (!d->lookStart) {
		d->lookStart = nowNs();
		d->waited = 0;
		d->modeFlushes = 0;
	} else if (d->modeFlushes >= GGL_PROBE_FLUSHES) {
		uint64_t const now = nowNs();
		d->ahead = d->waited * 100 >= (now - d->lookStart) * GGL_WAITING_PERCENT;
		d->modeFlushes = 0;
		d->lookStart = d->ahead ? 0 : now;
		d->waited = 0;
	}
}

void gglFinish(GfxDevice* device) {
	struct GglDev* d = GGL(device);
	gglFlush(device);
	// (a lost GPU may never finish)
	if (!d->base.lost) {
		d->gl.Finish();
	}
}

// ---- Buffers

GfxBuffer* gglCreateBuffer(GfxDevice* device, const struct GfxBufferInfo* info) {
	struct GglDev* d = GGL(device);
	struct GglBuf* b = calloc(1, sizeof *b);
	if (!b || !info->size) {
		free(b);
		gfxFail(device, info->size ? "out of memory" : "a buffer of no bytes");
		return NULL;
	}
	b->size = info->size, b->usage = info->usage, b->memory = info->memory;
	d->gl.GenBuffers(1, &b->name);
	d->gl.BindBuffer(GL_COPY_WRITE_BUFFER, b->name);
	if (info->memory == GFX_MEMORY_SHARED && d->bufferStorage) {
		GLbitfield const flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
		d->gl.BufferStorage(GL_COPY_WRITE_BUFFER, (GLsizeiptr) b->size, NULL, flags | GL_DYNAMIC_STORAGE_BIT);
		b->mapped = d->gl.MapBufferRange(GL_COPY_WRITE_BUFFER, 0, (GLsizeiptr) b->size, flags);
		b->persistent = b->mapped != NULL;
	}
	if (!b->persistent) {
		d->gl.BufferData(GL_COPY_WRITE_BUFFER, (GLsizeiptr) b->size, NULL, GL_DYNAMIC_DRAW);
		// Without persistent mapping, a shared buffer's memory is the CPU's, sent before each use.
		if (info->memory == GFX_MEMORY_SHARED && !(b->mapped = calloc(1, b->size))) {
			d->gl.DeleteBuffers(1, &b->name);
			free(b);
			gfxFail(device, "out of memory");
			return NULL;
		}
	}
	d->used += b->size;
	GGL_LINK(d->buffers, b);
	return (GfxBuffer*) b;
}

void gglBufferFree(struct GglDev* d, struct GglBuf* b) {
	if (b->persistent) {
		d->gl.BindBuffer(GL_COPY_WRITE_BUFFER, b->name);
		d->gl.UnmapBuffer(GL_COPY_WRITE_BUFFER);
	} else {
		free(b->mapped);
	}
	gglRefsForget(d, b);
	gglBindingsForgetBuffer(d, b->name);
	d->gl.DeleteBuffers(1, &b->name);
	d->used -= b->size;
	GGL_UNLINK(d->buffers, b);
	free(b);
}

void gglDestroyBuffer(GfxDevice* device, GfxBuffer* buffer) {
	struct GglBuf* b = GGL_BUF(buffer);
	if (b) {
		gglBufferFree(GGL(device), b);
	}
}

void* gglMapBuffer(GfxDevice* device, GfxBuffer* buffer) {
	struct GglBuf* b = GGL_BUF(buffer);
	if (!b->mapped) {
		gfxFail(device, "only a shared buffer is mapped");
	}
	return b->mapped;
}

// Sends a shared buffer's memory to GL when it isn't persistently mapped, before a command uses it.
void gglSendShared(struct GglDev* d, struct GglBuf* b) {
	if (b && !b->stream && b->mapped && !b->persistent) {
		d->gl.BindBuffer(GL_COPY_WRITE_BUFFER, b->name);
		d->gl.BufferSubData(GL_COPY_WRITE_BUFFER, 0, (GLsizeiptr) b->size, b->mapped);
	}
}

void gglUpdateBuffer(GfxDevice* device, GfxBuffer* buffer, size_t offset, const void* data, size_t size) {
	struct GglDev* d = GGL(device);
	struct GglBuf* b = GGL_BUF(buffer);
	if (offset + size > b->size) {
		gfxFail(device, "an update past its buffer's end");
		return;
	}
	if (b->mapped) {
		memcpy((uint8_t*) b->mapped + offset, data, size);
		return;
	}
	d->gl.BindBuffer(GL_COPY_WRITE_BUFFER, b->name);
	d->gl.BufferSubData(GL_COPY_WRITE_BUFFER, (GLintptr) offset, (GLsizeiptr) size, data);
}

void gglCopyBuffer(GfxDevice* device, GfxRef to, GfxRef from, size_t size) {
	struct GglDev* d = GGL(device);
	gglSync(d);
	gglSendShared(d, GGL_BUF(from.buffer));
	GLintptr fromAt, toAt;
	d->gl.BindBuffer(GL_COPY_READ_BUFFER, gglBufferAt(GGL_BUF(from.buffer), from.offset, &fromAt));
	d->gl.BindBuffer(GL_COPY_WRITE_BUFFER, gglBufferAt(GGL_BUF(to.buffer), to.offset, &toAt));
	d->gl.CopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, fromAt, toAt, (GLsizeiptr) size);
}

// ---- Textures

static GLenum attachmentOf(enum GfxFormat format) {
	return gfxFormatHasStencil(format) ? GL_DEPTH_STENCIL_ATTACHMENT : format == GFX_FORMAT_DEPTH ? GL_DEPTH_ATTACHMENT : GL_COLOR_ATTACHMENT0;
}

// Returns a framebuffer with only this texture attached, bound for reading. It's made the first time.
// A texture that's a whole given framebuffer uses that framebuffer itself.
GLuint gglTextureFramebuffer(struct GglDev* d, struct GglTex* t) {
	gglZeroed(t);
	if (t->given) {
		d->gl.BindFramebuffer(GL_READ_FRAMEBUFFER, t->name);
		return t->name;
	}
	if (!t->framebuffer) {
		d->gl.GenFramebuffers(1, &t->framebuffer);
		d->gl.BindFramebuffer(GL_READ_FRAMEBUFFER, t->framebuffer);
		if (t->renderbuffer) {
			d->gl.FramebufferRenderbuffer(GL_READ_FRAMEBUFFER, attachmentOf(t->format), GL_RENDERBUFFER, t->renderbuffer);
		} else {
			d->gl.FramebufferTexture2D(GL_READ_FRAMEBUFFER, attachmentOf(t->format), GL_TEXTURE_2D, t->name, 0);
		}
	}
	d->gl.BindFramebuffer(GL_READ_FRAMEBUFFER, t->framebuffer);
	if (!gfxFormatIsDepth(t->format)) {
		d->gl.ReadBuffer(GL_COLOR_ATTACHMENT0);
	}
	return t->framebuffer;
}

// Clears one color attachment, leaving the masks and scissor for the next draw to set.
static void clearColor(struct GglDev* d, GLint drawBuffer, enum GfxFormat format, const float value[4]) {
	d->gl.Disable(GL_SCISSOR_TEST);
	d->gl.ColorMask(1, 1, 1, 1);
	if (gglFormat(format).integer) {
		GLuint const u[4] = { (GLuint) value[0], (GLuint) value[1], (GLuint) value[2], (GLuint) value[3] };
		d->gl.ClearBufferuiv(GL_COLOR, drawBuffer, u);
	} else {
		d->gl.ClearBufferfv(GL_COLOR, drawBuffer, value);
	}
	d->gl.Enable(GL_SCISSOR_TEST);
	d->appliedValid = false;
}

static void clearDepth(struct GglDev* d, enum GfxFormat format, float depth, int stencil) {
	d->gl.Disable(GL_SCISSOR_TEST);
	d->gl.DepthMask(1);
	if (gfxFormatHasStencil(format)) {
		d->gl.StencilMask(0xFF);
		d->gl.ClearBufferfi(GL_DEPTH_STENCIL, 0, depth, stencil);
	} else {
		d->gl.ClearBufferfv(GL_DEPTH, 0, &depth);
	}
	d->gl.Enable(GL_SCISSOR_TEST);
	d->appliedValid = false;
}

// Gives a new texture the contents gfx starts textures with: zeros, or depth 1 and stencil 0.
static void zero(struct GglDev* d, struct GglTex* t) {
	static const float none[4] = { 0, 0, 0, 0 };
	if (t->renderbuffer || renderable(d, t->format)) {
		d->gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, gglTextureFramebuffer(d, t));
		if (gfxFormatIsDepth(t->format)) {
			clearDepth(d, t->format, 1, 0);
		} else {
			clearColor(d, 0, t->format, none);
		}
		gglPassRestore(d);
		return;
	}
	struct GglFormat const f = gglFormat(t->format);
	size_t const row = (size_t) t->width * (size_t) gfxFormatBytes(t->format);
	uint8_t* zeros = calloc(row, 16);
	for (int y = 0; zeros && y < t->height; y += 16) {
		d->gl.TexSubImage2D(GL_TEXTURE_2D, 0, 0, y, t->width, t->height - y < 16 ? t->height - y : 16, f.format, f.type, zeros);
	}
	free(zeros);
}

void gglZeroed(struct GglTex* t) {
	if (t->unzeroed) {
		struct GglDev* d = t->unzeroed;
		t->unzeroed = NULL;
		zero(d, t);
	}
}

GfxTexture* gglCreateTexture(GfxDevice* device, const struct GfxTextureInfo* info) {
	struct GglDev* d = GGL(device);
	struct GglFormat const f = gglFormat(info->format);
	if (!f.internal || info->width < 1 || info->height < 1 || info->width > d->base.caps.maxTextureSize ||
	    info->height > d->base.caps.maxTextureSize) {
		gfxFail(device, "a texture GL can't make (format %d, %dx%d)", (int) info->format, info->width, info->height);
		return NULL;
	}
	if ((info->usage & GFX_TEXTURE_FETCHED) && (!(info->usage & GFX_TEXTURE_TARGET) || gfxFormatIsDepth(info->format) || info->samples > 1)) {
		gfxFail(device, "a fetched texture is a color target of one sample");
		return NULL;
	}
	struct GglTex* t = calloc(1, sizeof *t);
	if (!t) {
		gfxFail(device, "out of memory");
		return NULL;
	}
	t->width = info->width, t->height = info->height, t->format = info->format, t->usage = info->usage;
	t->samples = info->samples > 1 ? (info->samples < d->base.caps.maxSamples ? info->samples : d->base.caps.maxSamples) : 1;
	if (t->samples > 1) {
		d->gl.GenRenderbuffers(1, &t->renderbuffer);
		d->gl.BindRenderbuffer(GL_RENDERBUFFER, t->renderbuffer);
		d->gl.RenderbufferStorageMultisample(GL_RENDERBUFFER, t->samples, f.internal, t->width, t->height);
	} else {
		d->gl.GenTextures(1, &t->name);
		d->gl.BindTexture(GL_TEXTURE_2D, t->name);
		gglTextureBound(d, t->name);
		if (d->gl.TexStorage2D) {
			d->gl.TexStorage2D(GL_TEXTURE_2D, 1, f.internal, t->width, t->height);
		} else {
			d->gl.TexImage2D(GL_TEXTURE_2D, 0, (GLint) f.internal, t->width, t->height, 0, f.format, f.type, NULL);
		}
		d->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
		// A BGRA8 texture that's only sampled keeps its bytes in the order they come, and red and blue are
		// swapped as it's read. That saves a swap on the CPU for every picture, since GLES has no BGRA format
		// to upload it as.
		if (t->format == GFX_FORMAT_BGRA8 && !(t->usage & (GFX_TEXTURE_TARGET | GFX_TEXTURE_STORAGE))) {
			d->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
			d->gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED);
			t->swizzled = true;
		}
	}
	int const bytes = gfxFormatBytes(t->format) ? gfxFormatBytes(t->format) : 4;
	d->used += (size_t) t->width * (size_t) t->height * (size_t) bytes * (size_t) t->samples;
	GGL_LINK(d->textures, t);
	if (t->usage == GFX_TEXTURE_SAMPLED) {
		t->unzeroed = d;
	} else {
		zero(d, t);
	}
	return (GfxTexture*) t;
}

void gglTextureFree(struct GglDev* d, struct GglTex* t) {
	gglFramebuffersForget(d, t);
	for (int i = 0; i < GFX_BINDINGS_MAX; ++i) {
		if (d->slots[i].texture == t) {
			d->slots[i].texture = NULL;
		}
	}
	if (d->screen == t) {
		d->screen = NULL;
	}
	if (t->framebuffer) {
		d->gl.DeleteFramebuffers(1, &t->framebuffer);
	}
	int const bytes = gfxFormatBytes(t->format) ? gfxFormatBytes(t->format) : 4;
	if (t->given) {
		// The context's own framebuffer, so gfx has nothing to delete.
	} else if (t->renderbuffer) {
		if (!t->wrapped) {
			d->gl.DeleteRenderbuffers(1, &t->renderbuffer);
		}
	} else {
		// Forgotten even when wrapped, because GL may give the name to another texture once its owner
		// deletes it.
		gglBindingsForgetTexture(d, t->name);
		if (!t->wrapped) {
			d->gl.DeleteTextures(1, &t->name);
		}
	}
	if (!t->wrapped) {
		d->used -= (size_t) t->width * (size_t) t->height * (size_t) bytes * (size_t) t->samples;
	}
	GGL_UNLINK(d->textures, t);
	free(t);
}

GfxTexture* gfxGlWrap(GfxDevice* device, unsigned texture, int width, int height, enum GfxFormat format) {
	struct GglDev* d = GGL(device);
	struct GglTex* t = calloc(1, sizeof *t);
	if (!t || !texture) {
		free(t);
		gfxFail(device, texture ? "out of memory" : "no texture to wrap");
		return NULL;
	}
	t->name = texture, t->width = width, t->height = height, t->format = format, t->samples = 1;
	t->usage = GFX_TEXTURE_SAMPLED, t->wrapped = true;
	GGL_LINK(d->textures, t);
	return (GfxTexture*) t;
}

GfxTexture* gfxGlWrapTarget(GfxDevice* device, unsigned name, bool renderbuffer, int width, int height, bool bottomFirst) {
	struct GglDev* d = GGL(device);
	struct GglTex* t = calloc(1, sizeof *t);
	if (!t || !name || width < 1 || height < 1) {
		free(t);
		gfxFail(device, !t ? "out of memory" : "no texture or renderbuffer to draw into");
		return NULL;
	}
	if (renderbuffer) {
		t->renderbuffer = name;
	} else {
		t->name = name;
	}
	t->width = width, t->height = height, t->format = GFX_FORMAT_RGBA8, t->samples = 1;
	t->usage = GFX_TEXTURE_TARGET, t->wrapped = true, t->bottomUp = bottomFirst;
	GGL_LINK(d->textures, t);
	return (GfxTexture*) t;
}

unsigned gfxGlTexture(GfxTexture* texture) {
	if (texture) {
		gglZeroed(GGL_TEX(texture));
	}
	return texture ? GGL_TEX(texture)->name : 0;
}

void* gfxGlFence(GfxDevice* device) {
	struct GglDev* d = GGL(device);
	GLsync const fence = d->gl.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
	d->gl.Flush();
	++d->flushes;
	return fence;
}

void gfxGlWait(GfxDevice* device, void* fence) {
	struct GglDev* d = GGL(device);
	if (fence) {
		d->gl.WaitSync((GLsync) fence, 0, GL_TIMEOUT_IGNORED);
		d->gl.DeleteSync((GLsync) fence);
	}
}

void gglDestroyTexture(GfxDevice* device, GfxTexture* texture) {
	struct GglTex* t = GGL_TEX(texture);
	if (t) {
		gglTextureFree(GGL(device), t);
	}
}

// Checks that the texture is a color one that can be uploaded, copied and read, and that the rectangle
// is inside it.
static bool colorRect(GfxDevice* device, struct GglTex* t, int x, int y, int width, int height) {
	if (!gfxFormatBytes(t->format) || t->renderbuffer || (t->usage & GFX_TEXTURE_TRANSIENT)) {
		gfxFail(device, "only a color texture's pixels are uploaded, copied or read (one sample, not transient)");
		return false;
	}
	if (t->bottomUp) {
		gfxFail(device, "a target GL shows bottom row first (gfxGlScreen, gfxGlWrapTarget) is drawn, copied and blitted into, not uploaded or read");
		return false;
	}
	if (x < 0 || y < 0 || width < 1 || height < 1 || x + width > t->width || y + height > t->height) {
		gfxFail(device, "a rectangle outside its texture");
		return false;
	}
	return true;
}

void gglUploadTexture(GfxDevice* device, GfxTexture* texture, int x, int y, int width, int height, const void* pixels, size_t pitch) {
	struct GglDev* d = GGL(device);
	struct GglTex* t = GGL_TEX(texture);
	if (!colorRect(device, t, x, y, width, height)) {
		return;
	}
	if (x == 0 && y == 0 && width == t->width && height == t->height) {
		t->unzeroed = NULL;
	}
	gglZeroed(t);
	struct GglFormat const f = gglFormat(t->format);
	size_t const bytes = (size_t) gfxFormatBytes(t->format), row = (size_t) width * bytes;
	pitch = pitch ? pitch : row;
	// Flush first if unflushed draws sample this texture. freedreno keeps the draws before and after
	// the upload in one batch, so the later draws would read the old contents (gfx-test's
	// testUploadInPass catches it). The Vulkan backend ends the pass here for the same reason.
	if (t->sampled == d->flushes + 1) {
		d->gl.Flush();
		++d->flushes;
	}
	d->gl.BindTexture(GL_TEXTURE_2D, t->name);
	gglTextureBound(d, t->name);
	if (t->format == GFX_FORMAT_BGRA8 && !t->swizzled) {
		// Swap red and blue a row at a time. This is a target's texture, which is drawn into as RGBA.
		uint8_t* swapped = malloc(row);
		for (int r = 0; swapped && r < height; ++r) {
			const uint8_t* in = (const uint8_t*) pixels + (size_t) r * pitch;
			for (size_t i = 0; i < row; i += 4) {
				swapped[i] = in[i + 2], swapped[i + 1] = in[i + 1], swapped[i + 2] = in[i], swapped[i + 3] = in[i + 3];
			}
			d->gl.TexSubImage2D(GL_TEXTURE_2D, 0, x, y + r, width, 1, f.format, f.type, swapped);
		}
		free(swapped);
		return;
	}
	if (pitch % bytes) {
		for (int r = 0; r < height; ++r) {
			d->gl.TexSubImage2D(GL_TEXTURE_2D, 0, x, y + r, width, 1, f.format, f.type, (const uint8_t*) pixels + (size_t) r * pitch);
		}
		return;
	}
	d->gl.PixelStorei(GL_UNPACK_ROW_LENGTH, (GLint) (pitch / bytes));
	d->gl.TexSubImage2D(GL_TEXTURE_2D, 0, x, y, width, height, f.format, f.type, pixels);
	d->gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

// Blits a rectangle from one framebuffer to another, with the scissor off because blits are clipped to it.
static void blit(struct GglDev* d, struct GglTex* to, const int toRect[4], struct GglTex* from, const int fromRect[4], GLenum filter) {
	GLbitfield const mask = gfxFormatHasStencil(to->format) ? GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT
	                        : to->format == GFX_FORMAT_DEPTH        ? GL_DEPTH_BUFFER_BIT
	                                                                 : GL_COLOR_BUFFER_BIT;
	gglSync(d);
	d->gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, gglTextureFramebuffer(d, to));
	gglTextureFramebuffer(d, from);
	d->gl.Disable(GL_SCISSOR_TEST);
	// Count rows from the bottom, in reverse, where GL shows them bottom row first.
	GLint const fromY0 = from->bottomUp ? from->height - fromRect[1] : fromRect[1];
	GLint const fromY1 = from->bottomUp ? from->height - fromRect[1] - fromRect[3] : fromRect[1] + fromRect[3];
	GLint const toY0 = to->bottomUp ? to->height - toRect[1] : toRect[1];
	GLint const toY1 = to->bottomUp ? to->height - toRect[1] - toRect[3] : toRect[1] + toRect[3];
	d->gl.BlitFramebuffer(fromRect[0], fromY0, fromRect[0] + fromRect[2], fromY1, toRect[0], toY0, toRect[0] + toRect[2], toY1, mask,
	                      mask == GL_COLOR_BUFFER_BIT ? filter : GL_NEAREST);
	d->gl.Enable(GL_SCISSOR_TEST);
	d->appliedValid = false;
	gglPassRestore(d);
}

void gglCopyTexture(GfxDevice* device, GfxTexture* to, int toX, int toY, GfxTexture* from, int fromX, int fromY, int width, int height) {
	struct GglTex *a = GGL_TEX(to), *b = GGL_TEX(from);
	if ((a->format != b->format && !(gfxFormatBytes(a->format) == 4 && gfxFormatBytes(b->format) == 4)) || a->swizzled != b->swizzled) {
		gfxFail(device, "a copy between textures of different formats (or a BGRA texture only sampled and one drawn into)");
		return;
	}
	struct GglDev* d = GGL(device);
	if (a->samples > 1 || b->samples > 1) {
		if (a->format != b->format || a->samples != b->samples || !device->caps.copySamples) {
			gfxFail(device, "a copy between multisampled textures of other formats or samples, or on a GLES below 3.2");
			return;
		}
		if (toX < 0 || toY < 0 || fromX < 0 || fromY < 0 || width < 1 || height < 1 || toX + width > a->width || toY + height > a->height ||
		    fromX + width > b->width || fromY + height > b->height) {
			gfxFail(device, "a copy outside its textures");
			return;
		}
		// GLES doesn't blit into a multisampled framebuffer. A multisampled texture is always a renderbuffer
		// gfx made, so its rows are never bottom up. New ones are zeroed first, as the copy may be of a part.
		if (d->es) {
			gglSync(d);
			gglZeroed(a);
			gglZeroed(b);
			d->gl.CopyImageSubData(b->renderbuffer, GL_RENDERBUFFER, 0, fromX, fromY, 0, a->renderbuffer, GL_RENDERBUFFER, 0, toX, toY, 0, width, height, 1);
			d->appliedValid = false;
			gglPassRestore(d);
			return;
		}
	}
	int const toRect[4] = { toX, toY, width, height }, fromRect[4] = { fromX, fromY, width, height };
	blit(d, a, toRect, b, fromRect, GL_NEAREST);
}

void gglBlitTexture(GfxDevice* device, GfxTexture* to, const int toRect[4], GfxTexture* from, const int fromRect[4], enum GfxFilter filter) {
	struct GglTex *a = GGL_TEX(to), *b = GGL_TEX(from);
	if (a->swizzled != b->swizzled) {
		gfxFail(device, "a blit between a BGRA texture that's only sampled and another kind, which would swap red and blue");
		return;
	}
	blit(GGL(device), a, toRect, b, fromRect, filter == GFX_LINEAR ? GL_LINEAR : GL_NEAREST);
}

// GL's blit from a multisampled framebuffer resolves it.
void gglResolveTexture(GfxDevice* device, GfxTexture* to, GfxTexture* from, int x, int y, int width, int height) {
	struct GglTex *a = GGL_TEX(to), *b = GGL_TEX(from);
	if (!gfxFormatBytes(a->format) || a->format != b->format || a->swizzled != b->swizzled || b->samples < 2 || a->samples > 1) {
		gfxFail(device, "a resolve from a multisampled color texture to one of one sample and its format");
		return;
	}
	if (x < 0 || y < 0 || width < 1 || height < 1 || x + width > a->width || y + height > a->height || x + width > b->width || y + height > b->height) {
		gfxFail(device, "a resolve outside its textures");
		return;
	}
	int const rect[4] = { x, y, width, height };
	gglResolveRect(GGL(device), a, b, rect);
}

void gglResolveRect(struct GglDev* d, struct GglTex* to, struct GglTex* from, const int rect[4]) {
	blit(d, to, rect, from, rect, GL_NEAREST);
}

void gglClearTexture(GfxDevice* device, GfxTexture* texture, const float value[4]) {
	struct GglDev* d = GGL(device);
	struct GglTex* t = GGL_TEX(texture);
	d->gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, gglTextureFramebuffer(d, t));
	if (gfxFormatIsDepth(t->format)) {
		clearDepth(d, t->format, value[0], (int) value[1]);
	} else {
		clearColor(d, 0, t->format, value);
	}
	gglPassRestore(d);
}

// ---- Readbacks

GfxReadback* gglCreateReadback(GfxDevice* device, size_t size) {
	struct GglDev* d = GGL(device);
	struct GglReadback* r = calloc(1, sizeof *r);
	if (!r || !(r->data = malloc(size ? size : 1))) {
		free(r);
		gfxFail(device, "out of memory");
		return NULL;
	}
	r->size = size;
	d->gl.GenBuffers(1, &r->pack);
	GGL_LINK(d->readbacks, r);
	return (GfxReadback*) r;
}

void gglReadbackFree(struct GglDev* d, struct GglReadback* r) {
	if (r->fence) {
		d->gl.DeleteSync(r->fence);
	}
	d->gl.DeleteBuffers(1, &r->pack);
	GGL_UNLINK(d->readbacks, r);
	free(r->data);
	free(r);
}

void gglDestroyReadback(GfxDevice* device, GfxReadback* readback) {
	if (readback) {
		gglReadbackFree(GGL(device), (struct GglReadback*) readback);
	}
}

// Makes the pack buffer at least bytes large and binds it to target.
static void packRoom(struct GglDev* d, struct GglReadback* r, GLenum target, size_t bytes) {
	d->gl.BindBuffer(target, r->pack);
	d->gl.BufferData(target, (GLsizeiptr) bytes, NULL, GL_STREAM_READ);
}

// How a texture's pixels are read back: the one way GLES always supports for its kind (RGBA bytes, RGBA
// integers or RGBA floats), and how many bytes a pixel takes that way.
static GLenum readType(enum GfxFormat format, GLenum* glFormat, int* bytes) {
	switch (format) {
	case GFX_FORMAT_R16UI:
	case GFX_FORMAT_R32UI:
	case GFX_FORMAT_RG32UI:
	case GFX_FORMAT_RGBA32UI:
		*glFormat = GL_RGBA_INTEGER, *bytes = 16;
		return GL_UNSIGNED_INT;
	case GFX_FORMAT_R32F:
	case GFX_FORMAT_RGBA16F:
		*glFormat = GL_RGBA, *bytes = 16;
		return GL_FLOAT;
	default:
		*glFormat = GL_RGBA, *bytes = 4;
		return GL_UNSIGNED_BYTE;
	}
}

// An integer texture read in its own layout, where GL takes it: 2 bytes a pixel for R16UI, where the
// RGBA_INTEGER that GLES always takes is 16, with a pass over every pixel to unpack them. Desktop GL reads
// any layout; GLES the one the bound framebuffer's implementation format names, asked once a format.
static bool readsAsStored(struct GglDev* d, enum GfxFormat format, GLenum* glFormat, GLenum* type) {
	switch (format) {
	case GFX_FORMAT_R16UI:
		*glFormat = GL_RED_INTEGER, *type = GL_UNSIGNED_SHORT;
		break;
	case GFX_FORMAT_R32UI:
		*glFormat = GL_RED_INTEGER, *type = GL_UNSIGNED_INT;
		break;
	case GFX_FORMAT_RG32UI:
		*glFormat = GL_RG_INTEGER, *type = GL_UNSIGNED_INT;
		break;
	case GFX_FORMAT_RGBA32UI:
		*glFormat = GL_RGBA_INTEGER, *type = GL_UNSIGNED_INT;
		break;
	default:
		return false;
	}
	if (!d->es) {
		return true;
	}
	if (!d->readsAsStored[format]) {
		GLint f = 0, t = 0;
		d->gl.GetIntegerv(GL_IMPLEMENTATION_COLOR_READ_FORMAT, &f);
		d->gl.GetIntegerv(GL_IMPLEMENTATION_COLOR_READ_TYPE, &t);
		d->readsAsStored[format] = (GLenum) f == *glFormat && (GLenum) t == *type ? 1 : 2;
	}
	return d->readsAsStored[format] == 1;
}

void gglReadTexture(GfxDevice* device, GfxReadback* readback, GfxTexture* texture, int x, int y, int width, int height) {
	struct GglDev* d = GGL(device);
	struct GglReadback* r = (struct GglReadback*) readback;
	struct GglTex* t = GGL_TEX(texture);
	if (!colorRect(device, t, x, y, width, height)) {
		return;
	}
	size_t const got = (size_t) width * (size_t) height * (size_t) gfxFormatBytes(t->format);
	if (got > r->size) {
		gfxFail(device, "a readback of %zu bytes into %zu", got, r->size);
		return;
	}
	gglSync(d);
	gglTextureFramebuffer(d, t);
	GLenum format, type;
	int bytes = gfxFormatBytes(t->format);
	bool const asStored = readsAsStored(d, t->format, &format, &type);
	if (!asStored) {
		type = readType(t->format, &format, &bytes);
	}
	packRoom(d, r, GL_PIXEL_PACK_BUFFER, (size_t) width * (size_t) height * (size_t) bytes);
	d->gl.ReadPixels(x, y, width, height, format, type, NULL);
	d->gl.BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
	gglPassRestore(d);
	if (r->fence) {
		d->gl.DeleteSync(r->fence);
	}
	r->fence = d->gl.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
	r->format = t->format, r->pixels = width * height, r->fromBuffer = false, r->asStored = asStored, r->got = got, r->ready = false;
	r->swizzled = t->swizzled;
}

void gglReadBuffer(GfxDevice* device, GfxReadback* readback, GfxRef ref, size_t size) {
	struct GglDev* d = GGL(device);
	struct GglReadback* r = (struct GglReadback*) readback;
	if (size > r->size) {
		gfxFail(device, "a readback of %zu bytes into %zu", size, r->size);
		return;
	}
	gglSync(d);
	gglSendShared(d, GGL_BUF(ref.buffer));
	packRoom(d, r, GL_COPY_WRITE_BUFFER, size);
	GLintptr at;
	d->gl.BindBuffer(GL_COPY_READ_BUFFER, gglBufferAt(GGL_BUF(ref.buffer), ref.offset, &at));
	d->gl.CopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, at, 0, (GLsizeiptr) size);
	if (r->fence) {
		d->gl.DeleteSync(r->fence);
	}
	r->fence = d->gl.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
	r->fromBuffer = true, r->asStored = false, r->got = size, r->ready = false;
}

static uint16_t half(float f) {
	uint32_t bits;
	memcpy(&bits, &f, 4);
	uint32_t const sign = bits >> 16 & 0x8000;
	int const exponent = (int) (bits >> 23 & 0xFF) - 127 + 15;
	uint32_t const mantissa = bits & 0x7FFFFF;
	if (exponent <= 0) {
		return (uint16_t) sign;
	}
	if (exponent >= 31) {
		return (uint16_t) (sign | 0x7C00 | ((bits >> 23 & 0xFF) == 0xFF && mantissa ? 0x200 : 0));
	}
	return (uint16_t) (sign | (uint32_t) exponent << 10 | (mantissa + 0x1000) >> 13);
}

// Turns what GL read back into the texture's own bytes.
static void unpack(struct GglReadback* r, const uint8_t* in) {
	uint8_t* out = r->data;
	// Bytes as they are go in one copy: the mapping may be uncached, where a load costs the same whatever
	// its size, and a pixel at a time took 15% of an emulator's time on a Mali-G52.
	if (r->format == GFX_FORMAT_RGBA8 || (r->format == GFX_FORMAT_BGRA8 && r->swizzled)) {
		memcpy(out, in, (size_t) r->pixels * 4);
		return;
	}
	for (int i = 0; i < r->pixels; ++i) {
		// Four bytes a pixel, or sixteen for integers and floats.
		const uint8_t* p = in + (size_t) i * 4;
		uint32_t u[4];
		float f[4];
		if (r->format == GFX_FORMAT_R16UI || r->format == GFX_FORMAT_R32UI || r->format == GFX_FORMAT_RG32UI || r->format == GFX_FORMAT_RGBA32UI) {
			memcpy(u, in + (size_t) i * 16, 16);
		} else if (r->format == GFX_FORMAT_R32F || r->format == GFX_FORMAT_RGBA16F) {
			memcpy(f, in + (size_t) i * 16, 16);
		}
		switch (r->format) {
		case GFX_FORMAT_BGRA8:
			// (A texture that's only sampled kept its bytes in the order they came: copied above.)
			out[i * 4] = p[2], out[i * 4 + 1] = p[1], out[i * 4 + 2] = p[0], out[i * 4 + 3] = p[3];
			break;
		case GFX_FORMAT_RGB565: {
			uint16_t const c = (uint16_t) ((p[0] * 31 + 127) / 255 << 11 | (p[1] * 63 + 127) / 255 << 5 | (p[2] * 31 + 127) / 255);
			memcpy(out + (size_t) i * 2, &c, 2);
			break;
		}
		case GFX_FORMAT_R8:
			out[i] = p[0];
			break;
		case GFX_FORMAT_R16UI: {
			uint16_t const c = (uint16_t) u[0];
			memcpy(out + (size_t) i * 2, &c, 2);
			break;
		}
		case GFX_FORMAT_R32UI:
			memcpy(out + (size_t) i * 4, &u[0], 4);
			break;
		case GFX_FORMAT_RG32UI:
			memcpy(out + (size_t) i * 8, u, 8);
			break;
		case GFX_FORMAT_RGBA32UI:
			memcpy(out + (size_t) i * 16, u, 16);
			break;
		case GFX_FORMAT_R32F:
			memcpy(out + (size_t) i * 4, &f[0], 4);
			break;
		case GFX_FORMAT_RGBA16F:
			for (int c = 0; c < 4; ++c) {
				uint16_t const h = half(f[c]);
				memcpy(out + (size_t) i * 8 + (size_t) c * 2, &h, 2);
			}
			break;
		default:
			break;
		}
	}
}

const void* gglReadbackWait(GfxDevice* device, GfxReadback* readback) {
	struct GglDev* d = GGL(device);
	struct GglReadback* r = (struct GglReadback*) readback;
	if (!r->fence) {
		return r->ready && !d->base.lost ? r->data : NULL;
	}
	bool const done = fenceWait(d, r->fence);
	d->gl.DeleteSync(r->fence);
	r->fence = NULL;
	if (!done) {
		return NULL;
	}
	GLenum const target = r->fromBuffer ? GL_COPY_READ_BUFFER : GL_PIXEL_PACK_BUFFER;
	GLenum format;
	int bytes = 1;
	if (!r->fromBuffer && !r->asStored) {
		readType(r->format, &format, &bytes);
	}
	size_t const mapped = r->fromBuffer || r->asStored ? r->got : (size_t) r->pixels * (size_t) bytes;
	d->gl.BindBuffer(target, r->pack);
	const uint8_t* in = d->gl.MapBufferRange(target, 0, (GLsizeiptr) mapped, GL_MAP_READ_BIT);
	if (!in) {
		d->gl.BindBuffer(target, 0);
		gfxFail(device, "a readback that couldn't be mapped");
		return NULL;
	}
	if (r->fromBuffer || r->asStored) {
		memcpy(r->data, in, r->got);
	} else {
		unpack(r, in);
	}
	d->gl.UnmapBuffer(target);
	d->gl.BindBuffer(target, 0);
	r->ready = true;
	return r->data;
}

// ---- Timers

GfxTimer* gglCreateTimer(GfxDevice* device) {
	struct GglDev* d = GGL(device);
	if (d->timerKind == GGL_TIMERS_NONE) {
		return NULL;
	}
	struct GglTimer* t = calloc(1, sizeof *t);
	if (!t) {
		gfxFail(device, "out of memory");
		return NULL;
	}
	d->gl.GenQueries(2 * GFX_TIMES, t->queries);
	GGL_LINK(d->timers, t);
	return (GfxTimer*) t;
}

void gglTimerFree(struct GglDev* d, struct GglTimer* t) {
	if (d->elapsedRunning == t) {
		d->gl.EndQuery(GL_TIME_ELAPSED);
		d->elapsedRunning = NULL;
	}
	d->gl.DeleteQueries(2 * GFX_TIMES, t->queries);
	GGL_UNLINK(d->timers, t);
	free(t);
}

void gglDestroyTimer(GfxDevice* device, GfxTimer* timer) {
	if (timer) {
		gglTimerFree(GGL(device), (struct GglTimer*) timer);
	}
}

// A timestamp is written once everything before it is done, like Vulkan's at the bottom of the pipe. A
// time-elapsed query covers the same span, but only one can run at a time.
void gglTimerStart(GfxDevice* device, GfxTimer* timer) {
	struct GglDev* d = GGL(device);
	struct GglTimer* t = (struct GglTimer*) timer;
	if (!t || t->running || (d->timerKind == GGL_TIMERS_ELAPSED && d->elapsedRunning)) {
		return;
	}
	if (t->count == GFX_TIMES) {
		t->first = (t->first + 1) % GFX_TIMES;
		--t->count;
	}
	int const i = (t->first + t->count) % GFX_TIMES;
	if (d->timerKind == GGL_TIMERS_STAMPS) {
		d->gl.QueryCounter(t->queries[2 * i], GL_TIMESTAMP);
	} else {
		d->gl.BeginQuery(GL_TIME_ELAPSED, t->queries[i]);
		d->elapsedRunning = t;
	}
	t->running = true;
}

void gglTimerStop(GfxDevice* device, GfxTimer* timer) {
	struct GglDev* d = GGL(device);
	struct GglTimer* t = (struct GglTimer*) timer;
	if (!t || !t->running) {
		return;
	}
	int const i = (t->first + t->count) % GFX_TIMES;
	if (d->timerKind == GGL_TIMERS_STAMPS) {
		d->gl.QueryCounter(t->queries[2 * i + 1], GL_TIMESTAMP);
	} else {
		d->gl.EndQuery(GL_TIME_ELAPSED);
		d->elapsedRunning = NULL;
	}
	++t->count;
	t->running = false;
}

bool gglTimerTake(GfxDevice* device, GfxTimer* timer, uint64_t* nanoseconds) {
	struct GglDev* d = GGL(device);
	struct GglTimer* t = (struct GglTimer*) timer;
	if (!t) {
		return false;
	}
	// On GLES, GL_GPU_DISJOINT says the GPU's clock changed since it was last checked, so times that finished
	// since then can't be trusted. Checking it clears it, so drop them for every timer.
	if (d->es) {
		GLint disjoint = 0;
		d->gl.GetIntegerv(GL_GPU_DISJOINT, &disjoint);
		for (struct GglTimer* each = disjoint ? d->timers : NULL; each; each = each->next) {
			each->first = (each->first + each->count) % GFX_TIMES;
			each->count = 0;
		}
	}
	if (!t->count) {
		return false;
	}
	bool const stamps = d->timerKind == GGL_TIMERS_STAMPS;
	GLuint const last = stamps ? t->queries[2 * t->first + 1] : t->queries[t->first];
	GLuint available = 0;
	d->gl.GetQueryObjectuiv(last, GL_QUERY_RESULT_AVAILABLE, &available);
	if (!available) {
		return false;
	}
	GLuint64 end = 0, start = 0;
	d->gl.GetQueryObjectui64v(last, GL_QUERY_RESULT, &end);
	if (stamps) {
		d->gl.GetQueryObjectui64v(t->queries[2 * t->first], GL_QUERY_RESULT, &start);
	}
	t->first = (t->first + 1) % GFX_TIMES;
	--t->count;
	*nanoseconds = end - start;
	return true;
}
