/* Copyright (c) Olivier Galibert
 * Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Written by tools/mkh8.py out of MAME's devices/cpu/h8/h8.cpp and the h8.lst beside it (BSD-3-Clause). */

#ifndef ARQCADE_H8_SUMS
#define ARQCADE_H8_SUMS
static uint8_t do_addx8(struct H83007* c, uint8_t v1, uint8_t v2) {
	uint8_t carry = c->CCR & F_C ? 1 : 0;
	uint16_t res = v1 + v2 + carry;
	c->CCR &= ~(F_N|F_V|F_C);
	if(true) {
		if(((v1 & 0xf) + (v2 & 0xf) + carry) & 0x10)
			c->CCR |= F_H;
		else
			c->CCR &= ~F_H;
	}
	if((uint8_t) (res))
		c->CCR &= ~F_Z;
	if((int8_t) (res) < 0)
		c->CCR |= F_N;
	if(~(v1^v2) & (v1^res) & 0x80)
		c->CCR |= F_V;
	if(res & 0x100)
		c->CCR |= F_C;
	return res;
}
static uint8_t do_subx8(struct H83007* c, uint8_t v1, uint8_t v2) {
	uint8_t carry = c->CCR & F_C ? 1 : 0;
	uint16_t res = v1 - v2 - carry;
	c->CCR &= ~(F_N|F_V|F_C);
	if(true) {
		if(((v1 & 0xf) - (v2 & 0xf) - carry) & 0x10)
			c->CCR |= F_H;
		else
			c->CCR &= ~F_H;
	}
	if((uint8_t) (res))
		c->CCR &= ~F_Z;
	if((int8_t) (res) < 0)
		c->CCR |= F_N;
	if((v1^v2) & (v1^res) & 0x80)
		c->CCR |= F_V;
	if(res & 0x100)
		c->CCR |= F_C;
	return res;
}
static uint8_t do_inc8(struct H83007* c, uint8_t v1, uint8_t v2) {
	uint8_t res = v1 + v2;
	c->CCR &= ~(F_N|F_V|F_Z);
	if(!res)
		c->CCR |= F_Z;
	else if((int8_t) (res) < 0)
		c->CCR |= F_N;
	if(~(v1^v2) & (v1^res) & 0x80)
		c->CCR |= F_V;
	return res;
}
static uint16_t do_inc16(struct H83007* c, uint16_t v1, uint16_t v2) {
	uint16_t res = v1 + v2;
	c->CCR &= ~(F_N|F_V|F_Z);
	if(!res)
		c->CCR |= F_Z;
	else if((int16_t) (res) < 0)
		c->CCR |= F_N;
	if(~(v1^v2) & (v1^res) & 0x8000)
		c->CCR |= F_V;
	return res;
}
static uint32_t do_inc32(struct H83007* c, uint32_t v1, uint32_t v2) {
	uint32_t res = v1 + v2;
	c->CCR &= ~(F_N|F_V|F_Z);
	if(!res)
		c->CCR |= F_Z;
	else if((int32_t) (res) < 0)
		c->CCR |= F_N;
	if(~(v1^v2) & (v1^res) & 0x80000000)
		c->CCR |= F_V;
	return res;
}
static uint8_t do_add8(struct H83007* c, uint8_t v1, uint8_t v2) {
	uint16_t res = v1 + v2;
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(true) {
		if(((v1 & 0xf) + (v2 & 0xf)) & 0x10)
			c->CCR |= F_H;
		else
			c->CCR &= ~F_H;
	}
	if(!(uint8_t) (res))
		c->CCR |= F_Z;
	else if((int8_t) (res) < 0)
		c->CCR |= F_N;
	if(~(v1^v2) & (v1^res) & 0x80)
		c->CCR |= F_V;
	if(res & 0x100)
		c->CCR |= F_C;
	return res;
}
static uint16_t do_add16(struct H83007* c, uint16_t v1, uint16_t v2) {
	uint32_t res = v1 + v2;
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(true) {
		if(((v1 & 0xfff) + (v2 & 0xfff)) & 0x1000)
			c->CCR |= F_H;
		else
			c->CCR &= ~F_H;
	}
	if(!(uint16_t) (res))
		c->CCR |= F_Z;
	else if((int16_t) (res) < 0)
		c->CCR |= F_N;
	if(~(v1^v2) & (v1^res) & 0x8000)
		c->CCR |= F_V;
	if(res & 0x10000)
		c->CCR |= F_C;
	return res;
}
static uint32_t do_add32(struct H83007* c, uint32_t v1, uint32_t v2) {
	uint64_t res = (uint64_t) (v1) + (uint64_t) (v2);
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(true) {
		if(((v1 & 0xfffffff) + (v2 & 0xfffffff)) & 0x10000000)
			c->CCR |= F_H;
		else
			c->CCR &= ~F_H;
	}
	if(!(uint32_t) (res))
		c->CCR |= F_Z;
	else if((int32_t) (res) < 0)
		c->CCR |= F_N;
	if(~(v1^v2) & (v1^res) & 0x80000000)
		c->CCR |= F_V;
	if(res & 0x100000000)
		c->CCR |= F_C;
	return res;
}
static uint8_t do_dec8(struct H83007* c, uint8_t v1, uint8_t v2) {
	uint8_t res = v1 - v2;
	c->CCR &= ~(F_N|F_V|F_Z);
	if(!res)
		c->CCR |= F_Z;
	else if((int8_t) (res) < 0)
		c->CCR |= F_N;
	if((v1^v2) & (v1^res) & 0x80)
		c->CCR |= F_V;
	return res;
}
static uint16_t do_dec16(struct H83007* c, uint16_t v1, uint16_t v2) {
	uint16_t res = v1 - v2;
	c->CCR &= ~(F_N|F_V|F_Z);
	if(!res)
		c->CCR |= F_Z;
	else if((int16_t) (res) < 0)
		c->CCR |= F_N;
	if((v1^v2) & (v1^res) & 0x8000)
		c->CCR |= F_V;
	return res;
}
static uint32_t do_dec32(struct H83007* c, uint32_t v1, uint32_t v2) {
	uint32_t res = v1 - v2;
	c->CCR &= ~(F_N|F_V|F_Z);
	if(!res)
		c->CCR |= F_Z;
	else if((int32_t) (res) < 0)
		c->CCR |= F_N;
	if((v1^v2) & (v1^res) & 0x80000000)
		c->CCR |= F_V;
	return res;
}
static uint8_t do_sub8(struct H83007* c, uint8_t v1, uint8_t v2) {
	uint16_t res = v1 - v2;
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(true) {
		if(((v1 & 0xf) - (v2 & 0xf)) & 0x10)
			c->CCR |= F_H;
		else
			c->CCR &= ~F_H;
	}
	if(!(uint8_t) (res))
		c->CCR |= F_Z;
	else if((int8_t) (res) < 0)
		c->CCR |= F_N;
	if((v1^v2) & (v1^res) & 0x80)
		c->CCR |= F_V;
	if(res & 0x100)
		c->CCR |= F_C;
	return res;
}
static uint16_t do_sub16(struct H83007* c, uint16_t v1, uint16_t v2) {
	uint32_t res = v1 - v2;
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(true) {
		if(((v1 & 0xfff) - (v2 & 0xfff)) & 0x1000)
			c->CCR |= F_H;
		else
			c->CCR &= ~F_H;
	}
	if(!(uint16_t) (res))
		c->CCR |= F_Z;
	else if((int16_t) (res) < 0)
		c->CCR |= F_N;
	if((v1^v2) & (v1^res) & 0x8000)
		c->CCR |= F_V;
	if(res & 0x10000)
		c->CCR |= F_C;
	return res;
}
static uint32_t do_sub32(struct H83007* c, uint32_t v1, uint32_t v2) {
	uint64_t res = (uint64_t) (v1) - (uint64_t) (v2);
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(true) {
		if(((v1 & 0xfffffff) - (v2 & 0xfffffff)) & 0x10000000)
			c->CCR |= F_H;
		else
			c->CCR &= ~F_H;
	}
	if(!(uint32_t) (res))
		c->CCR |= F_Z;
	else if((int32_t) (res) < 0)
		c->CCR |= F_N;
	if((v1^v2) & (v1^res) & 0x80000000)
		c->CCR |= F_V;
	if(res & 0x100000000)
		c->CCR |= F_C;
	return res;
}
static uint8_t do_shal8(struct H83007* c, uint8_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x80)
		c->CCR |= F_C;
	if((v & 0xc0) == 0x40 || (v & 0xc0) == 0x80)
		c->CCR |= F_V;
	v <<= 1;
	if(!v)
		c->CCR |= F_Z;
	else if((int8_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint16_t do_shal16(struct H83007* c, uint16_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x8000)
		c->CCR |= F_C;
	if((v & 0xc000) == 0x4000 || (v & 0xc000) == 0x8000)
		c->CCR |= F_V;
	v <<= 1;
	if(!v)
		c->CCR |= F_Z;
	else if((int16_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint32_t do_shal32(struct H83007* c, uint32_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x80000000)
		c->CCR |= F_C;
	if((v & 0xc0000000) == 0x40000000 || (v & 0xc0000000) == 0x80000000)
		c->CCR |= F_V;
	v <<= 1;
	if(!v)
		c->CCR |= F_Z;
	else if((int32_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint8_t do_shar8(struct H83007* c, uint8_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 1)
		c->CCR |= F_C;
	v >>= 1;
	if(!v)
		c->CCR |= F_Z;
	else if(v & 0x40) {
		v |= 0x80;
		c->CCR |= F_N;
	}
	return v;
}
static uint16_t do_shar16(struct H83007* c, uint16_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 1)
		c->CCR |= F_C;
	v >>= 1;
	if(!v)
		c->CCR |= F_Z;
	else if(v & 0x4000) {
		v |= 0x8000;
		c->CCR |= F_N;
	}
	return v;
}
static uint32_t do_shar32(struct H83007* c, uint32_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 1)
		c->CCR |= F_C;
	v >>= 1;
	if(!v)
		c->CCR |= F_Z;
	else if(v & 0x40000000) {
		v |= 0x80000000;
		c->CCR |= F_N;
	}
	return v;
}
static uint8_t do_shll8(struct H83007* c, uint8_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x80)
		c->CCR |= F_C;
	v <<= 1;
	if(!v)
		c->CCR |= F_Z;
	else if((int8_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint16_t do_shll16(struct H83007* c, uint16_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x8000)
		c->CCR |= F_C;
	v <<= 1;
	if(!v)
		c->CCR |= F_Z;
	else if((int16_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint32_t do_shll32(struct H83007* c, uint32_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x80000000)
		c->CCR |= F_C;
	v <<= 1;
	if(!v)
		c->CCR |= F_Z;
	else if((int32_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint8_t do_shlr8(struct H83007* c, uint8_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 1)
		c->CCR |= F_C;
	v >>= 1;
	if(!v)
		c->CCR |= F_Z;
	return v;
}
static uint16_t do_shlr16(struct H83007* c, uint16_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 1)
		c->CCR |= F_C;
	v >>= 1;
	if(!v)
		c->CCR |= F_Z;
	return v;
}
static uint32_t do_shlr32(struct H83007* c, uint32_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 1)
		c->CCR |= F_C;
	v >>= 1;
	if(!v)
		c->CCR |= F_Z;
	return v;
}
static uint8_t do_rotl8(struct H83007* c, uint8_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x80)
		c->CCR |= F_C;
	v = (v << 1) | (v >> 7);
	if(!v)
		c->CCR |= F_Z;
	else if((int8_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint16_t do_rotl16(struct H83007* c, uint16_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x8000)
		c->CCR |= F_C;
	v = (v << 1) | (v >> 15);
	if(!v)
		c->CCR |= F_Z;
	else if((int16_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint32_t do_rotl32(struct H83007* c, uint32_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x80000000)
		c->CCR |= F_C;
	v = (v << 1) | (v >> 31);
	if(!v)
		c->CCR |= F_Z;
	else if((int32_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint8_t do_rotr8(struct H83007* c, uint8_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x01)
		c->CCR |= F_C;
	v = (v << 7) | (v >> 1);
	if(!v)
		c->CCR |= F_Z;
	else if((int8_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint16_t do_rotr16(struct H83007* c, uint16_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x0001)
		c->CCR |= F_C;
	v = (v << 15) | (v >> 1);
	if(!v)
		c->CCR |= F_Z;
	else if((int16_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint32_t do_rotr32(struct H83007* c, uint32_t v) {
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x00000001)
		c->CCR |= F_C;
	v = (v << 31) | (v >> 1);
	if(!v)
		c->CCR |= F_Z;
	else if((int32_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint8_t do_rotxl8(struct H83007* c, uint8_t v) {
	uint8_t carry = c->CCR & F_C ? 1 : 0;
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x80)
		c->CCR |= F_C;
	v = (v << 1) | carry;
	if(!v)
		c->CCR |= F_Z;
	else if((int8_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint16_t do_rotxl16(struct H83007* c, uint16_t v) {
	uint16_t carry = c->CCR & F_C ? 1 : 0;
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x8000)
		c->CCR |= F_C;
	v = (v << 1) | carry;
	if(!v)
		c->CCR |= F_Z;
	else if((int16_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint32_t do_rotxl32(struct H83007* c, uint32_t v) {
	uint32_t carry = c->CCR & F_C ? 1 : 0;
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x80000000)
		c->CCR |= F_C;
	v = (v << 1) | carry;
	if(!v)
		c->CCR |= F_Z;
	else if((int32_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint8_t do_rotxr8(struct H83007* c, uint8_t v) {
	uint8_t carry = c->CCR & F_C ? 1 : 0;
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x01)
		c->CCR |= F_C;
	v = (v >> 1) | (carry << 7);
	if(!v)
		c->CCR |= F_Z;
	else if((int8_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint16_t do_rotxr16(struct H83007* c, uint16_t v) {
	uint8_t carry = c->CCR & F_C ? 1 : 0;
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x0001)
		c->CCR |= F_C;
	v = (v >> 1) | (carry << 15);
	if(!v)
		c->CCR |= F_Z;
	else if((int16_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static uint32_t do_rotxr32(struct H83007* c, uint32_t v) {
	uint8_t carry = c->CCR & F_C ? 1 : 0;
	c->CCR &= ~(F_N|F_V|F_Z|F_C);
	if(v & 0x00000001)
		c->CCR |= F_C;
	v = (v >> 1) | (carry << 31);
	if(!v)
		c->CCR |= F_Z;
	else if((int32_t) (v) < 0)
		c->CCR |= F_N;
	return v;
}
static void set_nzv8(struct H83007* c, uint8_t v) {
	c->CCR &= ~(F_N|F_V|F_Z);
	if(!v)
		c->CCR |= F_Z;
	else if((int8_t) (v) < 0)
		c->CCR |= F_N;
}
static void set_nzv16(struct H83007* c, uint16_t v) {
	c->CCR &= ~(F_N|F_V|F_Z);
	if(!v)
		c->CCR |= F_Z;
	else if((int16_t) (v) < 0)
		c->CCR |= F_N;
}
static void set_nzv32(struct H83007* c, uint32_t v) {
	c->CCR &= ~(F_N|F_V|F_Z);
	if(!v)
		c->CCR |= F_Z;
	else if((int32_t) (v) < 0)
		c->CCR |= F_N;
}
static void set_nz16(struct H83007* c, uint16_t v) {
	c->CCR &= ~(F_N|F_Z);
	if(!v)
		c->CCR |= F_Z;
	else if((int16_t) (v) < 0)
		c->CCR |= F_N;
}
static void set_nz32(struct H83007* c, uint32_t v) {
	c->CCR &= ~(F_N|F_Z);
	if(!v)
		c->CCR |= F_Z;
	else if((int32_t) (v) < 0)
		c->CCR |= F_N;
}
#endif

H8_OP(nop_0000, 1, 0, 0x0000, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(mov_l_r32ih_r32l_01006900, 2, 0, 0x0100, 0xffff, 0x6900, 0xff88, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = r32_r(c, c->IR[1] >> 4);
	c->TMP1 = read16(c, c->TMP2) << 16;
	c->TMP1 |= read16(c, c->TMP2+2);
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[1], c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_l_r32l_r32ih_01006980, 2, 0, 0x0100, 0xffff, 0x6980, 0xff88, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = r32_r(c, c->IR[1] >> 4);
	c->TMP1 = r32_r(c, c->IR[1]);
	set_nzv32(c, c->TMP1);
	write16(c, c->TMP2, c->TMP1 >> 16);
	write16(c, c->TMP2+2, c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_l_abs16_r32l_01006b00, 2, 0, 0x0100, 0xffff, 0x6b00, 0xfff8, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = (int16_t) (c->IR[2]);
	c->TMP1 = read16(c, c->TMP2) << 16;
	c->TMP1 |= read16(c, c->TMP2+2);
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[1], c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_l_abs32_r32l_01006b20, 2, 0, 0x0100, 0xffff, 0x6b20, 0xfff8, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[3] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = (c->IR[2] << 16) | c->IR[3];
	c->TMP1 = read16(c, c->TMP2) << 16;
	c->TMP1 |= read16(c, c->TMP2+2);
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[1], c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_l_r32l_abs16_01006b80, 2, 0, 0x0100, 0xffff, 0x6b80, 0xfff8, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[1]);
	c->TMP2 = (int16_t) (c->IR[2]);
	set_nzv32(c, c->TMP1);
	write16(c, c->TMP2, c->TMP1 >> 16);
	write16(c, c->TMP2+2, c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_l_r32l_abs32_01006ba0, 2, 0, 0x0100, 0xffff, 0x6ba0, 0xfff8, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[3] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[1]);
	c->TMP2 = (c->IR[2] << 16) | c->IR[3];
	set_nzv32(c, c->TMP1);
	write16(c, c->TMP2, c->TMP1 >> 16);
	write16(c, c->TMP2+2, c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_l_r32ph_r32l_01006d00, 2, 0, 0x0100, 0xffff, 0x6d00, 0xff88, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 1);
	c->TMP2 = r32_r(c, c->IR[1] >> 4);
	c->TMP1 = read16(c, c->TMP2) << 16;
	c->TMP1 |= read16(c, c->TMP2+2);
	c->TMP2 += 4;
	r32_w(c, c->IR[1] >> 4, c->TMP2);
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[1], c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_l_r32l_pr32h_01006d80, 2, 0, 0x0100, 0xffff, 0x6d80, 0xff88, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 1);
	c->TMP1 = r32_r(c, c->IR[1]);
	c->TMP2 = r32_r(c, c->IR[1] >> 4);
	c->TMP2 -= 4;
	r32_w(c, c->IR[1] >> 4, c->TMP2);
	set_nzv32(c, c->TMP1);
	write16(c, c->TMP2, c->TMP1 >> 16);
	write16(c, c->TMP2+2, c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_l_r32d16h_r32l_01006f00, 2, 0, 0x0100, 0xffff, 0x6f00, 0xff88, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[1] >> 4) + (int16_t) (c->IR[2]);
	c->TMP2 = read16(c, c->TMP1) << 16;
	c->TMP2 |= read16(c, c->TMP1+2);
	set_nzv32(c, c->TMP2);
	r32_w(c, c->IR[1], c->TMP2);
	prefetch_done(c);
})
H8_OP(mov_l_r32l_r32d16h_01006f80, 2, 0, 0x0100, 0xffff, 0x6f80, 0xff88, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[1] >> 4) + (int16_t) (c->IR[2]);
	c->TMP2 = r32_r(c, c->IR[1]);
	set_nzv32(c, c->TMP2);
	write16(c, c->TMP1, c->TMP2 >> 16);
	write16(c, c->TMP1+2, c->TMP2);
	prefetch_done(c);
})
H8_OP(mov_l_r32d32hh_r32l_010078006b20, 3, 0, 0x0100, 0xffff, 0x7800, 0xff0f, 0x6b20, 0xfff8, {
	c->IR[3] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[4] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[1] >> 4) + (c->IR[3] << 16) + c->IR[4];
	c->TMP2 = read16(c, c->TMP1) << 16;
	c->TMP2 |= read16(c, c->TMP1+2);
	set_nzv32(c, c->TMP2);
	r32_w(c, c->IR[2], c->TMP2);
	prefetch_done(c);
})
H8_OP(mov_l_r32l_r32d32hh_010078006ba0, 3, 0, 0x0100, 0xffff, 0x7800, 0xff0f, 0x6ba0, 0xfff8, {
	c->IR[3] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[4] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[1] >> 4) + (c->IR[3] << 16) + c->IR[4];
	c->TMP2 = r32_r(c, c->IR[2]);
	set_nzv32(c, c->TMP2);
	write16(c, c->TMP1, c->TMP2 >> 16);
	write16(c, c->TMP1+2, c->TMP2);
	prefetch_done(c);
})
H8_OP(ldc_w_r32ih_ccr_01406900, 2, 0, 0x0140, 0xffff, 0x6900, 0xff8f, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[1] >> 4);
	c->CCR = read16(c, c->TMP1) >> 8;
	update_irq_filter(c);
	prefetch_done_noirq(c);
})
H8_OP(stc_w_ccr_r32ih_01406980, 2, 0, 0x0140, 0xffff, 0x6980, 0xff8f, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[1] >> 4);
	write16(c, c->TMP1, (c->CCR << 8) | c->CCR);
	prefetch_done(c);
})
H8_OP(ldc_w_abs16_ccr_01406b00, 2, 0, 0x0140, 0xffff, 0x6b00, 0xffff, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = (int16_t) (c->IR[2]);
	c->CCR = read16(c, c->TMP1) >> 8;
	update_irq_filter(c);
	prefetch_done_noirq(c);
})
H8_OP(ldc_w_abs32_ccr_01406b20, 2, 0, 0x0140, 0xffff, 0x6b20, 0xffff, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[3] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = (c->IR[2] << 16) | c->IR[3];
	c->CCR = read16(c, c->TMP1) >> 8;
	update_irq_filter(c);
	prefetch_done_noirq(c);
})
H8_OP(stc_w_ccr_abs16_01406b80, 2, 0, 0x0140, 0xffff, 0x6b80, 0xffff, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = (int16_t) (c->IR[2]);
	write16(c, c->TMP1, (c->CCR << 8) | c->CCR);
	prefetch_done(c);
})
H8_OP(stc_w_ccr_abs32_01406ba0, 2, 0, 0x0140, 0xffff, 0x6ba0, 0xffff, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[3] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = (c->IR[2] << 16) | c->IR[3];
	write16(c, c->TMP1, (c->CCR << 8) | c->CCR);
	prefetch_done(c);
})
H8_OP(ldc_w_r32ph_ccr_01406d00, 2, 0, 0x0140, 0xffff, 0x6d00, 0xff8f, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 1);
	c->TMP1 = r32_r(c, c->IR[1] >> 4);
	r32_w(c, c->IR[1] >> 4, c->TMP1+2);
	c->CCR = read16(c, c->TMP1) >> 8;
	update_irq_filter(c);
	prefetch_done_noirq(c);
})
H8_OP(stc_w_ccr_pr32h_01406d80, 2, 0, 0x0140, 0xffff, 0x6d80, 0xff8f, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 1);
	c->TMP1 = r32_r(c, c->IR[1] >> 4) - 2;
	r32_w(c, c->IR[1] >> 4, c->TMP1);
	write16(c, c->TMP1, (c->CCR << 8) | c->CCR);
	prefetch_done(c);
})
H8_OP(ldc_w_r32d16h_ccr_01406f00, 2, 0, 0x0140, 0xffff, 0x6f00, 0xff8f, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[1] >> 4) + (int16_t) (c->IR[2]);
	c->CCR = read16(c, c->TMP1) >> 8;
	update_irq_filter(c);
	prefetch_done_noirq(c);
})
H8_OP(stc_w_ccr_r32d16h_01406f80, 2, 0, 0x0140, 0xffff, 0x6f80, 0xff8f, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[1] >> 4) + (int16_t) (c->IR[2]);
	write16(c, c->TMP1, (c->CCR << 8) | c->CCR);
	prefetch_done(c);
})
H8_OP(ldc_w_r32d32hh_ccr_014078006b20, 3, 0, 0x0140, 0xffff, 0x7800, 0xff8f, 0x6b20, 0xffff, {
	c->IR[3] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[4] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[1] >> 4) + (c->IR[3] << 16) + c->IR[4];
	c->CCR = read16(c, c->TMP1) >> 8;
	update_irq_filter(c);
	prefetch_done_noirq(c);
})
H8_OP(stc_w_ccr_r32d32hh_014078806ba0, 3, 0, 0x0140, 0xffff, 0x7880, 0xff8f, 0x6ba0, 0xffff, {
	c->IR[3] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[4] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[1] >> 4) + (c->IR[3] << 16) + c->IR[4];
	write16(c, c->TMP1, (c->CCR << 8) | c->CCR);
	prefetch_done(c);
})
H8_OP(sleep_0180, 1, 0, 0x0180, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->asleep = true;
})
H8_OP(mulxs_b_r8h_r16l_01c05000, 2, 0, 0x01c0, 0xffff, 0x5000, 0xff00, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = (int8_t) (r16_r(c, c->IR[1])) * (int8_t) (r8_r(c, c->IR[1] >> 4));
	set_nz16(c, c->TMP1);
	r16_w(c, c->IR[1], c->TMP1);
	internal(c, false ? 2 : 11);
	prefetch_done(c);
})
H8_OP(mulxs_w_r16h_r32l_01c05200, 2, 0, 0x01c0, 0xffff, 0x5200, 0xff08, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = (int16_t) (r32_r(c, c->IR[1])) * (int16_t) (r16_r(c, c->IR[1] >> 4));
	set_nz32(c, c->TMP1);
	r32_w(c, c->IR[1], c->TMP1);
	internal(c, false ? 3 : 19);
	prefetch_done(c);
})
H8_OP(divxs_b_r8h_r16l_01d05100, 2, 0, 0x01d0, 0xffff, 0x5100, 0xff00, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 11);
	c->TMP1 = (int16_t) (r16_r(c, c->IR[1]));
	c->TMP2 = (int8_t) (r8_r(c, c->IR[1] >> 4));
	c->CCR &= ~(F_Z|F_N);
	if(!c->TMP2) {
		c->CCR |= F_Z;
	} else {
		// Conditions:
		//    p = q*d + r
		//    abs(r) < abs(d)
		//    p and r are same sign or r=0
		// p = +20, d = +3 -> q =  6, r =  2
		// p = +20, d = -3 -> q = -7, r =  1
		// p = -20, d = +3 -> q = -6, r = -2
		// p = -20, d = -3 -> q =  7, r = -1
		int q, r;
		if(c->TMP2 & 0x80000000) {
			if(c->TMP1 & 0x80000000) { // - -
				q = (-c->TMP1) / (-c->TMP2);
				r = -((-c->TMP1) % (-c->TMP2));
			} else {       // + -
				q = -(c->TMP1 / (-c->TMP2));
				r = c->TMP1 % (-c->TMP2);
			}
		} else {
			if(c->TMP1 & 0x80000000) { // - +
				q = -((-c->TMP1) / c->TMP2);
				r = -((-c->TMP1) % c->TMP2);
			} else {       // + +
				q = c->TMP1 / c->TMP2;
				r = c->TMP1 % c->TMP2;
			}
		}
		if(q < 0)
			c->CCR |= F_N;
		r16_w(c, c->IR[1], (q & 0xff) | ((r & 0xff) << 8));
	}
	prefetch_done(c);
})
H8_OP(divxs_w_r16h_r32l_01d05300, 2, 0, 0x01d0, 0xffff, 0x5300, 0xff08, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 19);
	c->TMP1 = r32_r(c, c->IR[1]);
	c->TMP2 = (int16_t) (r16_r(c, c->IR[1] >> 4));
	c->CCR &= ~(F_Z|F_N);
	if(!c->TMP2) {
		c->CCR |= F_Z;
	} else {
		// Conditions:
		//    p = q*d + r
		//    abs(r) < abs(d)
		//    p and r are same sign or r=0
		// p = +20, d = +3 -> q =  6, r =  2
		// p = +20, d = -3 -> q = -7, r =  1
		// p = -20, d = +3 -> q = -6, r = -2
		// p = -20, d = -3 -> q =  7, r = -1
		int q, r;
		if(c->TMP2 & 0x80000000) {
			if(c->TMP1 & 0x80000000) { // - -
				q = (-c->TMP1) / (-c->TMP2);
				r = -((-c->TMP1) % (-c->TMP2));
			} else {       // + -
				q = -(c->TMP1 / (-c->TMP2));
				r = c->TMP1 % (-c->TMP2);
			}
		} else {
			if(c->TMP1 & 0x80000000) { // - +
				q = -((-c->TMP1) / c->TMP2);
				r = -((-c->TMP1) % c->TMP2);
			} else {       // + +
				q = c->TMP1 / c->TMP2;
				r = c->TMP1 % c->TMP2;
			}
		}
		if(q < 0)
			c->CCR |= F_N;
		r32_w(c, c->IR[1], (q & 0xffff) | ((r & 0xffff) << 16));
	}
	prefetch_done(c);
})
H8_OP(or_l_r32h_r32l_01f06400, 2, 0, 0x01f0, 0xffff, 0x6400, 0xff88, 0x0000, 0x0000, {
	c->TMP1 = r32_r(c, c->IR[1] >> 4) | r32_r(c, c->IR[1]);
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[1], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(xor_l_r32h_r32l_01f06500, 2, 0, 0x01f0, 0xffff, 0x6500, 0xff88, 0x0000, 0x0000, {
	c->TMP1 = r32_r(c, c->IR[1] >> 4) ^ r32_r(c, c->IR[1]);
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[1], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(and_l_r32h_r32l_01f06600, 2, 0, 0x01f0, 0xffff, 0x6600, 0xff88, 0x0000, 0x0000, {
	c->TMP1 = r32_r(c, c->IR[1] >> 4) & r32_r(c, c->IR[1]);
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[1], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(stc_ccr_r8l_0200, 1, 0, 0x0200, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], c->CCR);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(ldc_r8l_ccr_0300, 1, 0, 0x0300, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->CCR = r8_r(c, c->IR[0]);
	update_irq_filter(c);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done_noirq(c);
})
H8_OP(orc_imm8_ccr_0400, 1, 0, 0x0400, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->CCR |= c->IR[0];
	update_irq_filter(c);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done_noirq(c);
})
H8_OP(xorc_imm8_ccr_0500, 1, 0, 0x0500, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->CCR ^= c->IR[0];
	update_irq_filter(c);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done_noirq(c);
})
H8_OP(andc_imm8_ccr_0600, 1, 0, 0x0600, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->CCR &= c->IR[0];
	update_irq_filter(c);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done_noirq(c);
})
H8_OP(ldc_imm8_ccr_0700, 1, 0, 0x0700, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->CCR = c->IR[0];
	update_irq_filter(c);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done_noirq(c);
})
H8_OP(add_b_r8h_r8l_0800, 1, 0, 0x0800, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_add8(c, r8_r(c, c->IR[0]), r8_r(c, c->IR[0] >> 4)));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(add_w_r16h_r16l_0900, 1, 0, 0x0900, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_add16(c, r16_r(c, c->IR[0]), r16_r(c, c->IR[0] >> 4)));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(inc_b_one_r8l_0a00, 1, 0, 0x0a00, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_inc8(c, r8_r(c, c->IR[0]), 1));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(add_l_r32h_r32l_0a80, 1, 0, 0x0a80, 0xff88, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_add32(c, r32_r(c, c->IR[0]), r32_r(c, c->IR[0] >> 4)));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(adds_l_one_r32l_0b00, 1, 0, 0x0b00, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], r32_r(c, c->IR[0])+1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(inc_w_one_r16l_0b50, 1, 0, 0x0b50, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_inc16(c, r16_r(c, c->IR[0]), 1));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(inc_l_one_r32l_0b70, 1, 0, 0x0b70, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_inc32(c, r32_r(c, c->IR[0]), 1));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(adds_l_two_r32l_0b80, 1, 0, 0x0b80, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], r32_r(c, c->IR[0])+2);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(adds_l_four_r32l_0b90, 1, 0, 0x0b90, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], r32_r(c, c->IR[0])+4);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(inc_w_two_r16l_0bd0, 1, 0, 0x0bd0, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_inc16(c, r16_r(c, c->IR[0]), 2));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(inc_l_two_r32l_0bf0, 1, 0, 0x0bf0, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_inc32(c, r32_r(c, c->IR[0]), 2));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(mov_b_r8h_r8l_0c00, 1, 0, 0x0c00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0] >> 4);
	set_nzv8(c, c->TMP1);
	r8_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(mov_w_r16h_r16l_0d00, 1, 0, 0x0d00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r16_r(c, c->IR[0] >> 4);
	set_nzv16(c, c->TMP1);
	r16_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(addx_b_r8h_r8l_0e00, 1, 0, 0x0e00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_addx8(c, r8_r(c, c->IR[0]), r8_r(c, c->IR[0] >> 4)));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(daa_b_r8l_0f00, 1, 0, 0x0f00, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	c->TMP2 = 0;
	if(c->CCR & F_C) {
		if(true && (c->CCR & F_H)) {
			if((c->TMP1 & 0xf0) <= 0x30 && (c->TMP1 & 0x0f) <= 3)
				c->TMP2 = 0x66;
		} else {
			if((c->TMP1 & 0xf0) <= 0x20)
				c->TMP2 = (c->TMP1 & 0x0f) <= 9 ? 0x60 : 0x66;
		}
	} else {
		if(true && (c->CCR & F_H)) {
			if((c->TMP1 & 0x0f) <= 3)
				c->TMP2 = (c->TMP1 & 0xf0) <= 0x90 ? 0x06 : 0x66;
		} else {
			if((c->TMP1 & 0x0f) <= 9)
				c->TMP2 = (c->TMP1 & 0xf0) <= 0x90 ? 0x00 : 0x60;
			else
				c->TMP2 = (c->TMP1 & 0xf0) <= 0x80 ? 0x06 : 0x66;
		}
	}
	r8_w(c, c->IR[0], do_add8(c, c->TMP1, c->TMP2));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(mov_l_r32h_r32l_0f80, 1, 0, 0x0f80, 0xff88, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r32_r(c, c->IR[0] >> 4);
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(shll_b_r8l_1000, 1, 0, 0x1000, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_shll8(c, r8_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(shll_w_r16l_1010, 1, 0, 0x1010, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_shll16(c, r16_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(shll_l_r32l_1030, 1, 0, 0x1030, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_shll32(c, r32_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(shal_b_r8l_1080, 1, 0, 0x1080, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_shal8(c, r8_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(shal_w_r16l_1090, 1, 0, 0x1090, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_shal16(c, r16_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(shal_l_r32l_10b0, 1, 0, 0x10b0, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_shal32(c, r32_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(shlr_b_r8l_1100, 1, 0, 0x1100, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_shlr8(c, r8_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(shlr_w_r16l_1110, 1, 0, 0x1110, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_shlr16(c, r16_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(shlr_l_r32l_1130, 1, 0, 0x1130, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_shlr32(c, r32_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(shar_b_r8l_1180, 1, 0, 0x1180, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_shar8(c, r8_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(shar_w_r16l_1190, 1, 0, 0x1190, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_shar16(c, r16_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(shar_l_r32l_11b0, 1, 0, 0x11b0, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_shar32(c, r32_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(rotxl_b_r8l_1200, 1, 0, 0x1200, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_rotxl8(c, r8_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(rotxl_w_r16l_1210, 1, 0, 0x1210, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_rotxl16(c, r16_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(rotxl_l_r32l_1230, 1, 0, 0x1230, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_rotxl32(c, r32_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(rotl_b_r8l_1280, 1, 0, 0x1280, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_rotl8(c, r8_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(rotl_w_r16l_1290, 1, 0, 0x1290, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_rotl16(c, r16_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(rotl_l_r32l_12b0, 1, 0, 0x12b0, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_rotl32(c, r32_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(rotxr_b_r8l_1300, 1, 0, 0x1300, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_rotxr8(c, r8_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(rotxr_w_r16l_1310, 1, 0, 0x1310, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_rotxr16(c, r16_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(rotxr_l_r32l_1330, 1, 0, 0x1330, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_rotxr32(c, r32_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(rotr_b_r8l_1380, 1, 0, 0x1380, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_rotr8(c, r8_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(rotr_w_r16l_1390, 1, 0, 0x1390, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_rotr16(c, r16_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(rotr_l_r32l_13b0, 1, 0, 0x13b0, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_rotr32(c, r32_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(or_b_r8h_r8l_1400, 1, 0, 0x1400, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0] >> 4) | r8_r(c, c->IR[0]);
	set_nzv8(c, c->TMP1);
	r8_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(xor_b_r8h_r8l_1500, 1, 0, 0x1500, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0] >> 4) ^ r8_r(c, c->IR[0]);
	set_nzv8(c, c->TMP1);
	r8_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(and_b_r8h_r8l_1600, 1, 0, 0x1600, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0] >> 4) & r8_r(c, c->IR[0]);
	set_nzv8(c, c->TMP1);
	r8_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(not_b_r8l_1700, 1, 0, 0x1700, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = ~r8_r(c, c->IR[0]);
	set_nzv8(c, c->TMP1);
	r8_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(not_w_r16l_1710, 1, 0, 0x1710, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = ~r16_r(c, c->IR[0]);
	set_nzv16(c, c->TMP1);
	r16_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(not_l_r32l_1730, 1, 0, 0x1730, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = ~r32_r(c, c->IR[0]);
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(extu_w_r16l_1750, 1, 0, 0x1750, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = (uint8_t) (r16_r(c, c->IR[0]));
	set_nzv16(c, c->TMP1);
	r16_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(extu_l_r32l_1770, 1, 0, 0x1770, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = (uint16_t) (r32_r(c, c->IR[0]));
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(neg_b_r8l_1780, 1, 0, 0x1780, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_sub8(c, 0, r8_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(neg_w_r16l_1790, 1, 0, 0x1790, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_sub16(c, 0, r16_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(neg_l_r32l_17b0, 1, 0, 0x17b0, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_sub32(c, 0, r32_r(c, c->IR[0])));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(exts_w_r16l_17d0, 1, 0, 0x17d0, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = (int8_t) (r16_r(c, c->IR[0]));
	set_nzv16(c, c->TMP1);
	r16_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(exts_l_r32l_17f0, 1, 0, 0x17f0, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = (int16_t) (r32_r(c, c->IR[0]));
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(sub_b_r8h_r8l_1800, 1, 0, 0x1800, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_sub8(c, r8_r(c, c->IR[0]), r8_r(c, c->IR[0] >> 4)));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(sub_w_r16h_r16l_1900, 1, 0, 0x1900, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_sub16(c, r16_r(c, c->IR[0]), r16_r(c, c->IR[0] >> 4)));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(dec_b_one_r8l_1a00, 1, 0, 0x1a00, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_dec8(c, r8_r(c, c->IR[0]), 1));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(sub_l_r32h_r32l_1a80, 1, 0, 0x1a80, 0xff88, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_sub32(c, r32_r(c, c->IR[0]), r32_r(c, c->IR[0] >> 4)));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(subs_l_one_r32l_1b00, 1, 0, 0x1b00, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], r32_r(c, c->IR[0])-1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(dec_w_one_r16l_1b50, 1, 0, 0x1b50, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_dec16(c, r16_r(c, c->IR[0]), 1));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(dec_l_one_r32l_1b70, 1, 0, 0x1b70, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_dec32(c, r32_r(c, c->IR[0]), 1));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(subs_l_two_r32l_1b80, 1, 0, 0x1b80, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], r32_r(c, c->IR[0])-2);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(subs_l_four_r32l_1b90, 1, 0, 0x1b90, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], r32_r(c, c->IR[0])-4);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(dec_w_two_r16l_1bd0, 1, 0, 0x1bd0, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	r16_w(c, c->IR[0], do_dec16(c, r16_r(c, c->IR[0]), 2));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(dec_l_two_r32l_1bf0, 1, 0, 0x1bf0, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	r32_w(c, c->IR[0], do_dec32(c, r32_r(c, c->IR[0]), 2));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(cmp_b_r8h_r8l_1c00, 1, 0, 0x1c00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	do_sub8(c, r8_r(c, c->IR[0]), r8_r(c, c->IR[0] >> 4));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(cmp_w_r16h_r16l_1d00, 1, 0, 0x1d00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	do_sub16(c, r16_r(c, c->IR[0]), r16_r(c, c->IR[0] >> 4));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(subx_b_r8h_r8l_1e00, 1, 0, 0x1e00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0], do_subx8(c, r8_r(c, c->IR[0]), r8_r(c, c->IR[0] >> 4)));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(das_b_r8l_1f00, 1, 0, 0x1f00, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	c->TMP2 = 0;
	if(c->CCR & F_C) {
		if(true && (c->CCR & F_H)) {
			if((c->TMP1 & 0xf0) >= 0x60 && (c->TMP1 & 0x0f) >= 6)
				c->TMP2 = 0x9a;
		} else {
			if((c->TMP1 & 0xf0) >= 0x70 && (c->TMP1 & 0x0f) <= 9)
				c->TMP2 = 0xa0;
		}
	} else {
		if(true && (c->CCR & F_H)) {
			if((c->TMP1 & 0xf0) <= 0x80 && (c->TMP1 & 0x0f) >= 6)
				c->TMP2 = 0xfa;
		}
	}
	r8_w(c, c->IR[0], do_add8(c, c->TMP1, c->TMP2));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(cmp_l_r32h_r32l_1f80, 1, 0, 0x1f80, 0xff88, 0x0000, 0x0000, 0x0000, 0x0000, {
	do_sub32(c, r32_r(c, c->IR[0]), r32_r(c, c->IR[0] >> 4));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(mov_b_abs8_r8u_2000, 1, 0, 0x2000, 0xf000, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = read8(c, 0xffffff00 | c->IR[0]);
	set_nzv8(c, c->TMP1);
	r8_w(c, c->IR[0] >> 8, c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_b_r8u_abs8_3000, 1, 0, 0x3000, 0xf000, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r8_r(c, c->IR[0] >> 8);
	set_nzv8(c, c->TMP1);
	write8(c, 0xffffff00 | c->IR[0], c->TMP1);
	prefetch_done(c);
})
H8_OP(bt_rel8_4000, 1, 0, 0x4000, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(true)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bf_rel8_4100, 1, 0, 0x4100, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(false)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bhi_rel8_4200, 1, 0, 0x4200, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(!(c->CCR & (F_C|F_Z)))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bls_rel8_4300, 1, 0, 0x4300, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(c->CCR & (F_C|F_Z))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bcc_rel8_4400, 1, 0, 0x4400, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(!(c->CCR & F_C))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bcs_rel8_4500, 1, 0, 0x4500, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(c->CCR & F_C)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bne_rel8_4600, 1, 0, 0x4600, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(!(c->CCR & F_Z))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(beq_rel8_4700, 1, 0, 0x4700, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(c->CCR & F_Z)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bvc_rel8_4800, 1, 0, 0x4800, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(!(c->CCR & F_V))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bvs_rel8_4900, 1, 0, 0x4900, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(c->CCR & F_V)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bpl_rel8_4a00, 1, 0, 0x4a00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(!(c->CCR & F_N))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bmi_rel8_4b00, 1, 0, 0x4b00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(c->CCR & F_N)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bge_rel8_4c00, 1, 0, 0x4c00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(!((c->CCR & (F_N|F_V)) == F_N || (c->CCR & (F_N|F_V)) == F_V))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(blt_rel8_4d00, 1, 0, 0x4d00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if((c->CCR & (F_N|F_V)) == F_N || (c->CCR & (F_N|F_V)) == F_V)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bgt_rel8_4e00, 1, 0, 0x4e00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(!((c->CCR & F_Z) || (c->CCR & (F_N|F_V)) == F_N || (c->CCR & (F_N|F_V)) == F_V))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(ble_rel8_4f00, 1, 0, 0x4f00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->PC + (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if((c->CCR & F_Z) || (c->CCR & (F_N|F_V)) == F_N || (c->CCR & (F_N|F_V)) == F_V)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(mulxu_b_r8h_r16l_5000, 1, 0, 0x5000, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	r16_w(c, c->IR[0], (uint8_t) (r16_r(c, c->IR[0])) * r8_r(c, c->IR[0] >> 4));
	internal(c, false ? 2 : 11);
	prefetch_done(c);
})
H8_OP(divxu_b_r8h_r16l_5100, 1, 0, 0x5100, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 11);
	c->TMP1 = r16_r(c, c->IR[0]);
	c->TMP2 = r8_r(c, c->IR[0] >> 4);
	c->CCR &= ~(F_Z|F_N);
	if(c->TMP2 & 0x80)
		c->CCR |= F_N;
	if(!c->TMP2) {
		c->CCR |= F_Z;
	} else {
		int q = c->TMP1 / c->TMP2;
		int r = c->TMP1 % c->TMP2;
		r16_w(c, c->IR[0], (q & 0xff) | ((r & 0xff) << 8));
	}
	prefetch_done(c);
})
H8_OP(mulxu_w_r16h_r32l_5200, 1, 0, 0x5200, 0xff08, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	r32_w(c, c->IR[0], (uint16_t) (r32_r(c, c->IR[0])) * r16_r(c, c->IR[0] >> 4));
	internal(c, false ? 3 : 19);
	prefetch_done(c);
})
H8_OP(divxu_w_r16h_r32l_5300, 1, 0, 0x5300, 0xff08, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 11);
	c->TMP1 = r32_r(c, c->IR[0]);
	c->TMP2 = r16_r(c, c->IR[0] >> 4);
	c->CCR &= ~(F_Z|F_N);
	if(c->TMP2 & 0x80)
		c->CCR |= F_N;
	if(!c->TMP2) {
		c->CCR |= F_Z;
	} else {
		int q = c->TMP1 / c->TMP2;
		int r = c->TMP1 % c->TMP2;
		r32_w(c, c->IR[0], (q & 0xffff) | ((r & 0xffff) << 16));
	}
	prefetch_done(c);
})
H8_OP(rts_5470, 1, 0, 0x5470, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, 7);
	if(true) {
		c->TMP2 = read16(c, c->TMP1) << 16;
		c->TMP2 |= read16(c, c->TMP1+2);
		r32_w(c, 7, c->TMP1+4);
	} else {
		c->TMP2 = read16(c, c->TMP1);
		r32_w(c, 7, c->TMP1+2);
	}
	internal(c, 1);
	c->PC = c->TMP2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bsr_rel8_5500, 1, 0, 0x5500, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->PIR = read16i(c, c->PC);
	c->TMP2 = c->PC;
	c->PC += (int8_t) (c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	if(true) {
		c->TMP1 = r32_r(c, 7) - 4;
		r32_w(c, 7, c->TMP1);
		write16(c, c->TMP1, c->TMP2 >> 16);
		write16(c, c->TMP1+2, c->TMP2);
	} else {
		c->TMP1 = r32_r(c, 7) - 2;
		r32_w(c, 7, c->TMP1);
		write16(c, c->TMP1, c->TMP2);
	}
	prefetch_done(c);
})
H8_OP(rte_5670, 1, 0, 0x5670, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, 7);
	if(exr_in_stack()) {
		c->EXR = (read16(c, c->TMP1) >> 8) | EXR_NC;
		c->TMP1 += 2;
	}
	c->TMP2 = read16(c, c->TMP1);
	c->CCR = c->TMP2 >> 8;
	if(true) {
		c->TMP2 = (c->TMP2 & 0xff) << 16;
		c->TMP2 |= read16(c, c->TMP1+2);
	} else {
		c->TMP2 = read16(c, c->TMP1+2);
	}
	r32_w(c, 7, c->TMP1+4);
	internal(c, 1);
	c->PC = c->TMP2;
	update_irq_filter(c);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done_notrace(c);
})
H8_OP(trapa_imm2_5700, 1, 0, 0x5700, 0xffcf, 0x0000, 0x0000, 0x0000, 0x0000, {
	internal(c, 1);
	c->TMP1 = r32_r(c, 7) - 2;
	r32_w(c, 7, c->TMP1);
	write16(c, c->TMP1, c->NPC);
	c->TMP1 = r32_r(c, 7) - 2;
	r32_w(c, 7, c->TMP1);
	write16(c, c->TMP1, (c->CCR << 8) | ((c->NPC >> 16) & 0xff));
	if(exr_in_stack()) {
		c->TMP1 = r32_r(c, 7) - 2;
		r32_w(c, 7, c->TMP1);
		write16(c, c->TMP1, c->EXR << 8);
	}
	c->taken_irq_vector = trapa_setup(c) + ((c->IR[0] >> 4) & 3);
	if(true) {
		c->IR[0] = read16i(c, 4*c->taken_irq_vector);
		c->IR[1] = read16i(c, 4*c->taken_irq_vector+2);
		c->PC = (c->IR[0] << 16) | c->IR[1];
	} else {
		c->PC = read16i(c, 2*c->taken_irq_vector);
	}
	internal(c, 1);
	update_irq_filter(c);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bt_rel16_5800, 1, 0, 0x5800, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(true)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bf_rel16_5810, 1, 0, 0x5810, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(false)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bhi_rel16_5820, 1, 0, 0x5820, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(!(c->CCR & (F_C|F_Z)))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bls_rel16_5830, 1, 0, 0x5830, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(c->CCR & (F_C|F_Z))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bcc_rel16_5840, 1, 0, 0x5840, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(!(c->CCR & F_C))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bcs_rel16_5850, 1, 0, 0x5850, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(c->CCR & F_C)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bne_rel16_5860, 1, 0, 0x5860, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(!(c->CCR & F_Z))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(beq_rel16_5870, 1, 0, 0x5870, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(c->CCR & F_Z)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bvc_rel16_5880, 1, 0, 0x5880, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(!(c->CCR & F_V))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bvs_rel16_5890, 1, 0, 0x5890, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(c->CCR & F_V)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bpl_rel16_58a0, 1, 0, 0x58a0, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(!(c->CCR & F_N))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bmi_rel16_58b0, 1, 0, 0x58b0, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(c->CCR & F_N)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bge_rel16_58c0, 1, 0, 0x58c0, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(!((c->CCR & (F_N|F_V)) == F_N || (c->CCR & (F_N|F_V)) == F_V))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(blt_rel16_58d0, 1, 0, 0x58d0, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if((c->CCR & (F_N|F_V)) == F_N || (c->CCR & (F_N|F_V)) == F_V)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bgt_rel16_58e0, 1, 0, 0x58e0, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if(!((c->CCR & F_Z) || (c->CCR & (F_N|F_V)) == F_N || (c->CCR & (F_N|F_V)) == F_V))
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(ble_rel16_58f0, 1, 0, 0x58f0, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->PC + (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP2 = read16i(c, c->TMP1);
	if((c->CCR & F_Z) || (c->CCR & (F_N|F_V)) == F_N || (c->CCR & (F_N|F_V)) == F_V)
		prefetch_switch(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(jmp_r32h_5900, 1, 0, 0x5900, 0xff8f, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->PC = r32_r(c, c->IR[0] >> 4);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(jmp_abs24e_5a00, 1, 0, 0x5a00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 1);
	c->PC = ((c->IR[0] & 0xff) << 16) | c->IR[1];
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(jmp_abs8i_5b00, 1, 0, 0x5b00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	if(true) {
		c->TMP1 = read16(c, c->IR[0] & 0xff) << 16;
		c->TMP1 |= read16(c, (c->IR[0] & 0xff) + 2);
		c->PC = c->TMP1;
	} else {
		c->PC = read16(c, c->IR[0] & 0xff);
	}
	internal(c, 1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bsr_rel16_5c00, 1, 0, 0x5c00, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 1);
	c->TMP2 = c->PC;
	c->PC += (int16_t) (c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	if(true) {
		c->TMP1 = r32_r(c, 7) - 4;
		r32_w(c, 7, c->TMP1);
		write16(c, c->TMP1, c->TMP2 >> 16);
		write16(c, c->TMP1+2, c->TMP2);
	} else {
		c->TMP1 = r32_r(c, 7) - 2;
		r32_w(c, 7, c->TMP1);
		write16(c, c->TMP1, c->TMP2);
	}
	prefetch_done(c);
})
H8_OP(jsr_r32h_5d00, 1, 0, 0x5d00, 0xff8f, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->PIR = read16i(c, c->PC);
	c->TMP2 = c->PC;
	c->PC = r32_r(c, c->IR[0] >> 4);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	if(true) {
		c->TMP1 = r32_r(c, 7) - 4;
		r32_w(c, 7, c->TMP1);
		write16(c, c->TMP1, c->TMP2 >> 16);
		write16(c, c->TMP1+2, c->TMP2);
	} else {
		c->TMP1 = r32_r(c, 7) - 2;
		r32_w(c, 7, c->TMP1);
		write16(c, c->TMP1, c->TMP2);
	}
	prefetch_done(c);
})
H8_OP(jsr_abs24e_5e00, 1, 0, 0x5e00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 1);
	c->TMP2 = c->PC;
	c->PC = ((c->IR[0] & 0xff) << 16) | c->IR[1];
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	if(true) {
		c->TMP1 = r32_r(c, 7) - 4;
		r32_w(c, 7, c->TMP1);
		write16(c, c->TMP1, c->TMP2 >> 16);
		write16(c, c->TMP1+2, c->TMP2);
	} else {
		c->TMP1 = r32_r(c, 7) - 2;
		r32_w(c, 7, c->TMP1);
		write16(c, c->TMP1, c->TMP2);
	}
	prefetch_done(c);
})
H8_OP(jsr_abs8i_5f00, 1, 0, 0x5f00, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->PIR = read16i(c, c->PC);
	c->TMP2 = c->PC;
	if(true) {
		c->TMP1 = read16(c, c->IR[0] & 0xff) << 16;
		c->TMP1 |= read16(c, (c->IR[0] & 0xff) + 2);
		c->PC = c->TMP1;
	} else {
		c->PC = read16(c, c->IR[0] & 0xff);
	}
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	if(true) {
		c->TMP1 = r32_r(c, 7) - 4;
		r32_w(c, 7, c->TMP1);
		write16(c, c->TMP1, c->TMP2 >> 16);
		write16(c, c->TMP1+2, c->TMP2);
	} else {
		c->TMP1 = r32_r(c, 7) - 2;
		r32_w(c, 7, c->TMP1);
		write16(c, c->TMP1, c->TMP2);
	}
	prefetch_done(c);
})
H8_OP(bset_r8h_r8l_6000, 1, 0, 0x6000, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	c->TMP1 |= 1 << ((r8_r(c, c->IR[0] >> 4)) & 7);
	r8_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bnot_r8h_r8l_6100, 1, 0, 0x6100, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	c->TMP1 ^= 1 << ((r8_r(c, c->IR[0] >> 4)) & 7);
	r8_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bclr_r8h_r8l_6200, 1, 0, 0x6200, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	c->TMP1 &= ~(1 << ((r8_r(c, c->IR[0] >> 4)) & 7));
	r8_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(btst_r8h_r8l_6300, 1, 0, 0x6300, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	if(c->TMP1 & (1 << ((r8_r(c, c->IR[0] >> 4)) & 7)))
		c->CCR &= ~F_Z;
	else
		c->CCR |= F_Z;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(or_w_r16h_r16l_6400, 1, 0, 0x6400, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r16_r(c, c->IR[0] >> 4) | r16_r(c, c->IR[0]);
	set_nzv16(c, c->TMP1);
	r16_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(xor_w_r16h_r16l_6500, 1, 0, 0x6500, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r16_r(c, c->IR[0] >> 4) ^ r16_r(c, c->IR[0]);
	set_nzv16(c, c->TMP1);
	r16_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(and_w_r16h_r16l_6600, 1, 0, 0x6600, 0xff00, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r16_r(c, c->IR[0] >> 4) & r16_r(c, c->IR[0]);
	set_nzv16(c, c->TMP1);
	r16_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bst_imm3_r8l_6700, 1, 0, 0x6700, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	if(c->CCR & F_C)
		c->TMP1 |= 1 << ((c->IR[0] >> 4) & 7);
	else
		c->TMP1 &= ~(1 << ((c->IR[0] >> 4) & 7));
	r8_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bist_imm3_r8l_6780, 1, 0, 0x6780, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	if(!(c->CCR & F_C))
		c->TMP1 |= 1 << ((c->IR[0] >> 4) & 7);
	else
		c->TMP1 &= ~(1 << ((c->IR[0] >> 4) & 7));
	r8_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(mov_b_r32ih_r8l_6800, 1, 0, 0x6800, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = read8(c, r32_r(c, c->IR[0] >> 4));
	set_nzv8(c, c->TMP1);
	r8_w(c, c->IR[0], c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_b_r8l_r32ih_6880, 1, 0, 0x6880, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r8_r(c, c->IR[0]);
	set_nzv8(c, c->TMP1);
	write8(c, r32_r(c, c->IR[0] >> 4), c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_w_r32ih_r16l_6900, 1, 0, 0x6900, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = read16(c, r32_r(c, c->IR[0] >> 4));
	set_nzv16(c, c->TMP1);
	r16_w(c, c->IR[0], c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_w_r16l_r32ih_6980, 1, 0, 0x6980, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r16_r(c, c->IR[0]);
	set_nzv16(c, c->TMP1);
	write16(c, r32_r(c, c->IR[0] >> 4), c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_b_abs16_r8l_6a00, 1, 0, 0x6a00, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = read8(c, (int16_t) (c->IR[1]));
	set_nzv8(c, c->TMP1);
	r8_w(c, c->IR[0], c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_b_abs32_r8l_6a20, 1, 0, 0x6a20, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = read8(c, (c->IR[1] << 16) | c->IR[2]);
	set_nzv8(c, c->TMP1);
	r8_w(c, c->IR[0], c->TMP1);
	prefetch_done(c);
})
H8_OP(movfpe_abs16_r8l_6a40, 1, 0, 0x6a40, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	// TODO: timing
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = read8(c, (int16_t) (c->IR[1]));
	set_nzv8(c, c->TMP1);
	r8_w(c, c->IR[0], c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_b_r8l_abs16_6a80, 1, 0, 0x6a80, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r8_r(c, c->IR[0]);
	set_nzv8(c, c->TMP1);
	write8(c, (int16_t) (c->IR[1]), c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_b_r8l_abs32_6aa0, 1, 0, 0x6aa0, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r8_r(c, c->IR[0]);
	set_nzv8(c, c->TMP1);
	write8(c, (c->IR[1] << 16) | c->IR[2], c->TMP1);
	prefetch_done(c);
})
H8_OP(movtpe_r8l_abs16_6ac0, 1, 0, 0x6ac0, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	// TODO: timing
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r8_r(c, c->IR[0]);
	set_nzv8(c, c->TMP1);
	write8(c, (int16_t) (c->IR[1]), c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_w_abs16_r16l_6b00, 1, 0, 0x6b00, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = read16(c, (int16_t) (c->IR[1]));
	set_nzv16(c, c->TMP1);
	r16_w(c, c->IR[0], c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_w_abs32_r16l_6b20, 1, 0, 0x6b20, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = read16(c, (c->IR[1] << 16) | c->IR[2]);
	set_nzv16(c, c->TMP1);
	r16_w(c, c->IR[0], c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_w_r16l_abs16_6b80, 1, 0, 0x6b80, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r16_r(c, c->IR[0]);
	set_nzv16(c, c->TMP1);
	write16(c, (int16_t) (c->IR[1]), c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_w_r16l_abs32_6ba0, 1, 0, 0x6ba0, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r16_r(c, c->IR[0]);
	set_nzv16(c, c->TMP1);
	write16(c, (c->IR[1] << 16) | c->IR[2], c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_b_r32ph_r8l_6c00, 1, 0, 0x6c00, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 1);
	c->TMP1 = read8(c, c->TMP2);
	c->TMP2 += 1;
	r32_w(c, c->IR[0] >> 4, c->TMP2);
	set_nzv8(c, c->TMP1);
	r8_w(c, c->IR[0], c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_b_r8l_pr32h_6c80, 1, 0, 0x6c80, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 1);
	c->TMP2 -= 1;
	r32_w(c, c->IR[0] >> 4, c->TMP2);
	set_nzv8(c, c->TMP1);
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_w_r32ph_r16l_6d00, 1, 0, 0x6d00, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 1);
	c->TMP1 = read16(c, c->TMP2);
	c->TMP2 += 2;
	r32_w(c, c->IR[0] >> 4, c->TMP2);
	set_nzv16(c, c->TMP1);
	r16_w(c, c->IR[0], c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_w_r16l_pr32h_6d80, 1, 0, 0x6d80, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r16_r(c, c->IR[0]);
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	internal(c, 1);
	c->TMP2 -= 2;
	r32_w(c, c->IR[0] >> 4, c->TMP2);
	set_nzv16(c, c->TMP1);
	write16(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(mov_b_r32d16h_r8l_6e00, 1, 0, 0x6e00, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[0] >> 4) + (int16_t) (c->IR[1]);
	c->TMP2 = read8(c, c->TMP1);
	set_nzv8(c, c->TMP2);
	r8_w(c, c->IR[0], c->TMP2);
	prefetch_done(c);
})
H8_OP(mov_b_r8l_r32d16h_6e80, 1, 0, 0x6e80, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[0] >> 4) + (int16_t) (c->IR[1]);
	c->TMP2 = r8_r(c, c->IR[0]);
	set_nzv8(c, c->TMP2);
	write8(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(mov_w_r32d16h_r16l_6f00, 1, 0, 0x6f00, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[0] >> 4) + (int16_t) (c->IR[1]);
	c->TMP2 = read16(c, c->TMP1);
	set_nzv16(c, c->TMP2);
	r16_w(c, c->IR[0], c->TMP2);
	prefetch_done(c);
})
H8_OP(mov_w_r16l_r32d16h_6f80, 1, 0, 0x6f80, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[0] >> 4) + (int16_t) (c->IR[1]);
	c->TMP2 = r16_r(c, c->IR[0]);
	set_nzv16(c, c->TMP2);
	write16(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(bset_imm3_r8l_7000, 1, 0, 0x7000, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	c->TMP1 |= 1 << ((c->IR[0] >> 4) & 7);
	r8_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bnot_imm3_r8l_7100, 1, 0, 0x7100, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	c->TMP1 ^= 1 << ((c->IR[0] >> 4) & 7);
	r8_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bclr_imm3_r8l_7200, 1, 0, 0x7200, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	c->TMP1 &= ~(1 << ((c->IR[0] >> 4) & 7));
	r8_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(btst_imm3_r8l_7300, 1, 0, 0x7300, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	if(c->TMP1 & (1 << ((c->IR[0] >> 4) & 7)))
		c->CCR &= ~F_Z;
	else
		c->CCR |= F_Z;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bor_imm3_r8l_7400, 1, 0, 0x7400, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	if(c->TMP1 & (1 << ((c->IR[0] >> 4) & 7)))
		c->CCR |= F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bior_imm3_r8l_7480, 1, 0, 0x7480, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	if(!(c->TMP1 & (1 << ((c->IR[0] >> 4) & 7))))
		c->CCR |= F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bxor_imm3_r8l_7500, 1, 0, 0x7500, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	if(c->TMP1 & (1 << ((c->IR[0] >> 4) & 7)))
		c->CCR ^= F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bixor_imm3_r8l_7580, 1, 0, 0x7580, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	if(!(c->TMP1 & (1 << ((c->IR[0] >> 4) & 7))))
		c->CCR ^= F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(band_imm3_r8l_7600, 1, 0, 0x7600, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	if(!(c->TMP1 & (1 << ((c->IR[0] >> 4) & 7))))
		c->CCR &= ~F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(biand_imm3_r8l_7680, 1, 0, 0x7680, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	if(c->TMP1 & (1 << ((c->IR[0] >> 4) & 7)))
		c->CCR &= ~F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bld_imm3_r8l_7700, 1, 0, 0x7700, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	if(c->TMP1 & (1 << ((c->IR[0] >> 4) & 7)))
		c->CCR |= F_C;
	else
		c->CCR &= ~F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bild_imm3_r8l_7780, 1, 0, 0x7780, 0xff80, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = r8_r(c, c->IR[0]);
	if(!(c->TMP1 & (1 << ((c->IR[0] >> 4) & 7))))
		c->CCR |= F_C;
	else
		c->CCR &= ~F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(mov_b_r32d32hh_r8l_78006a20, 2, 0, 0x7800, 0xff8f, 0x6a20, 0xfff0, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[3] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[0] >> 4) + (c->IR[2] << 16) + c->IR[3];
	c->TMP2 = read8(c, c->TMP1);
	set_nzv8(c, c->TMP2);
	r8_w(c, c->IR[1], c->TMP2);
	prefetch_done(c);
})
H8_OP(mov_b_r8l_r32d32hh_78006aa0, 2, 0, 0x7800, 0xff8f, 0x6aa0, 0xfff0, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[3] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[0] >> 4) + (c->IR[2] << 16) + c->IR[3];
	c->TMP2 = r8_r(c, c->IR[1]);
	set_nzv8(c, c->TMP2);
	write8(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(mov_w_r32d32hh_r16l_78006b20, 2, 0, 0x7800, 0xff8f, 0x6b20, 0xfff0, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[3] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[0] >> 4) + (c->IR[2] << 16) + c->IR[3];
	c->TMP2 = read16(c, c->TMP1);
	set_nzv16(c, c->TMP2);
	r16_w(c, c->IR[1], c->TMP2);
	prefetch_done(c);
})
H8_OP(mov_w_r16l_r32d32hh_78006ba0, 2, 0, 0x7800, 0xff8f, 0x6ba0, 0xfff0, 0x0000, 0x0000, {
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[3] = read16i(c, c->PC);
	c->PC += 2;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[0] >> 4) + (c->IR[2] << 16) + c->IR[3];
	c->TMP2 = r16_r(c, c->IR[1]);
	set_nzv16(c, c->TMP2);
	write16(c, c->TMP1, c->TMP2);
	prefetch_done(c);
})
H8_OP(mov_w_imm16_r16l_7900, 1, 0, 0x7900, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	set_nzv16(c, c->IR[1]);
	r16_w(c, c->IR[0], c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(add_w_imm16_r16l_7910, 1, 0, 0x7910, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	r16_w(c, c->IR[0], do_add16(c, r16_r(c, c->IR[0]), c->IR[1]));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(cmp_w_imm16_r16l_7920, 1, 0, 0x7920, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	do_sub16(c, r16_r(c, c->IR[0]), c->IR[1]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(sub_w_imm16_r16l_7930, 1, 0, 0x7930, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	r16_w(c, c->IR[0], do_sub16(c, r16_r(c, c->IR[0]), c->IR[1]));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(or_w_imm16_r16l_7940, 1, 0, 0x7940, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->IR[1] | r16_r(c, c->IR[0]);
	set_nzv16(c, c->TMP1);
	r16_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(xor_w_imm16_r16l_7950, 1, 0, 0x7950, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->IR[1] ^ r16_r(c, c->IR[0]);
	set_nzv16(c, c->TMP1);
	r16_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(and_w_imm16_r16l_7960, 1, 0, 0x7960, 0xfff0, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = c->IR[1] & r16_r(c, c->IR[0]);
	set_nzv16(c, c->TMP1);
	r16_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(mov_l_imm32_r32l_7a00, 1, 0, 0x7a00, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = (c->IR[1] << 16) | c->IR[2];
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(add_l_imm32_r32l_7a10, 1, 0, 0x7a10, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	r32_w(c, c->IR[0], do_add32(c, r32_r(c, c->IR[0]), (c->IR[1] << 16) | c->IR[2]));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(cmp_l_imm32_r32l_7a20, 1, 0, 0x7a20, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	do_sub32(c, r32_r(c, c->IR[0]), (c->IR[1] << 16) | c->IR[2]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(sub_l_imm32_r32l_7a30, 1, 0, 0x7a30, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	r32_w(c, c->IR[0], do_sub32(c, r32_r(c, c->IR[0]), (c->IR[1] << 16) | c->IR[2]));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(or_l_imm32_r32l_7a40, 1, 0, 0x7a40, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[0]) | ((c->IR[1] << 16) | c->IR[2]);
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(xor_l_imm32_r32l_7a50, 1, 0, 0x7a50, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[0]) ^ ((c->IR[1] << 16) | c->IR[2]);
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(and_l_imm32_r32l_7a60, 1, 0, 0x7a60, 0xfff8, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->IR[1] = read16i(c, c->PC);
	c->PC += 2;
	c->IR[2] = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 = r32_r(c, c->IR[0]) & ((c->IR[1] << 16) | c->IR[2]);
	set_nzv32(c, c->TMP1);
	r32_w(c, c->IR[0], c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(eepmov_b_7b5c598f, 2, 0, 0x7b5c, 0xffff, 0x598f, 0xffff, 0x0000, 0x0000, {
	while(r8_r(c, 4+8)) {
		c->TMP1 = read8(c, r32_r(c, 5));
		write8(c, r32_r(c, 6), c->TMP1);
		r32_w(c, 5, r32_r(c, 5)+1);
		r32_w(c, 6, r32_r(c, 6)+1);
		r8_w(c, 4+8, r8_r(c, 4+8)-1);
	}
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(eepmov_w_7bd4598f, 2, 0, 0x7bd4, 0xffff, 0x598f, 0xffff, 0x0000, 0x0000, {
	while(r16_r(c, 4)) {
		c->TMP1 = read8(c, r32_r(c, 5));
		write8(c, r32_r(c, 6), c->TMP1);
		r32_w(c, 5, r32_r(c, 5)+1);
		r32_w(c, 6, r32_r(c, 6)+1);
		r16_w(c, 4, r16_r(c, 4)-1);
	}
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(btst_r8h_r32ihh_7c006300, 2, 0, 0x7c00, 0xff8f, 0x6300, 0xff0f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	if(c->TMP1 & (1 << ((r8_r(c, c->IR[1] >> 4)) & 7)))
		c->CCR &= ~F_Z;
	else
		c->CCR |= F_Z;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(btst_imm3_r32ihh_7c007300, 2, 0, 0x7c00, 0xff8f, 0x7300, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	if(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7)))
		c->CCR &= ~F_Z;
	else
		c->CCR |= F_Z;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bor_imm3_r32ihh_7c007400, 2, 0, 0x7c00, 0xff8f, 0x7400, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	if(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7)))
		c->CCR |= F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bior_imm3_r32ihh_7c007480, 2, 0, 0x7c00, 0xff8f, 0x7480, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	if(!(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7))))
		c->CCR |= F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bxor_imm3_r32ihh_7c007500, 2, 0, 0x7c00, 0xff8f, 0x7500, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	if(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7)))
		c->CCR ^= F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bixor_imm3_r32ihh_7c007580, 2, 0, 0x7c00, 0xff8f, 0x7580, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	if(!(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7))))
		c->CCR ^= F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(band_imm3_r32ihh_7c007600, 2, 0, 0x7c00, 0xff8f, 0x7600, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	if(!(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7))))
		c->CCR &= ~F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(biand_imm3_r32ihh_7c007680, 2, 0, 0x7c00, 0xff8f, 0x7680, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	if(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7)))
		c->CCR &= ~F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bld_imm3_r32ihh_7c007700, 2, 0, 0x7c00, 0xff8f, 0x7700, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	if(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7)))
		c->CCR |= F_C;
	else
		c->CCR &= ~F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bild_imm3_r32ihh_7c007780, 2, 0, 0x7c00, 0xff8f, 0x7780, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	if(!(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7))))
		c->CCR |= F_C;
	else
		c->CCR &= ~F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bset_r8h_r32ihh_7d006000, 2, 0, 0x7d00, 0xff8f, 0x6000, 0xff0f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	c->TMP1 |= 1 << ((r8_r(c, c->IR[1] >> 4)) & 7);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(bnot_r8h_r32ihh_7d006100, 2, 0, 0x7d00, 0xff8f, 0x6100, 0xff0f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	c->TMP1 ^= 1 << ((r8_r(c, c->IR[1] >> 4)) & 7);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(bclr_r8h_r32ihh_7d006200, 2, 0, 0x7d00, 0xff8f, 0x6200, 0xff0f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	c->TMP1 &= ~(1 << ((r8_r(c, c->IR[1] >> 4)) & 7));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(bst_imm3_r32ihh_7d006700, 2, 0, 0x7d00, 0xff8f, 0x6700, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	if(c->CCR & F_C)
		c->TMP1 |= 1 << ((c->IR[1] >> 4) & 7);
	else
		c->TMP1 &= ~(1 << ((c->IR[1] >> 4) & 7));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(bist_imm3_r32ihh_7d006780, 2, 0, 0x7d00, 0xff8f, 0x6780, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	if(!(c->CCR & F_C))
		c->TMP1 |= 1 << ((c->IR[1] >> 4) & 7);
	else
		c->TMP1 &= ~(1 << ((c->IR[1] >> 4) & 7));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(bset_imm3_r32ihh_7d007000, 2, 0, 0x7d00, 0xff8f, 0x7000, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	c->TMP1 |= 1 << ((c->IR[1] >> 4) & 7);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(bnot_imm3_r32ihh_7d007100, 2, 0, 0x7d00, 0xff8f, 0x7100, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	c->TMP1 ^= 1 << ((c->IR[1] >> 4) & 7);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(bclr_imm3_r32ihh_7d007200, 2, 0, 0x7d00, 0xff8f, 0x7200, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = r32_r(c, c->IR[0] >> 4);
	c->TMP1 = read8(c, c->TMP2);
	c->TMP1 &= ~(1 << ((c->IR[1] >> 4) & 7));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(btst_r8h_abs8_7e006300, 2, 0, 0x7e00, 0xff00, 0x6300, 0xff0f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	if(c->TMP1 & (1 << ((r8_r(c, c->IR[1] >> 4)) & 7)))
		c->CCR &= ~F_Z;
	else
		c->CCR |= F_Z;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(btst_imm3_abs8_7e007300, 2, 0, 0x7e00, 0xff00, 0x7300, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	if(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7)))
		c->CCR &= ~F_Z;
	else
		c->CCR |= F_Z;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bor_imm3_abs8_7e007400, 2, 0, 0x7e00, 0xff00, 0x7400, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	if(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7)))
		c->CCR |= F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bior_imm3_abs8_7e007480, 2, 0, 0x7e00, 0xff00, 0x7480, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	if(!(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7))))
		c->CCR |= F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bxor_imm3_abs8_7e007500, 2, 0, 0x7e00, 0xff00, 0x7500, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	if(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7)))
		c->CCR ^= F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bixor_imm3_abs8_7e007580, 2, 0, 0x7e00, 0xff00, 0x7580, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	if(!(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7))))
		c->CCR ^= F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(band_imm3_abs8_7e007600, 2, 0, 0x7e00, 0xff00, 0x7600, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	if(!(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7))))
		c->CCR &= ~F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(biand_imm3_abs8_7e007680, 2, 0, 0x7e00, 0xff00, 0x7680, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	if(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7)))
		c->CCR &= ~F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bld_imm3_abs8_7e007700, 2, 0, 0x7e00, 0xff00, 0x7700, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	if(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7)))
		c->CCR |= F_C;
	else
		c->CCR &= ~F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bild_imm3_abs8_7e007780, 2, 0, 0x7e00, 0xff00, 0x7780, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	if(!(c->TMP1 & (1 << ((c->IR[1] >> 4) & 7))))
		c->CCR |= F_C;
	else
		c->CCR &= ~F_C;
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(bset_r8h_abs8_7f006000, 2, 0, 0x7f00, 0xff00, 0x6000, 0xff0f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	c->TMP1 |= 1 << ((r8_r(c, c->IR[1] >> 4)) & 7);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(bnot_r8h_abs8_7f006100, 2, 0, 0x7f00, 0xff00, 0x6100, 0xff0f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	c->TMP1 ^= 1 << ((r8_r(c, c->IR[1] >> 4)) & 7);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(bclr_r8h_abs8_7f006200, 2, 0, 0x7f00, 0xff00, 0x6200, 0xff0f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	c->TMP1 &= ~(1 << ((r8_r(c, c->IR[1] >> 4)) & 7));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(bst_imm3_abs8_7f006700, 2, 0, 0x7f00, 0xff00, 0x6700, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	if(c->CCR & F_C)
		c->TMP1 |= 1 << ((c->IR[1] >> 4) & 7);
	else
		c->TMP1 &= ~(1 << ((c->IR[1] >> 4) & 7));
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(bist_imm3_abs8_7f006780, 2, 0, 0x7f00, 0xff00, 0x6780, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	if(!(c->CCR & F_C))
		c->TMP1 |= 1 << ((c->IR[1] >> 4) & 7);
	else
		c->TMP1 &= ~(1 << ((c->IR[1] >> 4) & 7));
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(bset_imm3_abs8_7f007000, 2, 0, 0x7f00, 0xff00, 0x7000, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 |= 1 << ((c->IR[1] >> 4) & 7);
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(bnot_imm3_abs8_7f007100, 2, 0, 0x7f00, 0xff00, 0x7100, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 ^= 1 << ((c->IR[1] >> 4) & 7);
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(bclr_imm3_abs8_7f007200, 2, 0, 0x7f00, 0xff00, 0x7200, 0xff8f, 0x0000, 0x0000, {
	c->TMP2 = 0xffffff00 | c->IR[0];
	c->TMP1 = read8(c, c->TMP2);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	c->TMP1 &= ~(1 << ((c->IR[1] >> 4) & 7));
	write8(c, c->TMP2, c->TMP1);
	prefetch_done(c);
})
H8_OP(add_b_imm8_r8u_8000, 1, 0, 0x8000, 0xf000, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0] >> 8, do_add8(c, r8_r(c, c->IR[0] >> 8), c->IR[0]));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(addx_b_imm8_r8u_9000, 1, 0, 0x9000, 0xf000, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0] >> 8, do_addx8(c, r8_r(c, c->IR[0] >> 8), c->IR[0]));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(cmp_b_imm8_r8u_a000, 1, 0, 0xa000, 0xf000, 0x0000, 0x0000, 0x0000, 0x0000, {
	do_sub8(c, r8_r(c, c->IR[0] >> 8), c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(subx_b_imm8_r8u_b000, 1, 0, 0xb000, 0xf000, 0x0000, 0x0000, 0x0000, 0x0000, {
	r8_w(c, c->IR[0] >> 8, do_subx8(c, r8_r(c, c->IR[0] >> 8), c->IR[0]));
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(or_b_imm8_r8u_c000, 1, 0, 0xc000, 0xf000, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->IR[0] | r8_r(c, c->IR[0] >> 8);
	set_nzv8(c, c->TMP1);
	r8_w(c, c->IR[0] >> 8, c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(xor_b_imm8_r8u_d000, 1, 0, 0xd000, 0xf000, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->IR[0] ^ r8_r(c, c->IR[0] >> 8);
	set_nzv8(c, c->TMP1);
	r8_w(c, c->IR[0] >> 8, c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(and_b_imm8_r8u_e000, 1, 0, 0xe000, 0xf000, 0x0000, 0x0000, 0x0000, 0x0000, {
	c->TMP1 = c->IR[0] & r8_r(c, c->IR[0] >> 8);
	set_nzv8(c, c->TMP1);
	r8_w(c, c->IR[0] >> 8, c->TMP1);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_OP(mov_b_imm8_r8u_f000, 1, 0, 0xf000, 0xf000, 0x0000, 0x0000, 0x0000, 0x0000, {
	set_nzv8(c, c->IR[0]);
	r8_w(c, c->IR[0] >> 8, c->IR[0]);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done(c);
})
H8_STATE(reset, {
	c->CCR |= (true ? F_I : F_H);
	c->EXR = EXR_I | EXR_NC;
	if(true) {
		c->IR[0] = read16i(c, 0);
		c->IR[1] = read16i(c, 2);
		c->PC = (c->IR[0] << 16) | c->IR[1];
	} else {
		c->PC = read16i(c, 0);
	}
	update_irq_filter(c);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done_noirq(c);
})
H8_STATE(irq, {
	internal(c, 1);
	c->TMP1 = r32_r(c, 7) - 2;
	r32_w(c, 7, c->TMP1);
	write16(c, c->TMP1, c->NPC);
	c->TMP1 = r32_r(c, 7) - 2;
	r32_w(c, 7, c->TMP1);
	write16(c, c->TMP1, (c->CCR << 8) | ((c->NPC >> 16) & 0xff));
	if(exr_in_stack()) {
		c->TMP1 = r32_r(c, 7) - 2;
		r32_w(c, 7, c->TMP1);
		write16(c, c->TMP1, c->EXR << 8);
	}
	if(true) {
		c->IR[0] = read16i(c, 4*c->taken_irq_vector);
		c->IR[1] = read16i(c, 4*c->taken_irq_vector+2);
		c->PC = (c->IR[0] << 16) | c->IR[1];
	} else {
		c->PC = read16i(c, 2*c->taken_irq_vector);
	}
	internal(c, 1);
	irq_setup(c);
	update_irq_filter(c);
	interrupt_taken(c);
	c->NPC = c->PC & 0xffffff;
	c->PIR = read16i(c, c->PC);
	c->PC += 2;
	prefetch_done_noirq(c);
})
