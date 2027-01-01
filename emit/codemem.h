/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The memory a recompiler writes its code into. On macOS it's mapped with MAP_JIT, which Apple Silicon
 * asks for, and there a thread may write to it or run it, not both: codeMemWrite() before writing or
 * patching code and codeMemRun() once done, on whichever thread does it (the pairs may be nested).
 * codeMemFlush() goes after writing and before running, as __builtin___clear_cache, which iOS doesn't
 * link. Elsewhere these are mmap's usual flags, nothing, and __builtin___clear_cache.
 *
 * Where a process isn't allowed code memory, CODEMEM_FLAGS makes mmap fail and the pairs do nothing. */
#ifndef ARQULATORS_CODEMEM_H
#define ARQULATORS_CODEMEM_H

#ifdef __APPLE__
#include <TargetConditionals.h>
#include <libkern/OSCacheControl.h>
#endif

#if defined(__APPLE__) && TARGET_OS_OSX && defined(__aarch64__)
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>

// Asked once for the whole library: 0 not yet, 1 code memory may be used, -1 it may not.
__attribute__((weak, visibility("hidden"))) int codeMemState;

/* A hardened process without the entitlement for it can't have code memory, but mmap may still give it
 * MAP_JIT (with a library that has only the linker's signature), and then the first write traps. So the
 * process's own signature is read. Security and CoreFoundation are looked up here: a core needn't link
 * them, and their headers' names (Point, Rect, Style) stay out of it. If it can't be read, the answer is
 * yes, as without this. */
static inline int codeMemAsk(void)
{
	void* security = dlopen("/System/Library/Frameworks/Security.framework/Security", RTLD_LAZY);
	void* cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY);
	if (!security || !cf) {
		return 1;
	}
	int (*copySelf)(uint32_t, const void**) = (int (*)(uint32_t, const void**)) dlsym(security, "SecCodeCopySelf");
	int (*copyInfo)(const void*, uint32_t, const void**) = (int (*)(const void*, uint32_t, const void**)) dlsym(security, "SecCodeCopySigningInformation");
	const void* (*get)(const void*, const void*) = (const void* (*)(const void*, const void*)) dlsym(cf, "CFDictionaryGetValue");
	unsigned char (*number)(const void*, long, void*) = (unsigned char (*)(const void*, long, void*)) dlsym(cf, "CFNumberGetValue");
	const void* (*string)(const void*, const char*, uint32_t) = (const void* (*)(const void*, const char*, uint32_t)) dlsym(cf, "CFStringCreateWithCString");
	void (*release)(const void*) = (void (*)(const void*)) dlsym(cf, "CFRelease");
	const void** flagsKey = (const void**) dlsym(security, "kSecCodeInfoFlags");
	const void** entitlementsKey = (const void**) dlsym(security, "kSecCodeInfoEntitlementsDict");
	const void** yes = (const void**) dlsym(cf, "kCFBooleanTrue");
	const void* self = 0;
	const void* info = 0;
	int allowed = 1;
	if (copySelf && copyInfo && get && number && string && release && flagsKey && entitlementsKey && yes && !copySelf(0, &self) &&
	    !copyInfo(self, 1u << 2 /* kSecCSRequirementInformation: the entitlements */, &info)) {
		uint32_t flags = 0;
		const void* n = get(info, *flagsKey);
		if (n && number(n, 3 /* kCFNumberSInt32Type */, &flags) && (flags & 0x10000 /* kSecCodeSignatureRuntime */)) {
			const void* entitlements = get(info, *entitlementsKey);
			// Any of the first three allows it; with the last, pthread_jit_write_protect_np may not be used.
			static const char* const names[4] = { "com.apple.security.cs.allow-jit", "com.apple.security.cs.allow-unsigned-executable-memory",
				"com.apple.security.cs.disable-executable-page-protection", "com.apple.security.cs.jit-write-allowlist" };
			int has[4] = { 0 };
			for (int i = 0; entitlements && i < 4; i++) {
				const void* name = string(0, names[i], 0x08000100 /* kCFStringEncodingUTF8 */);
				if (name) {
					has[i] = get(entitlements, name) == *yes;
					release(name);
				}
			}
			allowed = (has[0] || has[1] || has[2]) && !has[3];
		}
	}
	if (info) {
		release(info);
	}
	if (self) {
		release(self);
	}
	return allowed;
}

static inline int codeMemAllowed(void)
{
	int state = __atomic_load_n(&codeMemState, __ATOMIC_RELAXED);
	if (!state) {
		state = codeMemAsk() ? 1 : -1;
		__atomic_store_n(&codeMemState, state, __ATOMIC_RELAXED);
	}
	return state > 0;
}
#endif

// For mmap, with PROT_READ | PROT_WRITE | PROT_EXEC. Where code memory isn't allowed they name neither
// MAP_PRIVATE nor MAP_SHARED, so mmap fails (EINVAL).
#if defined(__APPLE__) && TARGET_OS_OSX && defined(__aarch64__)
#define CODEMEM_FLAGS (codeMemAllowed() ? MAP_PRIVATE | MAP_ANONYMOUS | MAP_JIT : 0)
#elif defined(__APPLE__) && TARGET_OS_OSX
#define CODEMEM_FLAGS MAP_PRIVATE | MAP_ANONYMOUS | MAP_JIT
#else
#define CODEMEM_FLAGS MAP_PRIVATE | MAP_ANONYMOUS
#endif

#if defined(__APPLE__) && TARGET_OS_OSX && defined(__aarch64__)
// How deep this thread is in writing: one count for the whole library, whichever files include this.
__attribute__((weak, visibility("hidden"))) __thread int codeMemDepth;

static inline void codeMemWrite(void)
{
	if (!codeMemDepth++ && codeMemAllowed()) {
		pthread_jit_write_protect_np(0);
	}
}

static inline void codeMemRun(void)
{
	if (!--codeMemDepth && codeMemAllowed()) {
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
