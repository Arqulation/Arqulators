/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// What MAME's uPD7810 uses of MAME: its lines and ports go to pins[0], and its memory is upd7810lock.cpp's
#define BIT(x,n) (((x)>>(n))&1)
typedef unsigned offs_t;
union PAIR { struct { uint8_t l,h,h2,h3; } b; struct { uint16_t l,h; } w; uint32_t d; };
enum { CLEAR_LINE, ASSERT_LINE, INPUT_LINE_NMI = 32 };
struct Pins { uint8_t in[8], analog[8]; int rxd; uint8_t out[8]; unsigned outs[8]; };
extern Pins pins[2];
struct stubmem { uint8_t read_byte(unsigned a); void write_byte(unsigned a, uint8_t v); };
struct stubview { bool on = false; void select(int) { on = true; } void disable() { on = false; } };
struct stubread { int n = 0; bool isunset() const { return false; } uint8_t operator()(int = 0, int = 0) { return n < 0 ? pins[0].rxd : n < 8 ? pins[0].in[n] : pins[0].analog[n - 8]; } };
struct stubwrite { int n = -1; void operator()(int v) { if (n >= 0) pins[0].out[n] = v, pins[0].outs[n]++; } };
struct stubread_a { stubread a[8]; stubread& operator[](int i) { return a[i]; } };
typedef stubwrite devcb_write_line, devcb_write8; typedef stubread devcb_read_line, devcb_read8;
struct address_space_config {}; typedef stubview memory_view;
#define logerror(...) ((void) 0)
#define fatalerror(...) abort()
#define standard_irq_callback(...) ((void) 0)
#define debugger_instruction_hook(...) ((void) 0)
#define debugger_wait_hook() ((void) 0)
#define tag() ""
