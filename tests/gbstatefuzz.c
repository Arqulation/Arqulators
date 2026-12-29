/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// gbstatefuzz seed count [jit] [old] [sram]: arqGB's save states as they come from a file or a netplay host,
// on cartridges made here, one for each mapper a header (or more than it) picks, on the Game Boy, the
// Color and the Advance. A state the console saved, at any point of a frame, loads and saves again byte
// for byte, into the console that saved it or a fresh one, and runs on as it would have; one made for
// another cartridge or model is refused, the console left as it was. Then count states damaged at random
// (bytes, and fields set to 0, all 1s, 7FFFFFFF, 80000000 or anything, most in the cartridge's and the
// PPU's) are loaded; one that loads saves again as it loaded, runs a frame, has every address read and
// written, and runs another. Built with -fsanitize=address,undefined it stops at an index past an array,
// a shift out of range or a bool that is neither. jit runs the recompiler where the host has one; old
// leaves out the refusals, for a core from before states were checked, which takes any; sram damages
// only the cartridge RAM's size, bank and switches, which then pointed reads and writes up to 2 MiB
// past sram.
#include "gb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__unix__)
#include <signal.h>
#include <unistd.h>
#endif

static uint64_t fuzzRandom;

static uint32_t next(void) {
	fuzzRandom = fuzzRandom * 6364136223846793005ull + 1442695040888963407ull;
	return (uint32_t) (fuzzRandom >> 33);
}

enum {
	FORM_PLAIN,
	FORM_MULTICART,
	FORM_SACHEN,
	FORM_NT,
	FORM_WISDOM_TREE,
	FORM_BBD,
	FORM_SINTAX,
	FORM_VAST_FAME,
	FORM_DUCK,
};

struct Cart {
	const char* name;
	uint8_t type, romCode, ramCode, form, duck;
	uint8_t* rom;
	size_t size;
};

static struct Cart carts[] = {
	{ "no mapper", 0x00, 0, 0, FORM_PLAIN, 0, NULL, 0 },
	{ "MBC1, 32 KiB of RAM", 0x03, 2, 3, FORM_PLAIN, 0, NULL, 0 },
	{ "MBC1 multicart", 0x01, 5, 0, FORM_MULTICART, 0, NULL, 0 },
	{ "MBC2", 0x06, 2, 0, FORM_PLAIN, 0, NULL, 0 },
	{ "MBC3, clock, 32 KiB of RAM", 0x10, 3, 3, FORM_PLAIN, 0, NULL, 0 },
	{ "MBC30, clock, 128 KiB of RAM", 0x10, 3, 4, FORM_PLAIN, 0, NULL, 0 },
	{ "MBC5, 128 KiB of RAM", 0x1B, 3, 4, FORM_PLAIN, 0, NULL, 0 },
	{ "MBC5, rumble, 8 KiB of RAM", 0x1E, 2, 2, FORM_PLAIN, 0, NULL, 0 },
	{ "HuC1", 0xFF, 2, 3, FORM_PLAIN, 0, NULL, 0 },
	{ "HuC3", 0xFE, 2, 3, FORM_PLAIN, 0, NULL, 0 },
	{ "MBC7", 0x22, 2, 0, FORM_PLAIN, 0, NULL, 0 },
	{ "camera", 0xFC, 3, 4, FORM_PLAIN, 0, NULL, 0 },
	{ "TAMA5", 0xFD, 2, 0, FORM_PLAIN, 0, NULL, 0 },
	{ "Sachen", 0x00, 2, 0, FORM_SACHEN, 0, NULL, 0 },
	{ "NT, newer", 0x1B, 3, 3, FORM_NT, 0, NULL, 0 },
	{ "Wisdom Tree", 0x00, 2, 0, FORM_WISDOM_TREE, 0, NULL, 0 },
	{ "BBD", 0x1B, 2, 3, FORM_BBD, 0, NULL, 0 },
	{ "Sintax", 0x1B, 2, 3, FORM_SINTAX, 0, NULL, 0 },
	{ "Vast Fame", 0x1B, 2, 3, FORM_VAST_FAME, 0, NULL, 0 },
	{ "Mega Duck, MD25S card", 0x00, 2, 0, FORM_DUCK, 1 + GB_DUCK_MD25S, NULL, 0 },
	{ "Mega Duck, MD2", 0x00, 2, 0, FORM_DUCK, 1 + GB_DUCK_MD2, NULL, 0 },
};
enum { CARTS = sizeof(carts) / sizeof(carts[0]) };

static const enum GBModel models[] = { GB_MODEL_DMG, GB_MODEL_CGB, GB_MODEL_AGB };
enum { MODELS = sizeof(models) / sizeof(models[0]), COMBOS = CARTS * MODELS, GOOD = 4 };

// The program each cartridge runs, assembled into it at 0200.
static uint8_t* code;
static unsigned at;

static void put(const uint8_t* bytes, size_t count) {
	memcpy(code + at, bytes, count);
	at += count;
}
#define OP(...) put((const uint8_t[]) { __VA_ARGS__ }, sizeof((const uint8_t[]) { __VA_ARGS__ }))

// A JR cc whose target comes later: its offset is filled in by land().
static unsigned jrForward(uint8_t opcode) {
	OP(opcode, 0);
	return at - 1;
}

static void land(unsigned from) {
	code[from] = (uint8_t) (at - (from + 1));
}

static void jrBack(uint8_t opcode, unsigned to) {
	OP(opcode, (uint8_t) (to - (at + 2)));
}

// Sound on, the timer, STAT's interrupts, the picture, the interrupts, the cartridge's RAM; then a loop
// that switches every bank, writes and reads cartridge RAM, work RAM and VRAM, reads LY, STAT, NR52
// and TIMA, runs OAM DMA (from high RAM), a Color's HDMA and a sound trigger every 16 turns, halts
// every 64, and turns the LCD off and on every 256. A Color game on a Color goes to double speed first.
static void assemble(uint8_t* rom) {
	code = rom;
	at = 0x200;
	OP(0xF3, 0x31, 0xFE, 0xFF);
	// A Color game only: a Color running another stops for good.
	if (rom[0x143] & 0x80) {
		OP(0xFE, 0x11);
		unsigned notColor = jrForward(0x20);
		OP(0x3E, 0x01, 0xE0, 0x4D, 0x10, 0x00);
		land(notColor);
	}
	unsigned routineAddress = at + 1;
	OP(0x21, 0, 0, 0x0E, 0x90, 0x06, 0x08);
	unsigned copy = at;
	OP(0x2A, 0xE2, 0x0C, 0x05);
	jrBack(0x20, copy);
	static const uint8_t setup[][2] = {
		{ 0x26, 0x80 }, { 0x24, 0x77 }, { 0x25, 0xFF }, { 0x11, 0x80 }, { 0x12, 0xF3 }, { 0x14, 0x87 }, { 0x1A, 0x80 },
		{ 0x1C, 0x20 }, { 0x1E, 0x87 }, { 0x21, 0xF1 }, { 0x23, 0x80 }, { 0x07, 0x05 }, { 0x41, 0x78 }, { 0x45, 0x40 },
		{ 0x4A, 0x30 }, { 0x4B, 0x50 }, { 0x47, 0xE4 }, { 0x48, 0xD2 }, { 0x40, 0xF3 }, { 0x0F, 0x00 }, { 0xFF, 0x1F },
	};
	for (size_t i = 0; i < sizeof(setup) / sizeof(setup[0]); ++i) {
		OP(0x3E, setup[i][1], 0xE0, setup[i][0]);
	}
	OP(0x3E, 0x0A, 0xEA, 0x00, 0x00, 0xFB, 0x06, 0x00);
	unsigned loop = at;
	OP(0x04, 0x78, 0xEA, 0x00, 0x20, 0xE6, 0x0F, 0xEA, 0x00, 0x40, 0xE0, 0x70, 0xE0, 0x4F);
	OP(0x21, 0x00, 0xA0, 0x70, 0x7E, 0x26, 0xBF, 0x70, 0xEA, 0x00, 0xC0, 0xEA, 0x00, 0x80);
	OP(0xF0, 0x44, 0xE0, 0x80, 0xF0, 0x41, 0xF0, 0x26, 0xF0, 0x05);
	OP(0x78, 0xE6, 0x0F);
	unsigned noDma = jrForward(0x20);
	OP(0x3E, 0xC0, 0xCD, 0x90, 0xFF);
	OP(0x3E, 0xC0, 0xE0, 0x51, 0x3E, 0x00, 0xE0, 0x52, 0x3E, 0x88, 0xE0, 0x53, 0x3E, 0x00, 0xE0, 0x54, 0x3E, 0x00, 0xE0,
	   0x55);
	OP(0x3E, 0x87, 0xE0, 0x14);
	land(noDma);
	OP(0x78, 0xE6, 0x3F);
	unsigned noHalt = jrForward(0x20);
	OP(0x76, 0x00);
	land(noHalt);
	OP(0x78, 0xFE, 0x80);
	unsigned noLcd = jrForward(0x20);
	OP(0x3E, 0x00, 0xE0, 0x40, 0x3E, 0xF3, 0xE0, 0x40);
	land(noLcd);
	OP(0xC3, (uint8_t) loop, (uint8_t) (loop >> 8));
	// OAM DMA from A's page, waiting out its 160 M-cycles in high RAM.
	rom[routineAddress] = (uint8_t) at;
	rom[routineAddress + 1] = (uint8_t) (at >> 8);
	OP(0xE0, 0x46, 0x3E, 0x28, 0x3D, 0x20, 0xFD, 0xC9);
}

static void build(struct Cart* c, int index) {
	c->size = (size_t) 0x8000 << c->romCode;
	uint8_t* rom = malloc(c->size);
	if (!rom) {
		exit(2);
	}
	c->rom = rom;
	fuzzRandom = 0x9E3779B97F4A7C15ull * (uint64_t) (index + 1);
	for (size_t i = 0; i < c->size; ++i) {
		rom[i] = (uint8_t) next();
	}
	// Entry (0100, and 0000 for the Mega Duck), the interrupts' vectors, the header, and nothing where a
	// second logo would tell a variant.
	memcpy(rom, (const uint8_t[]) { 0xC3, 0x00, 0x02 }, 3);
	for (int v = 0x40; v <= 0x60; v += 8) {
		rom[v] = 0xD9;
	}
	memcpy(rom + 0x100, (const uint8_t[]) { 0x00, 0xC3, 0x00, 0x02 }, 4);
	memset(rom + 0x104, 0, 0x30);
	memset(rom + 0x134, 0, 0x1C);
	memcpy(rom + 0x134, "GBSTATE", 7);
	rom[0x143] = index & 1 ? 0x80 : 0x00;
	rom[0x144] = rom[0x145] = '0';
	rom[0x147] = c->type;
	rom[0x148] = c->romCode;
	rom[0x149] = c->ramCode;
	rom[0x14B] = 0x33;
	memset(rom + 0x184, 0, 0x30);
	rom[0x7FFF] = 0x55;
	assemble(rom);
	switch (c->form) {
	case FORM_MULTICART:
		memcpy(rom + 0x40104, rom + 0x104, 0x30);
		break;
	case FORM_SACHEN:
		rom[0x104] = 0xCE;
		rom[0x144] = 0xED;
		rom[0x114] = 0x66;
		break;
	case FORM_NT:
		rom[0x144] = 'M';
		rom[0x145] = 'K';
		break;
	case FORM_WISDOM_TREE:
		memset(rom + 0xF0, 0, 0x10);
		memset(rom + 0x134, 0, 0x18);
		memcpy(rom + 0x1000, "WISDOM TREE", 11);
		break;
	case FORM_BBD:
	case FORM_SINTAX:
	case FORM_VAST_FAME: {
		// The second logo's bytes, by their sum alone.
		unsigned sum = c->form == FORM_BBD ? 4639 : c->form == FORM_SINTAX ? 4125 : 4844;
		memset(rom + 0x184, sum / 0x30, 0x30);
		rom[0x185] += sum % 0x30;
		break;
	}
	default:
		break;
	}
	uint8_t check = 0;
	for (int i = 0x134; i < 0x14D; ++i) {
		check = (uint8_t) (check - rom[i] - 1);
	}
	rom[0x14D] = c->form == FORM_WISDOM_TREE ? 0xE7 : check;
}

static size_t stateSize;
static int failures;
static bool useJit, takesAny;

static void fail(const char* what, const struct Cart* c, enum GBModel model) {
	printf("FAIL %s: %s, model %d\n", what, c->name, (int) model);
	++failures;
}

static void power(struct GB* gb, const struct Cart* c, enum GBModel model, unsigned quarters) {
	if (gb->jit) {
		gbJitDeinit(gb);
	}
	gb->megaDuck = c->duck;
	gb->cpuQuarters = (uint8_t) quarters;
	// As a frontend with its own picture: without one, a state within a line drawn dot by dot takes the
	// place of the frame's next line until that is drawn.
	static uint32_t picture[GB_HEIGHT * GB_WIDTH];
	gb->video = picture;
	if (!gbLoad(gb, c->rom, c->size, model)) {
		printf("FAIL not loaded: %s\n", c->name);
		exit(1);
	}
	if (useJit) {
		gbJitInit(gb);
	}
}

static void runFor(struct GB* gb, uint32_t dots) {
	gb->audioCount = 0;
	gbRunFor(gb, &dots);
}

// The fields gbLoad sets up from the cartridge: a state with any other is refused. (Another model's is
// taken, outside the boot ROM: see roundTrips.)
static const struct {
	uint32_t offset, size;
} fixed[] = {
#define FIXED(field) { offsetof(struct GB, field), sizeof(((struct GB*) 0)->field) }
	FIXED(cart.mapper), FIXED(cart.hasRam), FIXED(cart.hasBattery), FIXED(cart.hasRtc),
	FIXED(cart.mbc1Multicart), FIXED(cart.romBanks), FIXED(cart.ramSize), FIXED(cart.variant), FIXED(cart.mbc30),
	FIXED(cart.bank0Mapped), FIXED(cart.duckKind),
#undef FIXED
};

static uint8_t* good[COMBOS][GOOD];
static uint8_t *saved, *again, *damaged;
static struct GB* snapshot;

// States saved through a run: each loads into the console that saved it, and into a fresh one, and saves
// again the same; loaded, the console runs on to the same state. Some are kept for damaging.
static void roundTrips(struct GB* gb, struct GB* other, int combo) {
	const struct Cart* c = &carts[combo / MODELS];
	enum GBModel model = models[combo % MODELS];
	unsigned quarters = combo % 4 == 3 ? 7 : 4;
	power(gb, c, model, quarters);
	power(other, c, model, quarters);
	if (combo % MODELS == 0) {
		printf("%s: mapper %d, variant %d, %u KiB of RAM\n", c->name, gb->cart.mapper, gb->cart.variant,
		       gb->cart.ramSize / 1024);
	}
	for (int i = 0; i < 48; ++i) {
		runFor(gb, 1 + next() % 30000);
		gbSaveState(gb, saved);
		if (!gbLoadState(gb, saved, stateSize)) {
			fail("own state refused", c, model);
			return;
		}
		gbSaveState(gb, again);
		if (memcmp(saved, again, stateSize)) {
			fail("own state changed by loading", c, model);
		}
		if (!gbLoadState(other, saved, stateSize)) {
			fail("state refused by a fresh console", c, model);
			return;
		}
		gbSaveState(other, again);
		if (memcmp(saved, again, stateSize)) {
			fail("state changed by loading into a fresh console", c, model);
		}
		if (i % 8 == 5) {
			uint32_t dots = 1 + next() % 80000;
			runFor(gb, dots);
			gbSaveState(gb, again);
			gbLoadState(gb, saved, stateSize);
			runFor(gb, dots);
			gbSaveState(gb, damaged);
			if (memcmp(again, damaged, stateSize)) {
				fail("console ran on differently from a loaded state", c, model);
			}
		}
		if (i % 12 == 11) {
			memcpy(good[combo][i / 12], saved, stateSize);
		}
	}

	// Another cartridge's or model's state: each of those fields changed in turn, and a state in the
	// boot ROM where there is none.
	if (takesAny) {
		return;
	}
	for (size_t f = 0; f <= sizeof(fixed) / sizeof(fixed[0]); ++f) {
		memcpy(damaged, saved, stateSize);
		if (f < sizeof(fixed) / sizeof(fixed[0])) {
			damaged[fixed[f].offset] ^= 0x01;
		} else {
			damaged[offsetof(struct GB, bootMapped)] = 1;
		}
		memcpy(snapshot, gb, sizeof(*gb));
		if (gbLoadState(gb, damaged, stateSize)) {
			bool boot = f == sizeof(fixed) / sizeof(fixed[0]);
			fail(boot ? "a boot ROM's state taken" : "another cartridge's state taken", c, model);
			gbLoadState(gb, saved, stateSize);
		} else if (memcmp(snapshot, gb, sizeof(*gb))) {
			fail("refused state changed the console", c, model);
		}
	}
	memcpy(snapshot, gb, sizeof(*gb));
	if (gbLoadState(gb, saved, stateSize - 1) || memcmp(snapshot, gb, sizeof(*gb))) {
		fail("short state taken", c, model);
	}
	// Another model's state is taken and runs; a model that doesn't exist is refused.
	memcpy(damaged, saved, stateSize);
	damaged[offsetof(struct GB, model)] = model == GB_MODEL_DMG ? GB_MODEL_CGB : GB_MODEL_DMG;
	damaged[offsetof(struct GB, bootMapped)] = 0;
	if (!gbLoadState(gb, damaged, stateSize)) {
		fail("another model's state refused", c, model);
	} else {
		runFor(gb, 70224);
	}
	gbLoadState(gb, saved, stateSize);
	damaged[offsetof(struct GB, model)] = GB_MODEL_AGB + 1;
	memcpy(snapshot, gb, sizeof(*gb));
	if (gbLoadState(gb, damaged, stateSize) || memcmp(snapshot, gb, sizeof(*gb))) {
		fail("a model that doesn't exist taken", c, model);
	}
}

// Where damage does something: everything but VRAM, work RAM, cartridge RAM, the frame and the sound,
// which take any bytes.
static const struct {
	uint32_t start, end;
} regions[] = {
	{ 0, offsetof(struct GB, vram) },
	{ offsetof(struct GB, oam), offsetof(struct GB, sram) },
	{ offsetof(struct GB, audioCount), offsetof(struct GB, audioCount) + 4 },
	{ offsetof(struct GB, frameCount), 0 },
};

static const struct {
	uint32_t start, size;
} parts[] = {
	{ offsetof(struct GB, cart), sizeof(((struct GB*) 0)->cart) },
	{ offsetof(struct GB, ppu), sizeof(((struct GB*) 0)->ppu) },
	{ offsetof(struct GB, cart), sizeof(((struct GB*) 0)->cart) },
	{ offsetof(struct GB, ppu), sizeof(((struct GB*) 0)->ppu) },
	{ offsetof(struct GB, apu), sizeof(((struct GB*) 0)->apu) },
	{ offsetof(struct GB, dma), sizeof(((struct GB*) 0)->dma) },
	{ offsetof(struct GB, timer), sizeof(((struct GB*) 0)->timer) },
	{ offsetof(struct GB, cpu), offsetof(struct GB, ppu) - offsetof(struct GB, cpu) },
};

static uint32_t anywhere(void) {
	uint32_t total = 0;
	for (size_t i = 0; i < sizeof(regions) / sizeof(regions[0]); ++i) {
		total += (regions[i].end ? regions[i].end : stateSize) - regions[i].start;
	}
	uint32_t pick = next() % total;
	for (size_t i = 0; i < sizeof(regions) / sizeof(regions[0]); ++i) {
		uint32_t size = (regions[i].end ? regions[i].end : stateSize) - regions[i].start;
		if (pick < size) {
			return regions[i].start + pick;
		}
		pick -= size;
	}
	return 0;
}

static uint32_t value(void) {
	switch (next() % 6) {
	case 0:
		return 0;
	case 1:
		return 0xFFFFFFFF;
	case 2:
		return 0x7FFFFFFF;
	case 3:
		return 0x80000000;
	case 4:
		return next() % 32;
	default:
		return next() << 16 ^ next();
	}
}

static void setField(uint8_t* state, uint32_t offset, unsigned width, uint32_t v) {
	if (offset + width > stateSize) {
		return;
	}
	// A narrower field gets the value's top bits where they say more (7F, 80), else its low bits.
	if (width < 4 && (v == 0x7FFFFFFF || v == 0x80000000)) {
		v >>= 32 - 8 * width;
	}
	memcpy(state + offset, &v, width);
}

static void damageCartRam(uint8_t* state) {
	setField(state, offsetof(struct GB, cart.ramSize), 4, value());
	state[offsetof(struct GB, cart.ramBank)] = (uint8_t) next();
	state[offsetof(struct GB, cart.ramEnabled)] = 1;
	state[offsetof(struct GB, cart.hasRam)] = 1;
}

static void damage(uint8_t* state, bool cartRamOnly) {
	if (cartRamOnly) {
		damageCartRam(state);
		return;
	}
	uint32_t how = next() % 8;
	if (how < 2) {
		for (uint32_t n = 1 + next() % 8; n; --n) {
			state[anywhere()] = (uint8_t) next();
		}
	} else if (how < 5) {
		for (uint32_t n = 1 + next() % 4; n; --n) {
			unsigned width = 1u << next() % 3;
			uint32_t offset;
			if (how == 4) {
				offset = anywhere() & ~(width - 1);
			} else {
				size_t p = next() % (sizeof(parts) / sizeof(parts[0]));
				offset = parts[p].start + (next() % (parts[p].size / width)) * width;
			}
			setField(state, offset, width, value());
		}
	} else if (how == 5) {
		damageCartRam(state);
	} else {
		for (uint32_t n = 32 + next() % 224; n; --n) {
			size_t p = next() % 5;
			state[parts[p].start + next() % parts[p].size] = (uint8_t) next();
		}
	}
}

#if defined(__unix__)
static volatile sig_atomic_t iteration;

// Where it was, in a build with the sanitizers.
void __sanitizer_print_stack_trace(void) __attribute__((weak));

static void stuck(int sig) {
	(void) sig;
	char message[80] = "FAIL stuck for a minute on damaged state ";
	size_t length = strlen(message);
	char digits[20];
	int count = 0;
	for (unsigned long n = (unsigned long) iteration; count == 0 || n; n /= 10) {
		digits[count++] = (char) ('0' + n % 10);
	}
	while (count) {
		message[length++] = digits[--count];
	}
	message[length++] = '\n';
	if (write(1, message, length) < 0) {
		_exit(3);
	}
	if (__sanitizer_print_stack_trace) {
		__sanitizer_print_stack_trace();
	}
	_exit(3);
}
#endif

int main(int argc, char** argv) {
	if (argc < 3) {
		fprintf(stderr, "gbstatefuzz seed count [jit] [old] [sram]\n");
		return 2;
	}
	uint64_t seed = strtoull(argv[1], NULL, 10);
	uint64_t count = strtoull(argv[2], NULL, 10);
	bool cartRamOnly = false;
	for (int i = 3; i < argc; ++i) {
		useJit |= !strcmp(argv[i], "jit");
		takesAny |= !strcmp(argv[i], "old");
		cartRamOnly |= !strcmp(argv[i], "sram");
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	for (int i = 0; i < CARTS; ++i) {
		build(&carts[i], i);
	}
	fuzzRandom = seed;
	stateSize = gbStateSize();
	struct GB* gb = calloc(1, sizeof(struct GB));
	struct GB* other = calloc(1, sizeof(struct GB));
	snapshot = calloc(1, sizeof(struct GB));
	saved = malloc(stateSize);
	again = malloc(stateSize);
	damaged = malloc(stateSize);
	if (!gb || !other || !snapshot || !saved || !again || !damaged) {
		return 2;
	}
	// A ROM shorter than two banks, or not a power of two in size, is refused: it would be mapped past
	// its end. (A short copy of the first cartridge's, its header and all.)
	if (!takesAny) {
		static const size_t sizes[] = { 0x150, 0x4000, 0x6000, 0xC000 };
		for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
			if (gbLoad(gb, carts[0].rom, sizes[i], GB_MODEL_DMG)) {
				printf("FAIL a ROM of %zu bytes taken\n", sizes[i]);
				++failures;
			}
		}
	}
	for (int combo = 0; combo < COMBOS; ++combo) {
		for (int g = 0; g < GOOD; ++g) {
			good[combo][g] = malloc(stateSize);
			if (!good[combo][g]) {
				return 2;
			}
		}
	}
	power(gb, &carts[0], GB_MODEL_DMG, 4);
	if (useJit && !gb->jit) {
		printf("no recompiler on this host: the interpreter runs\n");
	}
	for (int combo = 0; combo < COMBOS; ++combo) {
		roundTrips(gb, other, combo);
	}
	printf("round trips and refusals: %d failures over %d cartridges and models\n", failures, COMBOS);

#if defined(__unix__)
	signal(SIGALRM, stuck);
#endif
	uint64_t loaded = 0, refused = 0;
	int combo = 0;
	for (uint64_t n = 0; n < count; ++n) {
		if (n && n % 1000 == 0) {
			printf("%llu damaged states: %llu loaded, %llu refused\n", (unsigned long long) n,
			       (unsigned long long) loaded, (unsigned long long) refused);
		}
		// Sixteen states in turn into one console, which a fresh load starts.
		if (n % 16 == 0) {
			combo = (int) (next() % COMBOS);
			power(gb, &carts[combo / MODELS], models[combo % MODELS], combo % 4 == 3 ? 7 : 4);
		}
		const struct Cart* c = &carts[combo / MODELS];
		enum GBModel model = models[combo % MODELS];
		memcpy(damaged, good[combo][next() % GOOD], stateSize);
		damage(damaged, cartRamOnly);
#if defined(__unix__)
		iteration = (sig_atomic_t) n;
		alarm(60);
#endif
		memcpy(snapshot, gb, sizeof(*gb));
		if (!gbLoadState(gb, damaged, stateSize)) {
			++refused;
			if (takesAny) {
				fail("an old core refused a state", c, model);
			}
			if (memcmp(snapshot, gb, sizeof(*gb))) {
				fail("refused damaged state changed the console", c, model);
			}
			continue;
		}
		++loaded;
		gbSaveState(gb, saved);
		if (!gbLoadState(gb, saved, stateSize)) {
			fail("a loaded damaged state, saved, was refused", c, model);
		}
		gbSaveState(gb, again);
		if (memcmp(saved, again, stateSize)) {
			fail("a loaded damaged state, saved, loaded differently", c, model);
		}
		gbRunFrame(gb);
		for (uint32_t a = 0; a < 0x10000; ++a) {
			gbRead(gb, (uint16_t) a);
		}
		for (uint32_t a = 0; a < 0x10000; ++a) {
			gbWrite(gb, (uint16_t) a, (uint8_t) next());
		}
		gbRunFrame(gb);
		gbSaveState(gb, saved);
	}
#if defined(__unix__)
	alarm(0);
#endif
	if (gb->jit) {
		gbJitDeinit(gb);
	}
	if (other->jit) {
		gbJitDeinit(other);
	}
	printf("%llu damaged states: %llu loaded, %llu refused; %d failures\n", (unsigned long long) count,
	       (unsigned long long) loaded, (unsigned long long) refused, failures);
	for (int combo = 0; combo < COMBOS; ++combo) {
		for (int g = 0; g < GOOD; ++g) {
			free(good[combo][g]);
		}
	}
	for (int i = 0; i < CARTS; ++i) {
		free(carts[i].rom);
	}
	free(gb);
	free(other);
	free(snapshot);
	free(saved);
	free(again);
	free(damaged);
	return failures ? 1 : 0;
}
