/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// A gfx device that leaves the driver's work to a thread of its own. Calls are written down, with the data
// they're given, and the thread makes them on a real device in the same order. So a renderer that works out
// its drawing on the emulator's thread doesn't wait for the driver, and draws exactly what it would have.
//
// It's used like any other device, by one thread, with these differences:
// - What gfxStream gives must be written before the next call other than gfxStream, as the thread may take it
//   from then on.
// - gfxReadbackWait, gfxMapBuffer, gfxCreateProgram, gfxPrepared, gfxTimerTake, gfxMemoryUse and gfxFinish
//   wait for the thread.
// - A texture that can't be made is only found out later: the log says so, and what uses it isn't drawn.
// - gfxFlush waits while the thread is more than a turn behind.
// - Calls of one backend only (gfx-gl.h, gfx-vulkan.h) need the real device: see gfxThreadRun.

#pragma once

#include "gfx.h"

struct GfxThreadOptions {
	// Both run on the thread. make gives the real device, with its context current there, or NULL with the
	// reason in error. drop destroys it.
	GfxDevice* (*make)(void* user, char* error, size_t errorSize);
	void (*drop)(void* user, GfxDevice* device);
	void* user;
};

// Returns NULL with the reason in error when make does, or when there's no thread to be had.
GfxDevice* gfxThreadCreate(const struct GfxThreadOptions* options, char* error, size_t errorSize);

// Runs what on the thread with the real device, after everything called so far, and waits for it.
void gfxThreadRun(GfxDevice* device, void (*what)(GfxDevice* real, void* arg), void* arg);
// The same without waiting. It gets a copy of arg, of size bytes.
void gfxThreadPost(GfxDevice* device, void (*what)(GfxDevice* real, void* arg), const void* arg, size_t size);

// The real texture behind one of the device's. Only for the thread, so inside what gfxThreadRun runs.
GfxTexture* gfxThreadTexture(GfxTexture* texture);
// A texture of the device with nothing behind it until gfxThreadTextureSet, on the thread, puts a real one
// there (a frontend's picture, for example). gfxDestroyTexture destroys both, if there's a real one then.
GfxTexture* gfxThreadTextureEmpty(GfxDevice* device);
void gfxThreadTextureSet(GfxTexture* texture, GfxTexture* real);
