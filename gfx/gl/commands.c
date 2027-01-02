/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// Programs, passes, the fixed state, draws and dispatches on GL.
//
// A program is linked once for each set of specialization constants it's used with. The constants are
// #defined after the GLSL's #version line, where SPIRV-Cross reads them as SPIRV_CROSS_CONSTANT_ID_n.
// When it's linked, its samplers and uniform blocks are bound by the names arqulators-spirv gave them.
// Binding N's texture goes to unit N and its uniform block to binding point N. The push constants are a
// uniform block, written to the stream when a draw needs them, and go to GGL_PUSH_BINDING.

#include "gfx-egl.h"
#include "gl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- Programs

static GLuint linked(struct GglDev* d, struct GglProg* p, const uint32_t* specs);
static GLuint jobTake(struct GglDev* d, struct GglLinked* l, bool wanted);

static void parseLayout(struct GglProg* p, const char* layout) {
	for (const char* c = layout; c && *c;) {
		if (*c == 'p') {
			p->push = true;
		} else if (*c == 'c') {
			char* end;
			long const id = strtol(c + 1, &end, 10);
			if (id >= 0 && id < GFX_SPECS_MAX && *end) {
				p->specTypes[id] = *end;
			}
		}
		const char* next = strchr(c, ';');
		c = next ? next + 1 : NULL;
	}
}

GfxProgram* gglCreateProgram(GfxDevice* device, const struct GfxProgramInfo* info) {
	struct GglDev* d = GGL(device);
	struct GglProg* p = calloc(1, sizeof *p);
	if (!p) {
		gfxFail(device, "out of memory");
		return NULL;
	}
	p->compute = info->compute.words != NULL;
	// Reading the target needs EXT_shader_framebuffer_fetch, in a fragment program.
	for (int i = 0; i < GFX_BINDINGS_MAX; ++i) {
		if (info->bindings[i] == GFX_BIND_TARGET && (p->compute || !d->base.caps.framebufferFetch)) {
			gfxFail(device, "%s reads its target, which needs a fragment program and framebuffer fetch", info->name ? info->name : "a program");
			free(p);
			return NULL;
		}
	}
	p->glsl[0] = p->compute ? info->compute.glsl : info->vertex.glsl;
	p->glsl[1] = p->compute ? NULL : info->fragment.glsl;
	snprintf(p->name, sizeof p->name, "%s", info->name ? info->name : "a program");
	for (int i = 0; i < (p->compute ? 1 : 2); ++i) {
		const struct ArqulatorsGlsl* g = p->glsl[i];
		if (!g || !g->es || !g->desktop) {
			gfxFail(device, "%s has no GLSL for GL (%s)", p->name, g && g->layout ? g->layout : "its code isn't GFX_CODE's");
			free(p);
			return NULL;
		}
		parseLayout(p, g->layout);
	}
	if (p->compute && !d->compute) {
		gfxFail(device, "%s is a compute program, which needs GLES 3.1 or GL 4.3", p->name);
		free(p);
		return NULL;
	}
	memcpy(p->bindings, info->bindings, sizeof p->bindings);
	p->constantBytes = info->constantBytes, p->specs = info->specs;
	GGL_LINK(d->programs, p);
	// Link it once now, so a program the context can't take fails here and not at its first draw. Not on
	// PowerVR, whose compiler takes about two seconds a program and has no background of its own: nothing
	// may ever draw with these. A program that doesn't link fails at its first use there.
	static const uint32_t none[GFX_SPECS_MAX];
	const char* renderer = (const char*) d->gl.GetString(GL_RENDERER);
	bool const slow = !d->parallel && renderer && strstr(renderer, "PowerVR");
	if (!slow && !linked(d, p, none)) {
		gglProgramFree(d, p);
		return NULL;
	}
	return (GfxProgram*) p;
}

void gglProgramFree(struct GglDev* d, struct GglProg* p) {
	// From the last, because the compile thread goes from the first: the ones it hasn't begun are dropped
	// before it gets to them, and only the one it's on is waited for.
	for (int i = p->linkedCount - 1; i >= 0; --i) {
		if (p->linked[i].job) {
			p->linked[i].name = jobTake(d, &p->linked[i], false);
		}
		if (d->usedProgram == p->linked[i].name) {
			d->gl.UseProgram(0);
			d->usedProgram = 0;
		}
		d->gl.DeleteProgram(p->linked[i].name);
		d->renewals -= p->linked[i].renew;
	}
	if (d->renewing == p) {
		d->gl.DeleteProgram(d->renewed);
		d->renewing = NULL, d->renewed = 0;
	}
	if (d->program == p) {
		d->program = NULL;
	}
	free(p->linked);
	free(p->index);
	GGL_UNLINK(d->programs, p);
	free(p);
}

void gglDestroyProgram(GfxDevice* device, GfxProgram* program) {
	if (program) {
		gglProgramFree(GGL(device), (struct GglProg*) program);
	}
}

// Returns a stage's source for the context.
static const char* sourceOf(struct GglDev* d, const struct ArqulatorsGlsl* g) {
	return d->es ? g->es : g->desktop;
}

// Writes the specialization constants into defines as #defines with SPIRV-Cross's names, and returns
// their length.
static size_t definesOf(struct GglProg* p, const uint32_t* specs, char* defines, size_t size) {
	size_t at = 0;
	defines[0] = 0;
	for (int i = 0; i < p->specs; ++i) {
		char value[48];
		switch (p->specTypes[i]) {
		case 'b':
			snprintf(value, sizeof value, "%s", specs[i] ? "true" : "false");
			break;
		case 'i':
			snprintf(value, sizeof value, "%d", (int32_t) specs[i]);
			break;
		case 'f': {
			float f;
			memcpy(&f, &specs[i], 4);
			snprintf(value, sizeof value, "%.9g", (double) f);
			if (!strpbrk(value, ".eEn")) {
				strcat(value, ".0");
			}
			break;
		}
		default:
			snprintf(value, sizeof value, "%uu", specs[i]);
			break;
		}
		at += (size_t) snprintf(defines + at, size - at, "#define SPIRV_CROSS_CONSTANT_ID_%d %s\n", i, value);
	}
	return at;
}

// Drops a driver's warning lines from its log, which Mesa puts before the errors, so the error that
// failed the shader is what shows.
static void errorsOnly(char* log) {
	char* out = log;
	for (char* line = log; *line;) {
		char* end = strchr(line, '\n');
		if (end) {
			*end = 0;
		}
		bool const warning = strstr(line, "warning") != NULL;
		size_t const n = end ? (size_t) (end - line) + 1 : strlen(line);
		if (end) {
			*end = '\n';
		}
		if (!warning) {
			memmove(out, line, n);
			out += n;
		}
		line += n;
	}
	*out = 0;
}

// The four parts of a stage's source for the context: the #version line every stage of the program shares
// (GLSL ES only links stages of one version, so each gets the newest), the defines, then the shader's body.
static void partsOf(struct GglDev* d, GLenum kind, const struct ArqulatorsGlsl* g, const char* version, const char* defines, const GLchar* parts[4],
                    GLint lengths[4]) {
	const char* source = sourceOf(d, g);
	const char* body = strchr(source, '\n');
	body = body ? body + 1 : source;
	// With clip control the depth goes as it is, so the line SPIRV-Cross moves it to GL's range with is
	// left out.
	static const char adjust[] = "gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;";
	const char* at = kind == GL_VERTEX_SHADER && d->base.caps.depthZeroToOne ? strstr(body, adjust) : NULL;
	parts[0] = version, parts[1] = defines, parts[2] = body, parts[3] = at ? at + sizeof adjust - 1 : "";
	lengths[0] = lengths[1] = lengths[3] = -1, lengths[2] = at ? (GLint) (at - body) : -1;
}

// Compiles one of the program's shaders for the context. It's checked right away, or when check is false
// (compiling in the background) any error is left for the link to report.
static GLuint compile(struct GglDev* d, struct GglProg* p, GLenum kind, const struct ArqulatorsGlsl* g, const char* version, const char* defines,
                      bool check) {
	const GLchar* parts[4];
	GLint lengths[4];
	partsOf(d, kind, g, version, defines, parts, lengths);
	GLuint const shader = d->gl.CreateShader(kind);
	d->gl.ShaderSource(shader, 4, parts, lengths);
	d->gl.CompileShader(shader);
	GLint ok = 1;
	if (check) {
		d->gl.GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
	}
	if (!ok) {
		char log[4096] = "";
		d->gl.GetShaderInfoLog(shader, sizeof log, NULL, log);
		errorsOnly(log);
		gfxFail(&d->base, "%s's %s shader didn't compile: %s", p->name, kind == GL_VERTEX_SHADER ? "vertex" : kind == GL_FRAGMENT_SHADER ? "fragment" : "compute", log);
		d->gl.DeleteShader(shader);
		return 0;
	}
	return shader;
}

// Lets go of the shaders a program was linked from, once the link is done. They're deleted already, but while
// they're attached the driver keeps their sources and what it compiled those to, for as long as the program
// is there.
static void detach(struct GglDev* d, GLuint program) {
	GLuint shaders[2];
	GLsizei count = 0;
	d->gl.GetAttachedShaders(program, 2, &count, shaders);
	for (int i = 0; i < count; ++i) {
		d->gl.DetachShader(program, shaders[i]);
	}
}

// ---- Programs kept between runs. Each linked program's binary, as the driver gives it back, goes in a
// file named by a hash of the GPU, the driver and the program's sources, its constants' defines included.

static uint64_t hash(uint64_t h, const char* text) {
	for (const unsigned char* c = (const unsigned char*) text; c && *c; ++c) {
		h = (h ^ *c) * 1099511628211ull;
	}
	return h;
}

static void cachePath(struct GglDev* d, uint64_t key, char* path, size_t size) {
	snprintf(path, size, "%s/gl-program-%016llx.bin", d->cacheDirectory, (unsigned long long) key);
}

// Gives the driver the program's binary from the cache. Returns false if there's none.
static bool cacheRead(struct GglDev* d, GLuint program, uint64_t key) {
	char path[4200];
	cachePath(d, key, path, sizeof path);
	FILE* f = fopen(path, "rb");
	if (!f) {
		return false;
	}
	bool read = false;
	uint32_t format = 0;
	long size = 0;
	void* binary = NULL;
	if (fread(&format, sizeof format, 1, f) == 1 && !fseek(f, 0, SEEK_END) && (size = ftell(f) - (long) sizeof format) > 0 &&
	    !fseek(f, (long) sizeof format, SEEK_SET) && (binary = malloc((size_t) size)) && fread(binary, 1, (size_t) size, f) == (size_t) size) {
		d->gl.ProgramBinary(program, format, binary, (GLsizei) size);
		read = true;
	}
	free(binary);
	fclose(f);
	return read;
}

// Loads the program from the cache, linked as it was. Returns false if there's none or the driver won't
// take it.
static bool cacheLoad(struct GglDev* d, GLuint program, uint64_t key) {
	if (!cacheRead(d, program, key)) {
		return false;
	}
	GLint ok = 0;
	d->gl.GetProgramiv(program, GL_LINK_STATUS, &ok);
	return ok;
}

// Saves the linked program, and returns it as made again from what was saved. One that comes from its binary
// takes a fraction of the memory, since a driver may keep all it made of the sources (on Adreno, an emulator with
// 500 programs peaked at 1,000 MB, and at 470 like this). If the driver gives no binary, or won't take its own
// back, or again isn't set, it's the program as linked.
static GLuint cacheSave(struct GglDev* d, GLuint program, uint64_t key, bool again) {
	GLint size = 0;
	d->gl.GetProgramiv(program, GL_PROGRAM_BINARY_LENGTH, &size);
	void* binary = size > 0 ? malloc((size_t) size) : NULL;
	GLenum format = 0;
	GLsizei got = 0;
	if (binary) {
		d->gl.GetProgramBinary(program, size, &got, &format, binary);
	}
	char path[4200], temporary[4300];
	cachePath(d, key, path, sizeof path);
	snprintf(temporary, sizeof temporary, "%s.tmp", path);
	FILE* f = got > 0 ? fopen(temporary, "wb") : NULL;
	if (f) {
		uint32_t const stored = format;
		bool const written = fwrite(&stored, sizeof stored, 1, f) == 1 && fwrite(binary, 1, (size_t) got, f) == (size_t) got;
		if (fclose(f) || !written || rename(temporary, path)) {
			remove(temporary);
		}
	}
	if (got > 0 && again) {
		GLuint const copy = d->gl.CreateProgram();
		GLint ok = 0;
		d->gl.ProgramBinary(copy, format, binary, got);
		d->gl.GetProgramiv(copy, GL_LINK_STATUS, &ok);
		d->gl.DeleteProgram(ok ? program : copy);
		program = ok ? copy : program;
	}
	free(binary);
	return program;
}

// Finds the program's linked program for these specialization constants, if it's been started.
static uint32_t specsHash(const struct GglProg* p, const uint32_t* specs) {
	uint32_t h = 2166136261u;
	for (int i = 0; i < p->specs; ++i) {
		h = (h ^ specs[i]) * 16777619u;
		h ^= h >> 15;
	}
	return h;
}

static struct GglLinked* entry(struct GglProg* p, const uint32_t* specs) {
	size_t const bytes = (size_t) p->specs * sizeof *specs;
	if (p->last < p->linkedCount && !memcmp(p->linked[p->last].specs, specs, bytes)) {
		return &p->linked[p->last];
	}
	if (!p->indexSize) {
		return NULL;
	}
	for (uint32_t i = specsHash(p, specs) & (uint32_t) (p->indexSize - 1);; i = (i + 1) & (uint32_t) (p->indexSize - 1)) {
		int const at = p->index[i] - 1;
		if (at < 0) {
			return NULL;
		}
		if (!memcmp(p->linked[at].specs, specs, bytes)) {
			p->last = at;
			return &p->linked[at];
		}
	}
}

// Adds the newest linked program to the index, doubling the index first if it would be half full. Returns
// false if there's no memory for that, and then entry only finds what was already in it.
static bool indexAdd(struct GglProg* p) {
	if (2 * p->linkedCount > p->indexSize) {
		int const size = p->indexSize ? 2 * p->indexSize : 16;
		int* index = calloc((size_t) size, sizeof *index);
		if (!index) {
			return false;
		}
		free(p->index);
		p->index = index, p->indexSize = size;
		for (int i = 0; i < p->linkedCount - 1; ++i) {
			uint32_t at = specsHash(p, p->linked[i].specs) & (uint32_t) (size - 1);
			while (p->index[at]) {
				at = (at + 1) & (uint32_t) (size - 1);
			}
			p->index[at] = i + 1;
		}
	}
	uint32_t at = specsHash(p, p->linked[p->linkedCount - 1].specs) & (uint32_t) (p->indexSize - 1);
	while (p->index[at]) {
		at = (at + 1) & (uint32_t) (p->indexSize - 1);
	}
	p->index[at] = p->linkedCount;
	return true;
}

// Sets the bindings of its samplers and uniform blocks, making the program current.
static void bindings(struct GglDev* d, struct GglProg* p, GLuint program) {
	d->gl.UseProgram(program);
	d->usedProgram = program;
	for (int b = 0; b < GFX_BINDINGS_MAX; ++b) {
		char name[16];
		if (p->bindings[b] == GFX_BIND_TEXTURE) {
			snprintf(name, sizeof name, "gfx_t%d", b);
			GLint const location = d->gl.GetUniformLocation(program, name);
			if (location >= 0) {
				d->gl.Uniform1i(location, b);
			}
		} else if (p->bindings[b] == GFX_BIND_UNIFORM) {
			snprintf(name, sizeof name, "gfx_u%d", b);
			GLuint const block = d->gl.GetUniformBlockIndex(program, name);
			if (block != GL_INVALID_INDEX) {
				d->gl.UniformBlockBinding(program, block, (GLuint) b);
			}
		}
	}
	if (p->push) {
		GLuint const block = d->gl.GetUniformBlockIndex(program, "gfx_push");
		if (block != GL_INVALID_INDEX) {
			d->gl.UniformBlockBinding(program, block, GGL_PUSH_BINDING);
		}
	}
}

// Looks up gfx_flip and sets it for a target of gfx's own. The program must be current, and bindings()
// has made it so. A program's uniforms are 0 until set, and a loaded binary's are 0 again too.
static void flipFound(struct GglDev* d, struct GglLinked* l) {
	l->flipAt = d->gl.GetUniformLocation(l->name, "gfx_flip");
	l->flip[0] = 0, l->flip[1] = 1;
	if (l->flipAt >= 0) {
		d->gl.Uniform2f(l->flipAt, l->flip[0], l->flip[1]);
	}
}

// Sets gfx_flip (see glsl.cpp) for the pass's target if the program has a different value. The program
// must be current.
static void flipSet(struct GglDev* d, struct GglLinked* l) {
	float const y = d->passFlip ? (float) d->passHeight : 0, sign = d->passFlip ? -1.0f : 1.0f;
	if (l->flipAt >= 0 && (l->flip[0] != y || l->flip[1] != sign)) {
		d->gl.Uniform2f(l->flipAt, y, sign);
		l->flip[0] = y, l->flip[1] = sign;
	}
}

// Makes a linked program usable, waiting for it if it's being linked in the background. It's saved to
// the cache if save is set, and its bindings are set. If it failed, it's deleted and name is set to 0.
static void finish(struct GglDev* d, struct GglProg* p, struct GglLinked* l, bool save) {
	l->pending = false;
	GLint ok = 0;
	d->gl.GetProgramiv(l->name, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[4096] = "";
		d->gl.GetProgramInfoLog(l->name, sizeof log, NULL, log);
		errorsOnly(log);
		gfxFail(&d->base, "%s didn't link: %s", p->name, log);
		d->gl.DeleteProgram(l->name);
		l->name = 0;
		return;
	}
	if (d->binaries && save) {
		// Made again here, the driver would compile it again before its first draw, and the frame would wait. One
		// that can do that in the background gets it from gglRenew.
		l->name = cacheSave(d, l->name, l->key, !d->parallel);
		l->renew = d->parallel;
		d->renewals += l->renew;
	}
	detach(d, l->name);
	bindings(d, p, l->name);
	flipFound(d, l);
}

// Makes the programs that were linked from their sources again from the binaries saved, one at a time (see
// cacheSave for why). The first is drawn with until the driver says the other is ready. Outside passes only.
void gglRenew(struct GglDev* d) {
	if (d->renewed) {
		GLint done = 0, ok = 0;
		d->gl.GetProgramiv(d->renewed, GL_COMPLETION_STATUS_KHR, &done);
		if (!done) {
			return;
		}
		struct GglLinked* l = &d->renewing->linked[d->renewingAt];
		d->gl.GetProgramiv(d->renewed, GL_LINK_STATUS, &ok);
		if (ok) {
			GLuint const first = l->name;
			l->name = d->renewed;
			bindings(d, d->renewing, l->name);
			flipFound(d, l);
			d->gl.DeleteProgram(first);
		} else {
			d->gl.DeleteProgram(d->renewed);
		}
		d->renewing = NULL, d->renewed = 0;
	}
	for (struct GglProg* p = d->renewals ? d->programs : NULL; p; p = p->next) {
		for (int i = 0; i < p->linkedCount; ++i) {
			struct GglLinked* l = &p->linked[i];
			if (!l->renew) {
				continue;
			}
			l->renew = false, --d->renewals;
			GLuint const program = d->gl.CreateProgram();
			if (cacheRead(d, program, l->key)) {
				d->renewing = p, d->renewingAt = i, d->renewed = program;
			} else {
				d->gl.DeleteProgram(program);
			}
			return;
		}
	}
}

// ---- The compile thread

// Links a job's program on the calling thread's context.
static GLuint jobLink(struct GglDev* d, const struct GglJob* job) {
	GLuint const program = d->gl.CreateProgram();
	for (int i = 0; i < job->count; ++i) {
		GLuint const shader = d->gl.CreateShader(job->kinds[i]);
		d->gl.ShaderSource(shader, 1, (const GLchar* const*) &job->texts[i], NULL);
		d->gl.CompileShader(shader);
		d->gl.AttachShader(program, shader);
		d->gl.DeleteShader(shader);
	}
	if (d->binaries) {
		d->gl.ProgramParameteri(program, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, 1);
	}
	d->gl.LinkProgram(program);
	return program;
}

static void* work(void* user) {
	struct GglDev* d = user;
	struct GglWorker* w = &d->worker;
	gfxEglUse(w->egl);
	pthread_mutex_lock(&w->lock);
	while (!w->stop) {
		struct GglJob* job = w->jobs;
		if (!job) {
			pthread_cond_wait(&w->changed, &w->lock);
			continue;
		}
		w->jobs = job->next;
		pthread_mutex_unlock(&w->lock);
		GLuint program = jobLink(d, job);
		GLint ok = 0;
		d->gl.GetProgramiv(program, GL_LINK_STATUS, &ok);
		if (!ok) {
			d->gl.DeleteProgram(program);
		} else {
			if (d->binaries) {
				// Saved here, since the game may end before it draws with it.
				program = cacheSave(d, program, job->key, true);
			}
			detach(d, program);
		}
		// Other contexts see the program once this one has finished with it.
		d->gl.Finish();
		pthread_mutex_lock(&w->lock);
		job->name = ok ? program : 0;
		__atomic_store_n(&job->done, true, __ATOMIC_RELEASE);
		pthread_cond_broadcast(&w->changed);
	}
	pthread_mutex_unlock(&w->lock);
	gfxEglRelease(w->egl);
	return NULL;
}

static void jobFree(struct GglJob* job) {
	free(job->texts[0]);
	free(job->texts[1]);
	free(job);
}

// Asks the compile thread for a program, starting the thread first if need be. Returns NULL if it can't.
static struct GglJob* jobStart(struct GglDev* d, struct GglProg* p, const GLenum* kinds, int count, const char* version, const char* defines,
                               uint64_t key) {
	struct GglWorker* w = &d->worker;
	if (!w->started && !w->broken) {
		char error[256];
		w->egl = gfxEglCreateShared(NULL, error, sizeof error);
		if (w->egl) {
			pthread_mutex_init(&w->lock, NULL);
			pthread_cond_init(&w->changed, NULL);
			w->started = !pthread_create(&w->thread, NULL, work, d);
			if (!w->started) {
				pthread_cond_destroy(&w->changed);
				pthread_mutex_destroy(&w->lock);
				gfxEglDestroy(w->egl);
				w->egl = NULL;
			}
		}
		w->broken = !w->started;
	}
	struct GglJob* job = w->broken ? NULL : calloc(1, sizeof *job);
	if (!job) {
		return NULL;
	}
	job->count = count, job->key = key;
	for (int i = 0; i < count; ++i) {
		const GLchar* parts[4];
		GLint lengths[4];
		partsOf(d, kinds[i], p->glsl[i], version, defines, parts, lengths);
		size_t size = 1;
		for (int j = 0; j < 4; ++j) {
			lengths[j] = lengths[j] < 0 ? (GLint) strlen(parts[j]) : lengths[j];
			size += (size_t) lengths[j];
		}
		char* text = malloc(size);
		if (!text) {
			jobFree(job);
			return NULL;
		}
		job->kinds[i] = kinds[i], job->texts[i] = text;
		for (int j = 0; j < 4; ++j) {
			memcpy(text, parts[j], (size_t) lengths[j]);
			text += lengths[j];
		}
		*text = 0;
	}
	pthread_mutex_lock(&w->lock);
	struct GglJob** last = &w->jobs;
	while (*last) {
		last = &(*last)->next;
	}
	*last = job;
	pthread_cond_broadcast(&w->changed);
	pthread_mutex_unlock(&w->lock);
	return job;
}

// Ends a linked program's job and returns the program's name. A wanted one not begun yet goes ahead of the
// others and is waited for, and one the thread couldn't link is linked here, as every later one will be.
// One that isn't wanted is dropped if it hasn't begun, and then there's no name (0).
static GLuint jobTake(struct GglDev* d, struct GglLinked* l, bool wanted) {
	struct GglWorker* w = &d->worker;
	struct GglJob* job = l->job;
	bool dropped = false;
	pthread_mutex_lock(&w->lock);
	for (struct GglJob** at = &w->jobs; *at; at = &(*at)->next) {
		if (*at == job) {
			*at = job->next;
			if (wanted) {
				job->next = w->jobs;
				w->jobs = job;
			}
			dropped = !wanted;
			break;
		}
	}
	while (!dropped && !job->done) {
		pthread_cond_wait(&w->changed, &w->lock);
	}
	pthread_mutex_unlock(&w->lock);
	GLuint name = job->name;
	if (!name && wanted) {
		w->broken = true;
		name = jobLink(d, job);
	}
	w->linked += job->name != 0;
	jobFree(job);
	l->job = NULL;
	return name;
}

// Ends the compile thread, once every program is freed.
void gglWorkerFree(struct GglDev* d) {
	struct GglWorker* w = &d->worker;
	if (!w->started) {
		return;
	}
	pthread_mutex_lock(&w->lock);
	w->stop = true;
	pthread_cond_broadcast(&w->changed);
	pthread_mutex_unlock(&w->lock);
	pthread_join(w->thread, NULL);
	pthread_cond_destroy(&w->changed);
	pthread_mutex_destroy(&w->lock);
	gfxEglDestroy(w->egl);
	w->started = false;
}

// Starts the program for these specialization constants. It comes from the cache if it's there, or else
// it's compiled and linked, in the background (if background is set and the driver can) or right away.
// Returns NULL if it can't be.
static struct GglLinked* start(struct GglDev* d, struct GglProg* p, const uint32_t* specs, bool background) {
	static const GLenum kinds[2][2] = { { GL_VERTEX_SHADER, GL_FRAGMENT_SHADER }, { GL_COMPUTE_SHADER, 0 } };
	GLuint shaders[2] = { 0, 0 };
	int const count = p->compute ? 1 : 2;
	// Take the newest of the stages' #version lines (such as "#version 310 es"), each source's first line.
	char version[32] = "";
	int newest = -1;
	for (int i = 0; i < count; ++i) {
		const char* source = sourceOf(d, p->glsl[i]);
		int number = 0;
		if (sscanf(source, "#version %d", &number) == 1 && number > newest) {
			const char* end = strchr(source, '\n');
			size_t const length = end ? (size_t) (end - source) + 1 : strlen(source);
			snprintf(version, sizeof version, "%.*s", (int) (length < sizeof version - 1 ? length : sizeof version - 1), source);
			newest = number;
		}
	}
	char defines[GFX_SPECS_MAX * 64];
	definesOf(p, specs, defines, sizeof defines);
	uint64_t key = 14695981039346656037ull;
	key = hash(key, (const char*) d->gl.GetString(GL_RENDERER));
	key = hash(key, (const char*) d->gl.GetString(GL_VERSION));
	key = hash(key, version);
	key = hash(key, defines);
	key = hash(key, d->base.caps.depthZeroToOne ? "zero to one" : "");
	for (int i = 0; i < count; ++i) {
		key = hash(key, sourceOf(d, p->glsl[i]));
	}
	struct GglLinked* more = realloc(p->linked, (size_t) (p->linkedCount + 1) * sizeof *more);
	if (!more) {
		gfxFail(&d->base, "out of memory");
		return NULL;
	}
	p->linked = more;
	GLuint const program = d->gl.CreateProgram();
	bool const loaded = d->binaries && cacheLoad(d, program, key);
	bool const later = !loaded && background && d->parallel;
	struct GglJob* job = !loaded && background && !d->parallel ? jobStart(d, p, kinds[p->compute], count, version, defines, key) : NULL;
	if (loaded) {
		++d->programsLoaded;
	} else if (job) {
		d->gl.DeleteProgram(program);
	} else {
		for (int i = 0; i < count; ++i) {
			if (!(shaders[i] = compile(d, p, kinds[p->compute][i], p->glsl[i], version, defines, !later))) {
				for (int j = 0; j < i; ++j) {
					d->gl.DeleteShader(shaders[j]);
				}
				d->gl.DeleteProgram(program);
				return NULL;
			}
		}
		for (int i = 0; i < count; ++i) {
			d->gl.AttachShader(program, shaders[i]);
		}
		if (d->binaries) {
			d->gl.ProgramParameteri(program, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, 1);
		}
		d->gl.LinkProgram(program);
		for (int i = 0; i < count; ++i) {
			d->gl.DeleteShader(shaders[i]);
		}
	}
	struct GglLinked* l = &p->linked[p->linkedCount++];
	memset(l, 0, sizeof *l);
	memcpy(l->specs, specs, (size_t) p->specs * sizeof *specs);
	l->name = job ? 0 : program, l->key = key, l->pending = !loaded, l->job = job;
	if (!indexAdd(p)) {
		gfxFail(&d->base, "out of memory");
	}
	p->last = p->linkedCount - 1;
	if (loaded) {
		bindings(d, p, program);
		flipFound(d, l);
	} else if (!later && !job) {
		finish(d, p, l, true);
	}
	return l;
}

// Makes a program the compile thread was asked for usable, waiting for it if need be.
static void jobFinish(struct GglDev* d, struct GglProg* p, struct GglLinked* l) {
	// The thread saved what it linked.
	l->name = jobTake(d, l, true);
	finish(d, p, l, d->worker.broken);
}

// Returns the program linked for these specialization constants, linking it the first time or loading it
// from the cache, with its bindings set. Waits for it if it's being linked in the background.
static struct GglLinked* linkedEntry(struct GglDev* d, struct GglProg* p, const uint32_t* specs) {
	struct GglLinked* l = entry(p, specs);
	if (!l) {
		l = start(d, p, specs, false);
	}
	if (l && l->job) {
		jobFinish(d, p, l);
	} else if (l && l->pending) {
		finish(d, p, l, true);
	}
	return l && l->name ? l : NULL;
}

static GLuint linked(struct GglDev* d, struct GglProg* p, const uint32_t* specs) {
	struct GglLinked* l = linkedEntry(d, p, specs);
	return l ? l->name : 0;
}

void gglPrepare(GfxDevice* device, GfxProgram* program, const struct GfxState* state, const struct GfxLayout* layout) {
	(void) layout;
	static const struct GfxState none;
	struct GglDev* d = GGL(device);
	struct GglProg* p = (struct GglProg*) program;
	uint32_t const* specs = (state ? state : &none)->specs;
	// Only a renderer that makes programs ahead of time asks for the driver's threads for them.
	if (d->parallel && !d->parallelAsked) {
		d->gl.MaxShaderCompilerThreadsKHR(0xFFFFFFFFu);
		d->parallelAsked = true;
	}
	if (!entry(p, specs)) {
		start(d, p, specs, true);
	}
}

// A program linked in the background becomes usable here, once the driver says it's done.
bool gglPrepared(GfxDevice* device, GfxProgram* program, const struct GfxState* state, const struct GfxLayout* layout) {
	(void) layout;
	static const struct GfxState none;
	struct GglDev* d = GGL(device);
	struct GglProg* p = (struct GglProg*) program;
	struct GglLinked* l = entry(p, (state ? state : &none)->specs);
	if (!l) {
		return false;
	}
	if (l->job) {
		if (!__atomic_load_n(&l->job->done, __ATOMIC_ACQUIRE)) {
			return false;
		}
		jobFinish(d, p, l);
	} else if (l->pending) {
		GLint done = 0;
		d->gl.GetProgramiv(l->name, GL_COMPLETION_STATUS_KHR, &done);
		if (!done) {
			return false;
		}
		finish(d, p, l, true);
	}
	return l->name != 0;
}

// ---- Passes

void gglPassRestore(struct GglDev* d) {
	d->gl.BindFramebuffer(GL_FRAMEBUFFER, d->passOpen ? d->passFramebuffer : 0);
}

void gglFramebuffersForget(struct GglDev* d, struct GglTex* t) {
	for (int i = 0; i < GGL_FRAMEBUFFERS; ++i) {
		struct GglFramebuffer* f = &d->framebuffers[i];
		bool uses = f->depth == t;
		for (int c = 0; c < GFX_TARGETS_MAX; ++c) {
			uses |= f->colors[c] == t;
		}
		if (f->name && uses) {
			if (d->passOpen && d->passFramebuffer == f->name) {
				d->passOpen = false, d->passPart = false;
			}
			d->gl.DeleteFramebuffers(1, &f->name);
			memset(f, 0, sizeof *f);
		}
	}
}

void gglFramebuffersFree(struct GglDev* d) {
	for (int i = 0; i < GGL_FRAMEBUFFERS; ++i) {
		if (d->framebuffers[i].name) {
			d->gl.DeleteFramebuffers(1, &d->framebuffers[i].name);
		}
	}
	memset(d->framebuffers, 0, sizeof d->framebuffers);
}

static void attach(struct GglDev* d, GLenum attachment, struct GglTex* t) {
	if (t->renderbuffer) {
		d->gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, attachment, GL_RENDERBUFFER, t->renderbuffer);
	} else {
		d->gl.FramebufferTexture2D(GL_FRAMEBUFFER, attachment, GL_TEXTURE_2D, t->name, 0);
	}
}

// Binds the pass's framebuffer and returns it in name. New ones are kept, replacing the one used longest
// ago. Returns false if GL can't draw into the targets together. A framebuffer given whole (gfxGlScreen)
// is used as it is, and only on its own.
static bool framebuffer(struct GglDev* d, const struct GfxPass* pass, GLuint* name) {
	struct GglFramebuffer key = { 0 };
	for (int c = 0; c < GFX_TARGETS_MAX; ++c) {
		key.colors[c] = GGL_TEX(pass->colors[c].texture);
	}
	key.depth = GGL_TEX(pass->depth.texture);
	bool mixed = key.depth && key.depth->given;
	for (int c = 0; c < GFX_TARGETS_MAX; ++c) {
		mixed |= key.colors[c] && key.colors[c]->given && (c || key.depth || key.colors[1]);
	}
	if (mixed) {
		gfxFail(&d->base, "a pass with a framebuffer given whole and other targets");
		return false;
	}
	if (key.colors[0] && key.colors[0]->given) {
		d->gl.BindFramebuffer(GL_FRAMEBUFFER, key.colors[0]->name);
		*name = key.colors[0]->name;
		return true;
	}
	int oldest = 0;
	for (int i = 0; i < GGL_FRAMEBUFFERS; ++i) {
		struct GglFramebuffer* f = &d->framebuffers[i];
		if (f->name && f->depth == key.depth && !memcmp(f->colors, key.colors, sizeof key.colors)) {
			f->used = ++d->framebufferUse;
			d->gl.BindFramebuffer(GL_FRAMEBUFFER, f->name);
			*name = f->name;
			return true;
		}
		if (f->used < d->framebuffers[oldest].used) {
			oldest = i;
		}
	}
	struct GglFramebuffer* f = &d->framebuffers[oldest];
	if (f->name) {
		d->gl.DeleteFramebuffers(1, &f->name);
	}
	*f = key;
	f->used = ++d->framebufferUse;
	d->gl.GenFramebuffers(1, &f->name);
	d->gl.BindFramebuffer(GL_FRAMEBUFFER, f->name);
	GLenum buffers[GFX_TARGETS_MAX];
	int count = 0;
	for (int c = 0; c < GFX_TARGETS_MAX; ++c) {
		buffers[c] = key.colors[c] ? GL_COLOR_ATTACHMENT0 + (GLenum) c : GL_NONE;
		if (key.colors[c]) {
			attach(d, GL_COLOR_ATTACHMENT0 + (GLenum) c, key.colors[c]);
			count = c + 1;
		}
	}
	if (key.depth) {
		attach(d, gfxFormatHasStencil(key.depth->format) ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT, key.depth);
	}
	d->gl.DrawBuffers(count, buffers);
	if (d->gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		gfxFail(&d->base, "a pass's targets GL can't draw into together");
		d->gl.DeleteFramebuffers(1, &f->name);
		memset(f, 0, sizeof *f);
		d->gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
		return false;
	}
	*name = f->name;
	return true;
}

// Returns the first row, as GL counts it, of height rows starting at y. In a flipped pass that's from the
// bottom.
static GLint rowsAt(const struct GglDev* d, GLint y, GLint height) {
	return d->passFlip ? d->passHeight - y - height : y;
}

// Sets GL's scissor to the rectangle within the pass's area. As on Vulkan, nothing outside the area is
// kept.
static void scissorIn(struct GglDev* d, int x, int y, int width, int height) {
	if (d->passPart) {
		int const* a = d->passArea;
		int const x1 = x + width < a[0] + a[2] ? x + width : a[0] + a[2], y1 = y + height < a[1] + a[3] ? y + height : a[1] + a[3];
		x = x > a[0] ? x : a[0], y = y > a[1] ? y : a[1];
		width = x1 > x ? x1 - x : 0, height = y1 > y ? y1 - y : 0;
	}
	d->gl.Scissor(x, rowsAt(d, y, height), width, height);
}

static void viewportAndScissor(struct GglDev* d) {
	d->gl.Viewport(d->viewport[0], rowsAt(d, d->viewport[1], d->viewport[3]), d->viewport[2], d->viewport[3]);
	scissorIn(d, d->scissor[0], d->scissor[1], d->scissor[2], d->scissor[3]);
}

// The name GL takes for a color attachment to discard. The window's own (framebuffer 0) is GL_COLOR.
static GLenum colorAttachment(const struct GfxPass* pass, int c) {
	struct GglTex const* t = GGL_TEX(pass->colors[c].texture);
	return t->given && !t->name ? GL_COLOR : GL_COLOR_ATTACHMENT0 + (GLenum) c;
}

// Takes the targets in off out of the pass framebuffer's draw buffers, or puts them back, so draws leave
// them alone where GL has no color mask for each target. A clear goes to a draw buffer, so they're all put
// back before one, and at the end of the pass.
static void drawBuffersOff(struct GglDev* d, unsigned off) {
	if (off == d->passOff || !d->passFramebuffer) {
		return;
	}
	GLenum buffers[GFX_TARGETS_MAX];
	int count = 0;
	for (int c = 0; c < GFX_TARGETS_MAX; ++c) {
		buffers[c] = d->pass.colors[c].texture && !((off >> c) & 1) ? GL_COLOR_ATTACHMENT0 + (GLenum) c : GL_NONE;
		count = d->pass.colors[c].texture ? c + 1 : count;
	}
	d->gl.DrawBuffers(count, buffers);
	d->passOff = off;
}

void gglBeginPass(GfxDevice* device, const struct GfxPass* pass) {
	struct GglDev* d = GGL(device);
	if (d->passOpen) {
		gglEndPass(device);
	}
	struct GglTex* first = GGL_TEX(pass->colors[0].texture ? pass->colors[0].texture : pass->depth.texture);
	if (!first) {
		gfxFail(device, "a pass with no targets");
		return;
	}
	GLuint name;
	if (!framebuffer(d, pass, &name)) {
		return;
	}
	// A resolve must have one sample and its multisampled target's format and size, and not be an integer
	// format.
	for (int c = 0; c < GFX_TARGETS_MAX; ++c) {
		struct GglTex *r = GGL_TEX(pass->resolves[c]), *t = GGL_TEX(pass->colors[c].texture);
		if (r && (!t || t->samples < 2 || r->samples > 1 || r->format != t->format || gglFormat(t->format).integer || r->width < t->width ||
		          r->height < t->height || (r->usage & GFX_TEXTURE_TRANSIENT))) {
			gfxFail(device, "a resolve is a target of one sample, of its multisampled color target's format (not an integer one) and size");
			return;
		}
	}
	if (d->away) {   // (since gfxGlPresent)
		d->gl.BindVertexArray(d->vertexArray);
		d->away = false;
	}
	d->passOpen = true, d->passFramebuffer = name, d->pass = *pass, d->passOff = 0;
	d->passWidth = first->width, d->passHeight = first->height, d->passFlip = first->bottomUp;
	// The part of the targets the pass works in: all of them, or the part inside its area.
	d->passArea[0] = d->passArea[1] = 0, d->passArea[2] = d->passWidth, d->passArea[3] = d->passHeight;
	d->passPart = false;
	if (pass->area[2] > 0 && pass->area[3] > 0) {
		int const x0 = pass->area[0] > 0 ? pass->area[0] : 0, y0 = pass->area[1] > 0 ? pass->area[1] : 0;
		int const x1 = pass->area[0] + pass->area[2] < d->passWidth ? pass->area[0] + pass->area[2] : d->passWidth;
		int const y1 = pass->area[1] + pass->area[3] < d->passHeight ? pass->area[1] + pass->area[3] : d->passHeight;
		d->passArea[0] = x0, d->passArea[1] = y0, d->passArea[2] = x1 > x0 ? x1 - x0 : 0, d->passArea[3] = y1 > y0 ? y1 - y0 : 0;
		d->passPart = x0 > 0 || y0 > 0 || x1 < d->passWidth || y1 < d->passHeight;
	}
	int const* area = d->passArea;
	// Targets that aren't loaded are discarded first, so a tiler needn't load them, and then cleared.
	GLenum discard[GFX_TARGETS_MAX + 1];
	int discards = 0;
	for (int c = 0; c < GFX_TARGETS_MAX; ++c) {
		if (pass->colors[c].texture && pass->colors[c].load != GFX_LOAD) {
			discard[discards++] = colorAttachment(pass, c);
		}
	}
	if (pass->depth.texture && pass->depth.load != GFX_LOAD) {
		discard[discards++] = gfxFormatHasStencil(GGL_TEX(pass->depth.texture)->format) ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT;
	}
	if (discards && !d->passPart && d->gl.InvalidateFramebuffer) {
		d->gl.InvalidateFramebuffer(GL_FRAMEBUFFER, discards, discard);
	} else if (discards && d->passPart && d->gl.InvalidateSubFramebuffer) {
		d->gl.InvalidateSubFramebuffer(GL_FRAMEBUFFER, discards, discard, area[0], rowsAt(d, area[1], area[3]), area[2], area[3]);
	}
	// Clear only inside the area.
	if (d->passPart) {
		d->gl.Scissor(area[0], rowsAt(d, area[1], area[3]), area[2], area[3]);
	} else {
		d->gl.Disable(GL_SCISSOR_TEST);
	}
	for (int c = 0; c < GFX_TARGETS_MAX; ++c) {
		if (pass->colors[c].texture && pass->colors[c].load == GFX_CLEAR) {
			d->gl.ColorMask(1, 1, 1, 1);
			if (gglFormat(GGL_TEX(pass->colors[c].texture)->format).integer) {
				const float* v = pass->colors[c].clear;
				GLuint const u[4] = { (GLuint) v[0], (GLuint) v[1], (GLuint) v[2], (GLuint) v[3] };
				d->gl.ClearBufferuiv(GL_COLOR, c, u);
			} else {
				d->gl.ClearBufferfv(GL_COLOR, c, pass->colors[c].clear);
			}
		}
	}
	if (pass->depth.texture && pass->depth.load == GFX_CLEAR) {
		d->gl.DepthMask(1);
		if (gfxFormatHasStencil(GGL_TEX(pass->depth.texture)->format)) {
			d->gl.StencilMask(0xFF);
			d->gl.ClearBufferfi(GL_DEPTH_STENCIL, 0, pass->depth.clear[0], (GLint) pass->depth.clear[1]);
		} else {
			d->gl.ClearBufferfv(GL_DEPTH, 0, pass->depth.clear);
		}
	}
	// Mesa's freedreno keeps order between draws that fetch, but in its tiles lets the first of them start
	// before the draws ahead of it that don't fetch have written the target (seen on an Adreno 650).
	if (pass->fetch && d->gl.FramebufferFetchBarrierEXT) {
		d->gl.FramebufferFetchBarrierEXT();
	}
	d->plainDrawn = false;
	d->gl.Enable(GL_SCISSOR_TEST);
	if (d->base.caps.depthZeroToOne) {
		d->gl.ClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
	}
	d->appliedValid = false;
	d->viewport[0] = d->viewport[1] = d->scissor[0] = d->scissor[1] = 0;
	d->viewport[2] = d->scissor[2] = d->passWidth;
	d->viewport[3] = d->scissor[3] = d->passHeight;
	viewportAndScissor(d);
}

void gglEndPass(GfxDevice* device) {
	struct GglDev* d = GGL(device);
	if (!d->passOpen) {
		return;
	}
	// Resolve inside the area, before a discarded multisampled target is lost.
	for (int c = 0; c < GFX_TARGETS_MAX; ++c) {
		if (d->pass.resolves[c]) {
			gglResolveRect(d, GGL_TEX(d->pass.resolves[c]), GGL_TEX(d->pass.colors[c].texture), d->passArea);
		}
	}
	GLenum discard[GFX_TARGETS_MAX + 1];
	int discards = 0;
	for (int c = 0; c < GFX_TARGETS_MAX; ++c) {
		if (d->pass.colors[c].texture && d->pass.colors[c].discard) {
			discard[discards++] = colorAttachment(&d->pass, c);
		}
	}
	if (d->pass.depth.texture && d->pass.depth.discard) {
		discard[discards++] = gfxFormatHasStencil(GGL_TEX(d->pass.depth.texture)->format) ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT;
	}
	if (discards && d->gl.InvalidateFramebuffer) {
		d->gl.InvalidateFramebuffer(GL_FRAMEBUFFER, discards, discard);
	}
	// The framebuffer is kept for later passes, which start with all their draw buffers.
	drawBuffersOff(d, 0);
	if (d->base.caps.depthZeroToOne) {
		d->gl.ClipControl(GL_LOWER_LEFT, GL_NEGATIVE_ONE_TO_ONE);
	}
	d->passOpen = false, d->passPart = false;
	d->gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
}

void gglViewport(GfxDevice* device, float x, float y, float width, float height) {
	struct GglDev* d = GGL(device);
	d->viewport[0] = (GLint) (x + 0.5f), d->viewport[1] = (GLint) (y + 0.5f);
	d->viewport[2] = (GLint) (width + 0.5f), d->viewport[3] = (GLint) (height + 0.5f);
	d->gl.Viewport(d->viewport[0], rowsAt(d, d->viewport[1], d->viewport[3]), d->viewport[2], d->viewport[3]);
}

void gglScissor(GfxDevice* device, int x, int y, int width, int height) {
	struct GglDev* d = GGL(device);
	// Match Vulkan: keep what's left of it past 0, and nothing if none is left. GL takes no negative size,
	// and would keep its old scissor and draw there.
	if (x < 0) {
		width += x, x = 0;
	}
	if (y < 0) {
		height += y, y = 0;
	}
	width = width > 0 ? width : 0, height = height > 0 ? height : 0;
	d->scissor[0] = x, d->scissor[1] = y, d->scissor[2] = width, d->scissor[3] = height;
	scissorIn(d, x, y, width, height);
}

void gglBlendColor(GfxDevice* device, const float color[4]) {
	struct GglDev* d = GGL(device);
	memcpy(d->blendColor, color, sizeof d->blendColor);
	d->gl.BlendColor(color[0], color[1], color[2], color[3]);
}

void gglStencilReference(GfxDevice* device, int reference) {
	struct GglDev* d = GGL(device);
	d->stencilReference = reference;
}

void gglDepthBias(GfxDevice* device, float constant, float slope) {
	struct GglDev* d = GGL(device);
	d->depthBias[0] = constant, d->depthBias[1] = slope;
	d->gl.PolygonOffset(slope, constant);
}

void gglClearRect(GfxDevice* device, int target, int x, int y, int width, int height, const float value[4]) {
	struct GglDev* d = GGL(device);
	if (!d->passOpen) {
		gfxFail(device, "a clear outside a pass");
		return;
	}
	scissorIn(d, x, y, width, height);
	if (target == GFX_CLEAR_STENCIL) {
		struct GglTex* t = GGL_TEX(d->pass.depth.texture);
		if (!t || !gfxFormatHasStencil(t->format)) {
			gfxFail(device, "a stencil clear of a pass with no stencil");
		} else {
			GLint const stencil = (GLint) value[1];
			d->gl.StencilMask(0xFF);
			d->gl.ClearBufferiv(GL_STENCIL, 0, &stencil);
		}
	} else if (target < 0) {
		struct GglTex* t = GGL_TEX(d->pass.depth.texture);
		d->gl.DepthMask(1);
		if (t && gfxFormatHasStencil(t->format)) {
			d->gl.StencilMask(0xFF);
			d->gl.ClearBufferfi(GL_DEPTH_STENCIL, 0, value[0], (GLint) value[1]);
		} else if (t) {
			d->gl.ClearBufferfv(GL_DEPTH, 0, value);
		}
	} else if (target < GFX_TARGETS_MAX && d->pass.colors[target].texture) {
		d->gl.ColorMask(1, 1, 1, 1);
		drawBuffersOff(d, 0);
		if (gglFormat(GGL_TEX(d->pass.colors[target].texture)->format).integer) {
			GLuint const u[4] = { (GLuint) value[0], (GLuint) value[1], (GLuint) value[2], (GLuint) value[3] };
			d->gl.ClearBufferuiv(GL_COLOR, target, u);
		} else {
			d->gl.ClearBufferfv(GL_COLOR, target, value);
		}
		// Written without fetching, as a plain draw does (fetchOrder).
		d->plainDrawn = true;
	}
	scissorIn(d, d->scissor[0], d->scissor[1], d->scissor[2], d->scissor[3]);
	d->appliedValid = false;
}

// ---- What draws and dispatches use

void gglUse(GfxDevice* device, GfxProgram* program, const struct GfxState* state) {
	struct GglDev* d = GGL(device);
	d->program = (struct GglProg*) program;
	d->state = *state;
}

void gglConstants(GfxDevice* device, const void* data, int size) {
	struct GglDev* d = GGL(device);
	if (size < 0 || size > GFX_CONSTANTS_MAX) {
		gfxFail(device, "%d bytes of push constants, more than %d", size, GFX_CONSTANTS_MAX);
		return;
	}
	memcpy(d->constants, data, (size_t) size);
	d->pushSent = false;
}

void gglBindBuffer(GfxDevice* device, int binding, GfxRef ref, size_t size) {
	struct GglDev* d = GGL(device);
	d->slots[binding].ref = ref, d->slots[binding].size = size;
}

void gglBindTexture(GfxDevice* device, int binding, GfxTexture* texture, struct GfxSampler sampler) {
	struct GglDev* d = GGL(device);
	d->slots[binding].texture = GGL_TEX(texture), d->slots[binding].sampler = sampler;
}

void gglBindStorageTexture(GfxDevice* device, int binding, GfxTexture* texture) {
	GGL(device)->slots[binding].texture = GGL_TEX(texture);
}

void gglBindVertices(GfxDevice* device, GfxRef ref) {
	GGL(device)->vertices = ref;
}

void gglBindIndices(GfxDevice* device, GfxRef ref, bool wide) {
	struct GglDev* d = GGL(device);
	d->indices = ref, d->wideIndices = wide;
}

static const GLenum blendFactors[] = {
	GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
	GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_COLOR, GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA,
	GL_SRC_ALPHA_SATURATE,
};
static const GLenum blendOps[] = { GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX };
static const GLenum stencilOps[] = { GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP };
static const GLenum topologies[] = { GL_TRIANGLES, GL_TRIANGLE_STRIP, GL_TRIANGLE_FAN, GL_LINES, GL_LINE_STRIP, GL_POINTS };

static void toggle(struct GglDev* d, GLenum what, bool on) {
	if (on) {
		d->gl.Enable(what);
	} else {
		d->gl.Disable(what);
	}
}

// Sets the fixed state from the state and the pass: what differs from the last state applied, or all of
// it when that isn't what GL has. Depth and stencil are only on when the pass has targets for them (the
// same ones for all of a pass, which starts with nothing applied).
static void applyState(struct GglDev* d) {
	struct GfxState const *s = &d->state, *was = &d->applied;
	bool const all = !d->appliedValid;
	struct GglTex* depthTarget = GGL_TEX(d->pass.depth.texture);
	bool const depth = depthTarget && s->depthTest;
	bool const canStencil = depthTarget && gfxFormatHasStencil(depthTarget->format);
	if (all || s->cull != was->cull) {
		toggle(d, GL_CULL_FACE, s->cull != GFX_CULL_NONE);
		if (s->cull != GFX_CULL_NONE) {
			d->gl.CullFace(s->cull == GFX_CULL_FRONT ? GL_FRONT : GL_BACK);
		}
	}
	// Reversed in a flipped pass, because flipping reverses the triangles' winding too.
	if (all || s->clockwise != was->clockwise) {
		d->gl.FrontFace(s->clockwise != d->passFlip ? GL_CW : GL_CCW);
	}
	if (all || s->depthTest != was->depthTest || s->depthCompare != was->depthCompare || s->depthWrite != was->depthWrite) {
		if (all || s->depthTest != was->depthTest) {
			toggle(d, GL_DEPTH_TEST, depth);
		}
		if (depth) {
			d->gl.DepthFunc(GL_NEVER + s->depthCompare);
		}
		d->gl.DepthMask(depth && s->depthWrite);
	}
	if (all || s->depthBias != was->depthBias) {
		toggle(d, GL_POLYGON_OFFSET_FILL, s->depthBias);
	}
	if (all || s->blend != was->blend) {
		toggle(d, GL_BLEND, s->blend);
	}
	if (s->blend) {
		// (they aren't sent while blending is off, so the state from before that isn't what GL has)
		if (all || !was->blend || s->colorSrc != was->colorSrc || s->colorDst != was->colorDst || s->alphaSrc != was->alphaSrc || s->alphaDst != was->alphaDst) {
			d->gl.BlendFuncSeparate(blendFactors[s->colorSrc], blendFactors[s->colorDst], blendFactors[s->alphaSrc], blendFactors[s->alphaDst]);
		}
		if (all || !was->blend || s->colorOp != was->colorOp || s->alphaOp != was->alphaOp) {
			d->gl.BlendEquationSeparate(blendOps[s->colorOp], blendOps[s->alphaOp]);
		}
	}
	if (all || s->noWrite != was->noWrite || s->noTargets != was->noTargets) {
		GLboolean const r = !(s->noWrite & GFX_NO_RED), g = !(s->noWrite & GFX_NO_GREEN), b = !(s->noWrite & GFX_NO_BLUE), a = !(s->noWrite & GFX_NO_ALPHA);
		if (d->gl.ColorMaski) {
			for (int c = 0; c < GFX_TARGETS_MAX; ++c) {
				bool const on = d->pass.colors[c].texture && !((s->noTargets >> c) & 1);
				if (d->pass.colors[c].texture) {
					d->gl.ColorMaski((GLuint) c, on && r, on && g, on && b, on && a);
				}
			}
		} else {
			d->gl.ColorMask(r, g, b, a);
			drawBuffersOff(d, s->noTargets & ((1u << GFX_TARGETS_MAX) - 1));
		}
	}
	if (all || s->stencil != was->stencil) {
		toggle(d, GL_STENCIL_TEST, canStencil && s->stencil);
	}
	if (canStencil && s->stencil) {
		if (all || !was->stencil || s->stencilCompare != was->stencilCompare || s->stencilRead != was->stencilRead || d->stencilReference != d->appliedReference) {
			d->gl.StencilFunc(GL_NEVER + s->stencilCompare, d->stencilReference, s->stencilRead);
			d->appliedReference = d->stencilReference;
		}
		if (all || !was->stencil || s->stencilFail != was->stencilFail || s->stencilDepthFail != was->stencilDepthFail || s->stencilPass != was->stencilPass) {
			d->gl.StencilOp(stencilOps[s->stencilFail], stencilOps[s->stencilDepthFail], stencilOps[s->stencilPass]);
		}
		if (all || !was->stencil || s->stencilWrite != was->stencilWrite) {
			d->gl.StencilMask(s->stencilWrite);
		}
	}
}

static const struct {
	GLint size;
	GLenum type;
	bool integer, normalized;
} attributeFormats[] = {
	[GFX_FLOAT] = { 1, GL_FLOAT, false, false },          [GFX_FLOAT2] = { 2, GL_FLOAT, false, false },
	[GFX_FLOAT3] = { 3, GL_FLOAT, false, false },         [GFX_FLOAT4] = { 4, GL_FLOAT, false, false },
	[GFX_UBYTE4] = { 4, GL_UNSIGNED_BYTE, false, true },  [GFX_UBYTE4_UINT] = { 4, GL_UNSIGNED_BYTE, true, false },
	[GFX_SHORT2] = { 2, GL_SHORT, true, false },          [GFX_USHORT2] = { 2, GL_UNSIGNED_SHORT, true, false },
	[GFX_INT] = { 1, GL_INT, true, false },               [GFX_INT2] = { 2, GL_INT, true, false },
	[GFX_INT4] = { 4, GL_INT, true, false },              [GFX_UINT] = { 1, GL_UNSIGNED_INT, true, false },
	[GFX_UINT2] = { 2, GL_UNSIGNED_INT, true, false },    [GFX_UINT4] = { 4, GL_UNSIGNED_INT, true, false },
};

// Enables the attributes in the mask and disables the rest.
static void attributesEnabled(struct GglDev* d, unsigned enabled) {
	for (unsigned l = 0; l < 16; ++l) {
		if ((enabled ^ d->enabledAttributes) & 1u << l) {
			enabled & 1u << l ? d->gl.EnableVertexAttribArray(l) : d->gl.DisableVertexAttribArray(l);
		}
	}
	d->enabledAttributes = enabled;
}

// Sets up the vertex buffer's attributes, starting first vertices in (for a base vertex GL can't take).
// With vertex attribute binding, the formats are only set when the state's layout changes, and a draw
// only binds where its vertices are, when that changes. Otherwise every attribute's pointer is set again.
static void attributes(struct GglDev* d, int first) {
	struct GfxState const* s = &d->state;
	struct GglBuf* b = GGL_BUF(d->vertices.buffer);
	if (b) {
		gglSendShared(d, b);
	}
	if (d->vertexBinding) {
		if (!d->formatsSet || d->formatStride != s->stride || memcmp(d->formats, s->attributes, sizeof d->formats)) {
			unsigned enabled = 0;
			for (int i = 0; i < GFX_ATTRIBUTES_MAX; ++i) {
				struct GfxVertexAttribute const a = s->attributes[i];
				if (a.format == GFX_ATTRIBUTE_NONE || a.format > GFX_UINT4) {
					continue;
				}
				if (attributeFormats[a.format].integer) {
					d->gl.VertexAttribIFormat(a.location, attributeFormats[a.format].size, attributeFormats[a.format].type, a.offset);
				} else {
					d->gl.VertexAttribFormat(a.location, attributeFormats[a.format].size, attributeFormats[a.format].type,
					                         attributeFormats[a.format].normalized, a.offset);
				}
				d->gl.VertexAttribBinding(a.location, 0);
				enabled |= 1u << a.location;
			}
			attributesEnabled(d, enabled);
			memcpy(d->formats, s->attributes, sizeof d->formats);
			d->formatStride = s->stride, d->formatsSet = true;
			// The stride is part of the buffer binding, so bind it again.
			d->vertexBuffer = 0;
		}
		GLintptr base = 0;
		GLuint const name = b ? gglBufferAt(b, d->vertices.offset, &base) : 0;
		GLintptr const offset = base + (GLintptr) ((size_t) first * s->stride);
		if (b && (d->vertexBuffer != name || d->vertexOffset != offset)) {
			d->gl.BindVertexBuffer(0, name, offset, s->stride);
			d->vertexBuffer = name, d->vertexOffset = offset;
		}
		return;
	}
	unsigned enabled = 0;
	GLintptr base = 0;
	if (b) {
		d->gl.BindBuffer(GL_ARRAY_BUFFER, gglBufferAt(b, d->vertices.offset, &base));
	}
	for (int i = 0; b && i < GFX_ATTRIBUTES_MAX; ++i) {
		struct GfxVertexAttribute const a = s->attributes[i];
		if (a.format == GFX_ATTRIBUTE_NONE || a.format > GFX_UINT4) {
			continue;
		}
		const void* at = (const void*) (base + (GLintptr) (a.offset + (size_t) first * s->stride));
		if (attributeFormats[a.format].integer) {
			d->gl.VertexAttribIPointer(a.location, attributeFormats[a.format].size, attributeFormats[a.format].type, s->stride, at);
		} else {
			d->gl.VertexAttribPointer(a.location, attributeFormats[a.format].size, attributeFormats[a.format].type, attributeFormats[a.format].normalized,
			                          s->stride, at);
		}
		enabled |= 1u << a.location;
	}
	attributesEnabled(d, enabled);
}

// ---- What GL has bound

void gglBindingsForget(struct GglDev* d) {
	memset(d->unitTexture, 0, sizeof d->unitTexture);
	memset(d->unitSampler, 0, sizeof d->unitSampler);
	memset(d->ranges, 0, sizeof d->ranges);
	d->activeUnit = -1;
	d->formatsSet = false;
	d->vertexBuffer = 0;
}

void gglBindingsForgetTexture(struct GglDev* d, GLuint name) {
	for (int u = 0; u < GFX_BINDINGS_MAX; ++u) {
		if (d->unitTexture[u] == name) {
			d->unitTexture[u] = 0;
		}
	}
}

void gglBindingsForgetBuffer(struct GglDev* d, GLuint name) {
	for (int i = 0; i <= GFX_BINDINGS_MAX; ++i) {
		if (d->ranges[i].buffer == name) {
			d->ranges[i].buffer = 0;
		}
	}
	if (d->vertexBuffer == name) {
		d->vertexBuffer = 0;
	}
}

// A buffer or stream block going away stops being what the next draws use, as on Vulkan. A draw that
// binds no vertices still looks at the vertex buffer, and the push constants are only streamed again
// when they change, so either could otherwise reach freed memory.
void gglRefsForget(struct GglDev* d, const struct GglBuf* b) {
	const GfxBuffer* const buffer = (const GfxBuffer*) b;
	for (int i = 0; i < GFX_BINDINGS_MAX; ++i) {
		if (d->slots[i].ref.buffer == buffer) {
			d->slots[i].ref = (GfxRef) { 0 };
			d->slots[i].size = 0;
		}
	}
	if (d->vertices.buffer == buffer) {
		d->vertices = (GfxRef) { 0 };
	}
	if (d->indices.buffer == buffer) {
		d->indices = (GfxRef) { 0 };
	}
	if (d->pushRef.buffer == buffer) {
		d->pushRef = (GfxRef) { 0 };
		d->pushSent = false;
	}
}

void gglTextureBound(struct GglDev* d, GLuint name) {
	if (d->activeUnit >= 0) {
		d->unitTexture[d->activeUnit] = name;
	} else {
		memset(d->unitTexture, 0, sizeof d->unitTexture);
	}
}

// Binds a unit's texture and sampler unless they're already bound.
static void unitBind(struct GglDev* d, int unit, GLuint texture, GLuint sampler) {
	if (d->unitTexture[unit] != texture) {
		if (d->activeUnit != unit) {
			d->gl.ActiveTexture(GL_TEXTURE0 + (GLenum) unit);
			d->activeUnit = unit;
		}
		d->gl.BindTexture(GL_TEXTURE_2D, texture);
		d->unitTexture[unit] = texture;
	}
	if (d->unitSampler[unit] != sampler) {
		d->gl.BindSampler((GLuint) unit, sampler);
		d->unitSampler[unit] = sampler;
	}
}

// Binds a buffer's range at a binding point unless it's already bound there. GFX_BINDINGS_MAX is the
// push constants' point.
static void rangeBind(struct GglDev* d, int point, GLenum target, GLuint buffer, GLintptr offset, GLsizeiptr size) {
	struct GglRange* r = &d->ranges[point];
	if (r->target != target || r->buffer != buffer || r->offset != offset || r->size != size) {
		d->gl.BindBufferRange(target, (GLuint) (point == GFX_BINDINGS_MAX ? GGL_PUSH_BINDING : point), buffer, offset, size);
		*r = (struct GglRange) { target, buffer, offset, size };
	}
}

// Gets ready for a draw or dispatch. Uses the program for the state's constants, sends the streams, and
// binds the textures, buffers and push constants. For a draw it also sets the fixed state.
static bool ready(struct GglDev* d, bool compute) {
	struct GglProg* p = d->program;
	if (!p || p->compute != compute) {
		gfxFail(&d->base, compute ? "a dispatch with no compute program" : "a draw with no vertex and fragment program");
		return false;
	}
	if (!compute && !d->passOpen) {
		gfxFail(&d->base, "a draw outside a pass");
		return false;
	}
	struct GglLinked* const l = linkedEntry(d, p, d->state.specs);
	if (!l) {
		return false;
	}
	if (l->name != d->usedProgram) {
		d->gl.UseProgram(l->name);
		d->usedProgram = l->name;
	}
	if (!compute) {
		flipSet(d, l);
	}
	if (p->push && !d->pushSent) {
		void* at = gglStream(&d->base, GFX_CONSTANTS_MAX, (size_t) d->uniformAlign, &d->pushRef);
		if (!at) {
			return false;
		}
		memcpy(at, d->constants, GFX_CONSTANTS_MAX);
		d->pushSent = true;
	}
	gglSync(d);
	if (p->push) {
		GLintptr at;
		GLuint const name = gglBufferAt(GGL_BUF(d->pushRef.buffer), d->pushRef.offset, &at);
		rangeBind(d, GFX_BINDINGS_MAX, GL_UNIFORM_BUFFER, name, at, GFX_CONSTANTS_MAX);
	}
	for (int b = 0; b < GFX_BINDINGS_MAX; ++b) {
		struct GglTex* t = d->slots[b].texture;
		struct GglBuf* buffer = GGL_BUF(d->slots[b].ref.buffer);
		switch (p->bindings[b]) {
		case GFX_BIND_TEXTURE:
			if (!t && !(t = d->dummy)) {
				gfxFail(&d->base, "%s's binding %d has no texture", p->name, b);
				return false;
			}
			gglZeroed(t);
			t->sampled = d->flushes + 1;
			{
				// An integer texture is never filtered, because GL won't sample one that is.
				struct GfxSampler const s = d->slots[b].sampler;
				int const filter = gglFormat(t->format).integer ? GFX_NEAREST : s.filter == GFX_LINEAR;
				int const u = s.wrapU < 3 ? s.wrapU : 0, v = s.wrapV < 3 ? s.wrapV : 0;
				GLuint sampler = d->samplers[filter][u][v];
				if (d->otherSamplers[filter][u][v] && d->unitTexture[b] == t->name && d->unitSampler[b] == sampler) {
					sampler = d->otherSamplers[filter][u][v];
				}
				unitBind(d, b, t->name, sampler);
			}
			break;
		case GFX_BIND_UNIFORM:
		case GFX_BIND_STORAGE:
			if (!buffer) {
				gfxFail(&d->base, "%s's binding %d has no buffer", p->name, b);
				return false;
			}
			gglSendShared(d, buffer);
			{
				GLintptr at;
				GLuint const name = gglBufferAt(buffer, d->slots[b].ref.offset, &at);
				rangeBind(d, b, p->bindings[b] == GFX_BIND_UNIFORM ? GL_UNIFORM_BUFFER : GL_SHADER_STORAGE_BUFFER, name, at, (GLsizeiptr) d->slots[b].size);
			}
			break;
		case GFX_BIND_STORAGE_TEXTURE:
			if (!t || !d->gl.BindImageTexture) {
				gfxFail(&d->base, "%s's binding %d has no storage texture", p->name, b);
				return false;
			}
			d->gl.BindImageTexture((GLuint) b, t->name, 0, 0, 0, GL_READ_WRITE, gglFormat(t->format).internal);
			break;
		default:
			break;
		}
	}
	if (!compute && (!d->appliedValid || (d->state.stencil && d->stencilReference != d->appliedReference) || memcmp(&d->applied, &d->state, sizeof d->state))) {
		applyState(d);
		d->applied = d->state;
		d->appliedValid = true;
	}
	return true;
}

// Makes storage a program wrote visible to what comes after it, as the barriers gfx records between kinds
// of work do on Vulkan.
static void afterStores(struct GglDev* d) {
	struct GglProg* p = d->program;
	for (int b = 0; d->gl.MemoryBarrier && b < GFX_BINDINGS_MAX; ++b) {
		if (p->bindings[b] == GFX_BIND_STORAGE || p->bindings[b] == GFX_BIND_STORAGE_TEXTURE) {
			d->gl.MemoryBarrier(GL_ALL_BARRIER_BITS);
			return;
		}
	}
}

// Mesa's freedreno lets a draw that fetches start before a draw ahead of it that doesn't has written the
// target, and it then reads old pixels, different ones each run (seen on an Adreno 650 and 740). So the
// barrier goes before the first draw that fetches after one that doesn't.
static void fetchOrder(struct GglDev* d) {
	if (!d->fetchBarriers || !d->pass.fetch) {
		return;
	}
	bool fetches = false;
	for (int b = 0; !d->state.noFetch && b < GFX_BINDINGS_MAX; ++b) {
		fetches |= d->program->bindings[b] == GFX_BIND_TARGET;
	}
	if (fetches && d->plainDrawn) {
		d->gl.FramebufferFetchBarrierEXT();
	}
	d->plainDrawn = !fetches;
}

void gglDraw(GfxDevice* device, int vertices, int first) {
	struct GglDev* d = GGL(device);
	if (!ready(d, false)) {
		return;
	}
	attributes(d, 0);
	fetchOrder(d);
	d->gl.DrawArrays(topologies[d->state.topology < 6 ? d->state.topology : 0], first, vertices);
	afterStores(d);
}

void gglDrawIndexed(GfxDevice* device, int indices, int first, int vertexOffset) {
	struct GglDev* d = GGL(device);
	struct GglBuf* b = GGL_BUF(d->indices.buffer);
	if (!b) {
		gfxFail(device, "an indexed draw with no indices");
		return;
	}
	if (!ready(d, false)) {
		return;
	}
	bool const base = vertexOffset && d->baseVertex;
	if (vertexOffset < 0 && !base) {
		gfxFail(device, "a draw from %d vertices back, which GL %d.%d can't", -vertexOffset, d->version / 10, d->version % 10);
		return;
	}
	attributes(d, base ? 0 : vertexOffset);
	gglSendShared(d, b);
	GLintptr from;
	d->gl.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, gglBufferAt(b, d->indices.offset, &from));
	size_t const size = d->wideIndices ? 4 : 2;
	const void* at = (const void*) (from + (GLintptr) ((size_t) first * size));
	GLenum const mode = topologies[d->state.topology < 6 ? d->state.topology : 0], type = d->wideIndices ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
	fetchOrder(d);
	if (base) {
		d->gl.DrawElementsBaseVertex(mode, indices, type, at, vertexOffset);
	} else {
		d->gl.DrawElements(mode, indices, type, at);
	}
	afterStores(d);
}

void gglDispatch(GfxDevice* device, int x, int y, int z) {
	struct GglDev* d = GGL(device);
	if (!d->compute) {
		gfxFail(device, "a dispatch, which needs GLES 3.1 or GL 4.3");
		return;
	}
	if (!ready(d, true)) {
		return;
	}
	d->gl.DispatchCompute((GLuint) x, (GLuint) y, (GLuint) z);
	d->gl.MemoryBarrier(GL_ALL_BARRIER_BITS);
}
