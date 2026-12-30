/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The memory a recompiler writes its code into. On macOS it's mapped with MAP_JIT, which Apple Silicon
 * asks for, and there a thread may write to it or run it, not both: codeMemWrite() before writing or
 * patching code and codeMemRun() once done, on whichever thread does it (the pairs may be nested).
 * codeMemFlush() goes after writing and before running, as __builtin___clear_cache, which iOS doesn't
 * link. Elsewhere these are mmap's usual flags, nothing, and __builtin___clear_cache. */
#ifndef ARQULATORS_CODEMEM_H
#define ARQULATORS_CODEMEM_H

#ifdef __APPLE__
#include <TargetConditionals.h>
#include <libkern/OSCacheControl.h>
#endif

// For mmap, with PROT_READ | PROT_WRITE | PROT_EXEC.
#if defined(__APPLE__) && TARGET_OS_OSX
#define CODEMEM_FLAGS MAP_PRIVATE | MAP_ANONYMOUS | MAP_JIT
#else
#define CODEMEM_FLAGS MAP_PRIVATE | MAP_ANONYMOUS
#endif

#if defined(__APPLE__) && TARGET_OS_OSX && defined(__aarch64__)
#include <pthread.h>

// How deep this thread is in writing: one count for the whole library, whichever files include this.
__attribute__((weak, visibility("hidden"))) __thread int codeMemDepth;

static inline void codeMemWrite(void)
{
	if (!codeMemDepth++) {
		pthread_jit_write_protect_np(0);
	}
}

static inline void codeMemRun(void)
{
	if (!--codeMemDepth) {
		pthread_jit_write_protect_np(1);
	}
}
#else
#define codeMemWrite()
#define codeMemRun()
#endif

#ifdef __APPLE__
static inline void codeMemFlush(void* start, void* end)
{
	sys_icache_invalidate(start, (size_t) ((char*) end - (char*) start));
}
#else
#define codeMemFlush __builtin___clear_cache
#endif

#endif
