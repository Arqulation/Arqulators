/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The R800's bus and cycles, and its own instructions: a part of z80.inc (r800.h)

#ifndef R800_REFRESHES
#define R800_REFRESHES(pc) R800_REFRESHING
#endif

enum { R800_NONE = 0, R800_FETCH = 0x100, R800_READ = 0x200, R800_WRITE = 0x300 };

static inline void r800Wait(u32 cycles) {
	if (cycles) {
		r800.refresh = (i16) (r800.refresh - (i16) cycles);
		Z80_STEP(cycles);
	}
}

static inline void r800Access(u16 address, unsigned what) {
	u16 const page = (u16) (what | address >> 8);
	bool const fresh = r800.page != page;
	(void) fresh;
	r800.page = page;
	r800Wait(R800_ACCESS(address, fresh));
}

static void r800Jump(void) {
	r800Wait(1);
	r800.page = R800_NONE;
}

// Whether the next fetch is fresh is settled before the jump: it is when the bytes after this one are other ones
static void r800Branch(void) {
	if (!(PC & 0xFF)) {
		r800.page = R800_NONE;
	}
}

// Reading turned to writing at this address without a new page
static void r800Turn(u16 address) {
	r800.page = (u16) (R800_WRITE | address >> 8);
}

static void r800Called(void) {
	r800.late = 1;
}

static void r800Refresh(void) {
	if (r800.refresh <= 0 && !EI) {
		r800.refresh = (i16) (r800.refresh + R800_REFRESH);
		R = (u8) ((R & 0x80) | ((R + 1) & 0x7f));
		r800Wait(R800_REFRESHES(PC));
	}
}

static u8 zopcode(void) {
	r800Access(PC, R800_FETCH);
	u8 const code = Z80_FETCH(PC++);
	if (r800.late) {
		r800.late = 0;
		if (code != 0xc9 && (code & 0xcf) != 0xc1) {
			r800Wait(1);
		}
	}
	return code;
}

static u8 zoperand(void) {
	r800Access(PC, R800_FETCH);
	return Z80_READ(PC++);
}

static u8 zread(u16 address) {
	r800Access(address, R800_READ);
	return Z80_READ(address);
}

static void zwrite(u16 address, u8 data) {
	r800Access(address, R800_WRITE);
	Z80_WRITE(address, data);
}

static u8 zin(u16 address) {
	r800Wait(R800_IO(address));
	return Z80_IN(address);
}

static void zout(u16 address, u8 data) {
	r800Wait(R800_IO(address));
	Z80_OUT(address, data);
}

// MULUB A,r and MULUW HL,rr, after ED. H and N stay as they were.
static bool r800Multiply(u8 code) {
	if ((code & 0xc7) == 0xc1 && code != 0xf1) {
		const u8 by[] = { B, C, D, E, H, L, 0, A };
		HL = (u16) (A * by[code >> 3 & 7]);
		CF = H != 0;
		ZF = HL == 0;
		r800Wait(12);
	} else if (code == 0xc3 || code == 0xf3) {
		u32 const product = (u32) HL * (code == 0xc3 ? BC : SP);
		HL = (u16) product;
		DE = (u16) (product >> 16);
		CF = DE != 0;
		ZF = product == 0;
		r800Wait(34);
	} else {
		return false;
	}
	SF = VF = XF = YF = 0;
	Q = 1;
	return true;
}

static __attribute__((unused)) void r800Power(void) {
	r800.page = R800_NONE;
	r800.refresh = R800_REFRESH;
	r800.late = 0;
}

static __attribute__((unused)) void r800Loaded(void) {
	r800.late = r800.late != 0;
	if (r800.refresh < -64 || r800.refresh > R800_REFRESH) {
		r800.refresh = R800_REFRESH;
	}
}
