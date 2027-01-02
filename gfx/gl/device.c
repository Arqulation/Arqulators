/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// The GL device on the caller's context: its GL functions, its capabilities, the window's texture and
// the table of gfx calls.

#include "gl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const struct GfxBackend backend;

bool gglHas(struct GglDev* d, const char* extension) {
	GLint count = 0;
	d->gl.GetIntegerv(GL_NUM_EXTENSIONS, &count);
	for (GLint i = 0; i < count; ++i) {
		const char* name = (const char*) d->gl.GetStringi(GL_EXTENSIONS, (GLuint) i);
		if (name && !strcmp(name, extension)) {
			return true;
		}
	}
	return false;
}

// Handles the driver's KHR_debug messages. Errors are counted, and tests fail on any. Of the
// notifications, only those about performance are kept. Mesa's drivers send all their performance
// messages (a fallback, a stall, a shader compiled again) as notifications, and the other notifications
// are things like shader statistics, one for each shader. A message that keeps coming with the same text
// is logged GGL_REPEATS times, and the repeats after that are only counted.
static void message(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length, const GLchar* text, const void* user) {
	(void) source, (void) id, (void) length;
	struct GglDev* d = (struct GglDev*) user;
	bool const performance = type == GL_DEBUG_TYPE_PERFORMANCE;
	if (severity == GL_DEBUG_SEVERITY_NOTIFICATION && !performance) {
		return;
	}
	if (type == GL_DEBUG_TYPE_ERROR) {
		++d->debugErrors;
	}
	// Hash the text with FNV-1a. Once GGL_MESSAGES different texts are tracked, every new message is logged.
	uint32_t hash = 2166136261u;
	for (const GLchar* c = text; c && *c; ++c) {
		hash = (hash ^ (uint8_t) *c) * 16777619u;
	}
	uint32_t seen = 0;
	for (int i = 0; i < GGL_MESSAGES && !seen; ++i) {
		if (!d->messages[i].count || d->messages[i].hash == hash) {
			d->messages[i].hash = hash;
			seen = ++d->messages[i].count;
		}
	}
	if (seen > GGL_REPEATS) {
		++d->messagesHidden;
		return;
	}
	gfxLog(&d->base, "GL %s: %s%s", type == GL_DEBUG_TYPE_ERROR ? "error" : performance ? "performance" : "message", text,
	       seen == GGL_REPEATS ? " (its repeats aren't logged)" : "");
}

// Whether the driver is one that can lose tiles when a draw has the program, textures and samplers of the
// draw before it: Arm's own for the Mali-G52, seen on g24p0 (DATA_INVALID_FAULT in the kernel's log) and not
// on g29p1. Its version reads "OpenGL ES 3.2 v1.g24p0-...". Mesa's renderer says Panfrost. Found, with what
// avoids it, by thwonp.
static bool keepsFaulting(const char* renderer, const char* version) {
	const char* release = version ? strstr(version, "v1.g") : NULL;
	return renderer && release && strstr(renderer, "Mali-G52") && !strstr(renderer, "Panfrost") && atoi(release + 4) < 29;
}

// A sampler for each filter and pair of wraps.
static void makeSamplers(struct GglDev* d, GLuint samplers[2][3][3]) {
	static const GLenum wraps[3] = { GL_CLAMP_TO_EDGE, GL_REPEAT, GL_MIRRORED_REPEAT };
	for (int f = 0; f < 2; ++f) {
		for (int u = 0; u < 3; ++u) {
			for (int v = 0; v < 3; ++v) {
				GLuint s = 0;
				d->gl.GenSamplers(1, &s);
				d->gl.SamplerParameteri(s, GL_TEXTURE_MIN_FILTER, f ? GL_LINEAR : GL_NEAREST);
				d->gl.SamplerParameteri(s, GL_TEXTURE_MAG_FILTER, f ? GL_LINEAR : GL_NEAREST);
				d->gl.SamplerParameteri(s, GL_TEXTURE_WRAP_S, (GLint) wraps[u]);
				d->gl.SamplerParameteri(s, GL_TEXTURE_WRAP_T, (GLint) wraps[v]);
				samplers[f][u][v] = s;
			}
		}
	}
}

// Finds EGL's native fences (EGL_ANDROID_native_fence_sync) for gglFlush, where the context is EGL's.
static void findFences(struct GglDev* d) {
	enum { EGL_EXTENSIONS = 0x3055 };
	void* (*const find)(const char* name) = d->options.getProcAddress;
	void* (*const current)(void) = (void* (*)(void)) find("eglGetCurrentDisplay");
	const char* (*const query)(void*, int32_t) = (const char* (*)(void*, int32_t)) find("eglQueryString");
	void* const display = current ? current() : NULL;
	const char* const extensions = display && query ? query(display, EGL_EXTENSIONS) : NULL;
	if (!extensions || !strstr(extensions, "EGL_ANDROID_native_fence_sync")) {
		return;
	}
	d->fences.create = (void* (*)(void*, unsigned, const int32_t*)) find("eglCreateSyncKHR");
	d->fences.destroy = (unsigned (*)(void*, void*)) find("eglDestroySyncKHR");
	if (d->fences.create && d->fences.destroy) {
		d->fences.display = display;
	}
}

GfxDevice* gfxGlCreate(const struct GfxGlOptions* options, char* error, size_t errorSize) {
	if (!options || !options->getProcAddress) {
		snprintf(error, errorSize, "no getProcAddress for the GL context");
		return NULL;
	}
	struct GglDev* d = calloc(1, sizeof *d);
	if (!d) {
		snprintf(error, errorSize, "out of memory");
		return NULL;
	}
	d->options = *options;
	d->options.cacheDirectory = NULL;
	snprintf(d->cacheDirectory, sizeof d->cacheDirectory, "%s", options->cacheDirectory ? options->cacheDirectory : "");
	d->base.backend = &backend;
	d->base.log = options->log, d->base.user = options->user;
	// Load GL's functions. The core ones must all be there, and the others are loaded where the context has
	// them. On GLES the KHR_debug callback's name ends in KHR.
	bool found = true;
#define GGL_LOAD(ret, name, params)                                                       \
	d->gl.name = (ret(*) params) options->getProcAddress("gl" #name);                    \
	if (!d->gl.name) {                                                                    \
		snprintf(error, errorSize, "the GL context has no gl" #name);                    \
		found = false;                                                                    \
	}
#define GGL_LOAD_OPTIONAL(ret, name, params) d->gl.name = (ret(*) params) options->getProcAddress("gl" #name);
	GGL_FUNCTIONS(GGL_LOAD)
	GGL_OPTIONAL(GGL_LOAD_OPTIONAL)
#undef GGL_LOAD
#undef GGL_LOAD_OPTIONAL
	if (!found) {
		free(d);
		return NULL;
	}
	const char* version = (const char*) d->gl.GetString(GL_VERSION);
	const char* renderer = (const char*) d->gl.GetString(GL_RENDERER);
	d->es = version && strstr(version, "OpenGL ES");
	GLint major = 0, minor = 0;
	d->gl.GetIntegerv(GL_MAJOR_VERSION, &major);
	d->gl.GetIntegerv(GL_MINOR_VERSION, &minor);
	d->version = major * 10 + minor;
	if (d->version < (d->es ? 30 : 33)) {
		snprintf(error, errorSize, "GL %s is older than GLES 3.0 and GL 3.3", version ? version : "?");
		free(d);
		return NULL;
	}
	if (d->es && !d->gl.DebugMessageCallback) {
		d->gl.DebugMessageCallback = (void (*)(GLDEBUGPROC, const void*)) options->getProcAddress("glDebugMessageCallbackKHR");
	}
	d->compute = d->version >= (d->es ? 31 : 43) && d->gl.DispatchCompute && d->gl.MemoryBarrier && d->gl.BindImageTexture;
	d->baseVertex = d->version >= (d->es ? 32 : 32) && d->gl.DrawElementsBaseVertex;
	d->vertexBinding = d->version >= (d->es ? 31 : 43) && d->gl.BindVertexBuffer && d->gl.VertexAttribFormat && d->gl.VertexAttribIFormat &&
	                   d->gl.VertexAttribBinding;
	if (d->version < (d->es ? 32 : 45)) {
		d->gl.GetGraphicsResetStatus = NULL;
	}
	// Nothing is known yet about what the caller's context has bound.
	gglBindingsForget(d);
	if (d->es && !d->gl.BufferStorage) {
		d->gl.BufferStorage = (void (*)(GLenum, GLsizeiptr, const void*, GLbitfield)) options->getProcAddress("glBufferStorageEXT");
	}
	d->bufferStorage = d->gl.BufferStorage && (d->es ? gglHas(d, "GL_EXT_buffer_storage") : d->version >= 44 || gglHas(d, "GL_ARB_buffer_storage"));
	if (!d->bufferStorage) {
		d->gl.BufferStorage = NULL;
	}
	// Keep program binaries if the driver gives any back.
	GLint formats = 0;
	if (d->gl.ProgramParameteri && d->gl.GetProgramBinary && d->gl.ProgramBinary &&
	    (d->es || d->version >= 41 || gglHas(d, "GL_ARB_get_program_binary"))) {
		d->gl.GetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formats);
	}
	d->binaries = formats > 0 && d->cacheDirectory[0];
	// Link programs in the background for gfxPrepare, on as many of the driver's threads as it likes.
	d->parallel = !options->compileThread && d->gl.MaxShaderCompilerThreadsKHR &&
	              (gglHas(d, "GL_KHR_parallel_shader_compile") || gglHas(d, "GL_ARB_parallel_shader_compile"));
	// Timer queries: timestamps from GL 3.3 or ARB_timer_query, or on GLES from EXT_disjoint_timer_query,
	// whose timestamps may have no bits, leaving time elapsed alone. Mesa gives a GLES context the GL names
	// too, which don't work there, so the EXT ones are loaded.
	if (d->es && gglHas(d, "GL_EXT_disjoint_timer_query")) {
		d->gl.BeginQuery = (void (*)(GLenum, GLuint)) options->getProcAddress("glBeginQueryEXT");
		d->gl.EndQuery = (void (*)(GLenum)) options->getProcAddress("glEndQueryEXT");
		d->gl.GenQueries = (void (*)(GLsizei, GLuint*)) options->getProcAddress("glGenQueriesEXT");
		d->gl.DeleteQueries = (void (*)(GLsizei, const GLuint*)) options->getProcAddress("glDeleteQueriesEXT");
		d->gl.GetQueryiv = (void (*)(GLenum, GLenum, GLint*)) options->getProcAddress("glGetQueryivEXT");
		d->gl.GetQueryObjectuiv = (void (*)(GLuint, GLenum, GLuint*)) options->getProcAddress("glGetQueryObjectuivEXT");
		d->gl.GetQueryObjectui64v = (void (*)(GLuint, GLenum, GLuint64*)) options->getProcAddress("glGetQueryObjectui64vEXT");
		d->gl.QueryCounter = (void (*)(GLuint, GLenum)) options->getProcAddress("glQueryCounterEXT");
	} else if (d->es || (d->version < 33 && !gglHas(d, "GL_ARB_timer_query"))) {
		d->gl.QueryCounter = NULL, d->gl.GetQueryObjectui64v = NULL;
	}
	if (d->gl.GenQueries && d->gl.DeleteQueries && d->gl.BeginQuery && d->gl.EndQuery && d->gl.GetQueryiv && d->gl.GetQueryObjectuiv &&
	    d->gl.GetQueryObjectui64v) {
		GLint bits = 0;
		if (d->gl.QueryCounter) {
			d->gl.GetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &bits);
		}
		d->timerKind = bits > 0 ? GGL_TIMERS_STAMPS : GGL_TIMERS_ELAPSED;
	}
	d->base.caps.timers = d->timerKind != GGL_TIMERS_NONE;
	d->base.caps.timersOverlap = d->timerKind == GGL_TIMERS_STAMPS;
	// Mesa gives GLES contexts before 3.2 the core name for a color mask per target too, so it's only
	// trusted where GLES has it, and the extensions' names are used before then.
	if (d->es && d->version < 32) {
		d->gl.ColorMaski = gglHas(d, "GL_OES_draw_buffers_indexed")
		                       ? (void (*)(GLuint, GLboolean, GLboolean, GLboolean, GLboolean)) options->getProcAddress("glColorMaskiOES")
		                   : gglHas(d, "GL_EXT_draw_buffers_indexed")
		                       ? (void (*)(GLuint, GLboolean, GLboolean, GLboolean, GLboolean)) options->getProcAddress("glColorMaskiEXT")
		                       : NULL;
	}
	// Framebuffer fetch, the coherent kind that needs no barrier between draws.
	d->base.caps.framebufferFetch = gglHas(d, "GL_EXT_shader_framebuffer_fetch");
	// The barrier before a pass that fetches (gglBeginPass) isn't sent on Broadcom's V3D (Raspberry Pi 4 and 5):
	// it doesn't need it, and it took over 1% of a game's run time there.
	if (!gglHas(d, "GL_EXT_shader_framebuffer_fetch_non_coherent") || (renderer && !strncmp(renderer, "V3D", 3))) {
		d->gl.FramebufferFetchBarrierEXT = NULL;
	}
	// Mesa's freedreno needs it inside such a pass too (fetchOrder), but for the Adreno 613, which drew the same
	// each run without it and took about 4% longer with it at three times the size.
	d->fetchBarriers = d->gl.FramebufferFetchBarrierEXT && renderer && !strncmp(renderer, "FD", 2) && strcmp(renderer, "FD613");
	d->base.caps.gl = true;
	findFences(d);
	// GLES 3.0 and GL 3.0 both have GL_DEPTH32F_STENCIL8.
	d->base.caps.depth32fStencil = true;
	// Clip control, where it's wanted.
	if (d->es) {
		d->gl.ClipControl = gglHas(d, "GL_EXT_clip_control") ? (void (*)(GLenum, GLenum)) options->getProcAddress("glClipControlEXT") : NULL;
	} else if (d->version < 45 && !gglHas(d, "GL_ARB_clip_control")) {
		d->gl.ClipControl = NULL;
	}
	d->base.caps.depthZeroToOne = options->zeroToOne && d->gl.ClipControl;
	d->gl.GetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &d->uniformAlign);
	d->storageAlign = 16;
	if (d->compute) {
		d->gl.GetIntegerv(GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT, &d->storageAlign);
	}
	d->uniformAlign = d->uniformAlign > 0 ? d->uniformAlign : 256;
	d->storageAlign = d->storageAlign > 0 ? d->storageAlign : 16;
	if (options->debug && d->gl.DebugMessageCallback) {
		d->gl.Enable(GL_DEBUG_OUTPUT);
		d->gl.Enable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
		d->gl.DebugMessageCallback(message, d);
	}

	struct GfxCaps* caps = &d->base.caps;
	snprintf(caps->renderer, sizeof caps->renderer, "%s (OpenGL%s %d.%d)", renderer ? renderer : "?", d->es ? " ES" : "", major, minor);
	d->gl.GetIntegerv(GL_MAX_TEXTURE_SIZE, &caps->maxTextureSize);
	GLint samples = 1;
	d->gl.GetIntegerv(GL_MAX_SAMPLES, &samples);
	caps->maxSamples = samples >= 4 ? 4 : samples >= 2 ? 2 : 1;
	caps->copySamples = !d->es || ((major > 3 || (major == 3 && minor >= 2)) && d->gl.CopyImageSubData);
	GLint fragmentStorage = 0;
	if (d->compute) {
		d->gl.GetIntegerv(GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS, &fragmentStorage);
	}
	caps->fragmentStores = fragmentStorage > 0;

	// The state every draw starts from: one vertex array, rows not padded, the scissor on and dithering off.
	d->gl.GenVertexArrays(1, &d->vertexArray);
	d->gl.BindVertexArray(d->vertexArray);
	d->gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
	d->gl.PixelStorei(GL_PACK_ALIGNMENT, 1);
	d->gl.Enable(GL_SCISSOR_TEST);
	d->gl.Disable(GL_DITHER);
	makeSamplers(d, d->samplers);
	if (keepsFaulting(renderer, version)) {
		makeSamplers(d, d->otherSamplers);
	}
	d->dummy = GGL_TEX(gglCreateTexture(&d->base, &(struct GfxTextureInfo) { 1, 1, GFX_FORMAT_RGBA8, GFX_TEXTURE_SAMPLED, 1 }));
	return &d->base;
}

static void destroy(GfxDevice* device) {
	struct GglDev* d = GGL(device);
	if (d->passOpen) {
		gglEndPass(device);
	}
	if (!d->base.lost) {
		d->gl.Finish();
	}
	while (d->programs) {
		gglProgramFree(d, d->programs);
	}
	gglWorkerFree(d);
	gglFramebuffersFree(d);
	while (d->textures) {
		gglTextureFree(d, d->textures);
	}
	while (d->buffers) {
		gglBufferFree(d, d->buffers);
	}
	while (d->timers) {
		gglTimerFree(d, d->timers);
	}
	while (d->readbacks) {
		gglReadbackFree(d, d->readbacks);
	}
	gglTurnsFree(d);
	for (int f = 0; f < 2; ++f) {
		for (int u = 0; u < 3; ++u) {
			d->gl.DeleteSamplers(3, d->samplers[f][u]);
			d->gl.DeleteSamplers(3, d->otherSamplers[f][u]);
		}
	}
	d->gl.BindVertexArray(0);
	d->gl.DeleteVertexArrays(1, &d->vertexArray);
	if (d->options.debug && d->gl.DebugMessageCallback) {
		d->gl.DebugMessageCallback(NULL, NULL);
	}
	if (d->messagesHidden) {
		gfxLog(&d->base, "GL: %d repeated messages not logged", d->messagesHidden);
	}
	free(d);
}

// ---- The window

GfxTexture* gfxGlScreen(GfxDevice* device, unsigned framebuffer, int width, int height) {
	struct GglDev* d = GGL(device);
	struct GglTex* t = d->screen;
	if (t && (t->name != framebuffer || t->width != width || t->height != height)) {
		gglDestroyTexture(device, (GfxTexture*) t);
		d->screen = t = NULL;
	}
	if (!t && width > 0 && height > 0) {
		if (!(t = calloc(1, sizeof *t))) {
			gfxFail(device, "out of memory");
			return NULL;
		}
		t->name = framebuffer, t->width = width, t->height = height, t->format = GFX_FORMAT_RGBA8, t->samples = 1;
		t->usage = GFX_TEXTURE_TARGET, t->wrapped = t->given = t->bottomUp = true;
		GGL_LINK(d->textures, t);
		d->screen = t;
	}
	return (GfxTexture*) t;
}

void gfxGlPresent(GfxDevice* device) {
	struct GglDev* d = GGL(device);
	if (d->passOpen) {
		gglEndPass(device);
	}
	// A frontend that doesn't put it back itself would show no more than our last scissor's corner of its window
	// (RetroArch's gl driver before August 2026). Every pass turns it on again.
	d->gl.Disable(GL_SCISSOR_TEST);
	// Nor would one that draws from its own memory, as RetroArch's gl driver does, show anything in GLES: it can't
	// with our vertex array bound. gfxGlForget or the next pass binds it again.
	d->gl.BindVertexArray(0);
	d->away = true;
	d->gl.BindBuffer(GL_ARRAY_BUFFER, 0);
	d->vertexBuffer = 0;
	// And our samplers would go before its textures' own filters
	for (int u = 0; u < GFX_BINDINGS_MAX; ++u) {
		if (d->unitSampler[u]) {
			d->gl.BindSampler((GLuint) u, 0);
			d->unitSampler[u] = 0;
		}
	}
	d->gl.ActiveTexture(GL_TEXTURE0);
	d->activeUnit = 0;
	gglFlush(device);
}

void gfxGlForget(GfxDevice* device) {
	struct GglDev* d = GGL(device);
	if (d->passOpen) {
		gglEndPass(device);
	}
	d->gl.BindVertexArray(d->vertexArray);
	d->away = false;
	d->gl.BindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
	d->gl.BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
	static const GLenum stores[] = { GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS, GL_PACK_ROW_LENGTH, GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS };
	for (size_t i = 0; i < sizeof stores / sizeof *stores; ++i) {
		d->gl.PixelStorei(stores[i], 0);
	}
	d->gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
	d->gl.PixelStorei(GL_PACK_ALIGNMENT, 1);
	d->gl.Enable(GL_SCISSOR_TEST);
	d->gl.Disable(GL_DITHER);
	d->appliedValid = false;
	d->usedProgram = 0;
	gglBindingsForget(d);
}

int gfxGlVersion(GfxDevice* device, bool* es) {
	struct GglDev* d = GGL(device);
	if (es) {
		*es = d->es;
	}
	return d->version;
}

int gfxGlErrors(GfxDevice* device) {
	return GGL(device)->debugErrors;
}

int gfxGlProgramsLoaded(GfxDevice* device) {
	return GGL(device)->programsLoaded;
}

int gfxGlProgramsThreaded(GfxDevice* device) {
	return GGL(device)->worker.linked;
}

// ---- What gfx.c calls

struct GfxMemoryUse gglMemoryUse(GfxDevice* device) {
	struct GglDev* d = GGL(device);
	// GL doesn't say how much memory there is, so assume half the RAM, which a handheld's GPU shares.
	long const pages = sysconf(_SC_PHYS_PAGES), page = sysconf(_SC_PAGESIZE);
	size_t const budget = pages > 0 && page > 0 ? (size_t) pages * (size_t) page / 2 : 0;
	return (struct GfxMemoryUse) { d->used, d->used, budget };
}

static const struct GfxBackend backend = {
	.Destroy = destroy,
#define GGL_ENTRY(name) .name = ggl##name,
#define GGL_R(ret, name, params, args) GGL_ENTRY(name)
#define GGL_V(name, params, args) GGL_ENTRY(name)
	GFX_CALLS(GGL_R, GGL_V)
#undef GGL_R
#undef GGL_V
#undef GGL_ENTRY
};
