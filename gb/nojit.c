/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "jit.h"

// The recompiler's entry points on a host it has no backend for: the interpreter runs.
#if !GB_JIT_BACKEND

bool gbJitInit(struct GB* gb) {
	(void) gb;
	return false;
}

void gbJitDeinit(struct GB* gb) {
	(void) gb;
}

void gbJitRunLoop(struct GB* gb, uint32_t until) {
	(void) gb;
	(void) until;
}

void gbJitSetInterpreter(struct GB* gb, bool interpret) {
	(void) gb;
	(void) interpret;
}

void gbJitSetBlocks(struct GB* gb, enum GBBlocks when) {
	(void) gb;
	(void) when;
}

void gbJitFlush(struct GB* gb) {
	(void) gb;
}

void gbJitStateLoaded(struct GB* gb) {
	(void) gb;
}

void gbJitMapped(struct GB* gb) {
	(void) gb;
}

uint16_t gbJitSyncPc(struct GB* gb) {
	return gb->cpu.pc;
}

void gbJitCodeWritten(struct GB* gb, uint32_t offset) {
	(void) gb;
	(void) offset;
}

void gbJitIdleRead(struct GB* gb, uint16_t address, uint8_t value) {
	(void) gb;
	(void) address;
	(void) value;
}

void gbJitIdleWrite(struct GB* gb, uint16_t address, uint8_t value) {
	(void) gb;
	(void) address;
	(void) value;
}

#endif
