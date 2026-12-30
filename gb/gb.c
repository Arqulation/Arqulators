/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "dots.h"
#include "gb.h"

#include <string.h>

// The machine: loading, reset, the events and running a frame.

static void updateNext(struct GB* gb) {
	uint32_t best = gb->now + 0x40000000;
	for (uint32_t on = gb->eventsOn; on; on &= on - 1) {
		int i = __builtin_ctz(on);
		if (gbSince(gb->events[i], best) < 0) {
			best = gb->events[i];
		}
	}
	gb->nextEvent = best;
}

void gbSchedule(struct GB* gb, int event, uint32_t at) {
	gb->events[event] = at;
	gb->eventsOn |= 1u << event;
	// Sooner than the CPU expected: it stops to look.
	if (gbSince(at, gb->nextEvent) < 0) {
		gb->attention = true;
	}
	updateNext(gb);
}

void gbUnschedule(struct GB* gb, int event) {
	gb->eventsOn &= ~(1u << event);
	updateNext(gb);
}

// Runs every event due by now, earliest first.
void gbRunEvents(struct GB* gb) {
	++gb->eventRuns;
	for (;;) {
		int due = -1;
		for (uint32_t on = gb->eventsOn; on; on &= on - 1) {
			int i = __builtin_ctz(on);
			if (gbSince(gb->now, gb->events[i]) >= 0 && (due < 0 || gbSince(gb->events[i], gb->events[due]) < 0)) {
				due = i;
			}
		}
		if (due < 0) {
			break;
		}
		gb->eventsOn &= ~(1u << due);
		switch (due) {
		case GB_EVENT_PPU:
			gbPpuEvent(gb);
			break;
		case GB_EVENT_TIMER:
			gbTimerEvent(gb);
			break;
		case GB_EVENT_SERIAL:
			gbSerialEvent(gb);
			break;
		case GB_EVENT_DMA:
			gbDmaSync(gb);
			break;
		case GB_EVENT_HDMA:
			gbHdmaEvent(gb);
			break;
		case GB_EVENT_SPEED:
			gbSpeedEvent(gb);
			break;
		case GB_EVENT_STALL:
			gb->cpu.stalled = false;
			gb->attention = true;
			break;
		default:
			break;
		}
	}
	updateNext(gb);
}

void gbRequest(struct GB* gb, uint8_t irq) {
	gb->ifl |= irq;
	gb->attention = true;
}

// The speed switch (SameBoy's stop() and GB_advance_cycles()): to double speed 6 cycles on, back to
// single at once; the PPU stands still for 5 cycles (1 to double with an interrupt pending), and unless
// an interrupt is pending the CPU halts for 0x20008 cycles counted at each speed, the divider running.
enum { SWITCH_CYCLES = 0x20008, SWITCH_TO_DOUBLE = 6 };

static void setSpeed(struct GB* gb, bool doubleSpeed) {
	gbApuSync(gb);
	gbTimerSync(gb);
	// Compiled code counts its time for one speed (its block's key says which), so code that ran
	// into the switch (events run during an I/O access) leaves after the instruction, and the run
	// loop counts that instruction's cycles from here again at the new speed.
	if (gb->jitRunning) {
		gb->jitLeave = true;
		gb->jitSwitchFrom = (uint8_t) gb->mcycle;
		gb->jitSwitchAt = gb->now;
	}
	gb->doubleSpeed = doubleSpeed;
	gb->mcycle = doubleSpeed ? 2 : 4;
	gb->io[0x4D] = doubleSpeed ? 0x80 : 0;
	// The timer's next overflow and the serial transfer's end, at the divider's new rate.
	gbTimerEvent(gb);
	gbSerialReplan(gb);
}

void gbSpeedEvent(struct GB* gb) {
	struct GBCpu* cpu = &gb->cpu;
	if (cpu->switching == 1) {
		setSpeed(gb, true);
		if (cpu->halted) {
			cpu->switching = 2;
			// 4 dots short of the count, where SameBoy's CPU goes on (measured with gbsync).
			gbSchedule(gb, GB_EVENT_SPEED, gb->now + (SWITCH_CYCLES - SWITCH_TO_DOUBLE) / 2 - 4);
		} else {
			cpu->switching = 0;
		}
		return;
	}
	if (cpu->switching == 2) {
		cpu->switching = 0;
		cpu->halted = false;
		gb->attention = true;
	}
}

// STOP: on the Color with a speed switch armed, switches speed; otherwise sleeps until a button.
void gbStall(struct GB* gb, uint32_t dots) {
	gb->cpu.stalled = true;
	gbSchedule(gb, GB_EVENT_STALL, gb->now + dots);
}

void gbStop(struct GB* gb) {
	gb->attention = true;
	if (gb->cgbMode && (gb->io[0x4D] & 1)) {
		struct GBCpu* cpu = &gb->cpu;
		bool pending = gb->ie & gb->ifl & 0x1F;
		bool toDouble = !gb->doubleSpeed;
		gb->io[0x4D] &= 0x80;
		// A PPU half a dot late gives that back going to double speed.
		uint32_t freeze = pending ? (toDouble ? 1 : 0) : 5;
		if (toDouble && gb->ppu.halfDotLate) {
			gb->ppu.halfDotLate = false;
			freeze -= 1;
		}
		// The first return to normal speed leaves it half a dot later than the dots here count, the next
		// takes that back (Gambatte's lcd_offset and speedchange tests; ppu.c's halfLate).
		if (!toDouble && !pending && (gb->ppu.lcdc & 0x80)) {
			gb->ppu.carried = !gb->ppu.carried;
			freeze += gb->ppu.carried ? 1 : -1;
		}
		gbPpuFreeze(gb, freeze);
		if (!pending) {
			cpu->halted = true;
			cpu->justHalted = true;
		}
		if (toDouble) {
			cpu->switching = 1;
			gbSchedule(gb, GB_EVENT_SPEED, gb->now + SWITCH_TO_DOUBLE);
		} else {
			// Back at single speed the PPU is half a dot late again.
			gb->ppu.halfDotLate = gb->ppu.lcdc & 0x80;
			setSpeed(gb, false);
			if (!pending) {
				cpu->switching = 2;
				gbSchedule(gb, GB_EVENT_SPEED, gb->now + SWITCH_CYCLES);
			}
		}
		return;
	}
	gb->cpu.stopped = true;
}

// Work RAM as the original Game Boy's tends to come up: 256-byte blocks of mostly 0s and mostly 1s,
// alternating with address bit 8 and swapped by bit 11, with about one bit in fifty the other way.
// The stray bits come from a fixed seed, so every run starts alike.
static void powerOnRam(struct GB* gb) {
	uint32_t seed = 0x2F6E2B1;
	for (unsigned i = 0; i < GB_SIZE_WRAM; ++i) {
		uint8_t value = ((i >> 8) ^ (i >> 11)) & 1 ? 0xFF : 0x00;
		for (int bit = 0; bit < 8; ++bit) {
			seed ^= seed << 13;
			seed ^= seed >> 17;
			seed ^= seed << 5;
			if (seed % 50 == 0) {
				value ^= 1 << bit;
			}
		}
		gb->wram[i] = value;
	}
}

// The state the boot ROM leaves (Pan Docs, "Power Up Sequence").
// VRAM as the original Game Boy's boot ROM leaves it (Pan Docs, Power Up Sequence): the header's logo,
// each bit made 2x2, in tiles 1-24 from $8010, the (R) mark in tile $19, and both on the map. A Sachen
// cartridge shows the boot ROM its own logo through its scrambled address lines (arqGBA's): the first
// kind's from a half page up.
static void bootLogo(struct GB* gb) {
	static const uint8_t mark[8] = { 0x3C, 0x42, 0xB9, 0xA5, 0xB9, 0xA5, 0x42, 0x3C };
	uint8_t logo[0x30];
	for (int i = 0; i < 0x30; ++i) {
		if (gb->cart.mapper == GB_SACHEN) {
			uint16_t from = gb->rom[0x104] == 0xCE && gb->rom[0x144] == 0xED ? 0x184 : 0x104;
			logo[i] = gb->rom[gbCartSachenAddress(from + i)];
		} else {
			logo[i] = gb->rom[0x104 + i];
		}
	}
	uint8_t* tile = gb->vram + 0x10;
	for (int i = 0; i < 0x30; ++i) {
		for (int half = 1; half >= 0; --half) {
			uint8_t nibble = logo[i] >> (half * 4) & 0xF;
			uint8_t doubled = 0;
			for (int bit = 0; bit < 4; ++bit) {
				doubled |= (nibble >> bit & 1) * (3 << bit * 2);
			}
			tile[0] = tile[2] = doubled;
			tile += 4;
		}
	}
	for (int i = 0; i < 8; ++i) {
		gb->vram[0x190 + i * 2] = mark[i];
	}
	for (int i = 0; i < 12; ++i) {
		gb->vram[0x1904 + i] = 1 + i;
		gb->vram[0x1924 + i] = 13 + i;
	}
	gb->vram[0x1910] = 0x19;
}

void gbReset(struct GB* gb) {
	const uint8_t* rom = gb->rom;
	size_t romSize = gb->romSize;
	void (*serialOut)(void*, uint8_t) = gb->serialOut;
	void* user = gb->user;
	uint8_t model = gb->model;
	struct GBCart cart = gb->cart;
	// Everything starts over but the cartridge's RAM.
	memset(gb, 0, offsetof(struct GB, sram));
	memset((uint8_t*) gb + offsetof(struct GB, sram) + sizeof(gb->sram), 0, offsetof(struct GB, rom) - offsetof(struct GB, sram) - sizeof(gb->sram));
	gb->rom = rom;
	gb->romSize = romSize;
	gb->serialOut = serialOut;
	gb->user = user;
	gb->model = model;
	gb->frameLimit = GB_FRAME_DOTS;
	// A reset starts the cartridge's mapper over; its battery-backed RAM and clocks run on.
	gbCartInit(gb);
	gb->colorsBuilt = false;
	if (gb->cheatCart) {
		gbCheatCartReset(gb->cheatCart);
	}
	gb->cart.rtc = cart.rtc;
	gb->cart.huc3.minutes = cart.huc3.minutes;
	gb->cart.huc3.days = cart.huc3.days;
	gb->cart.huc3.alarmMinutes = cart.huc3.alarmMinutes;
	gb->cart.huc3.alarmDays = cart.huc3.alarmDays;
	gb->cart.huc3.alarmOn = cart.huc3.alarmOn;
	// The Color's boot ROM runs in Color mode and leaves it by KEY0; without one, the header decides.
	// A Sachen cartridge's header reads through its scrambled address lines.
	uint8_t flag = gb->cart.mapper == GB_SACHEN ? rom[gbCartSachenAddress(0x143)] : rom[0x143];
	gb->cgbMode = gbColor(gb) && (gb->boot || (flag & 0x80));
	gbBlankFrame(gb);
	if (!gbColor(gb)) {
		powerOnRam(gb);
	}
	// The run loop's hold on where the CPU was, and blocks made from work RAM, go once it is filled.
	if (gb->jit) {
		gbJitStateLoaded(gb);
	}
	gb->mcycle = 4;
	struct GBCpu* cpu = &gb->cpu;
	gb->joypadSelect = 0;
	gb->wramBank = 1;
	if (gb->boot || gb->megaDuck) {
		// Power on into the boot ROM: everything at 0 but the divider, which starts at 8 (as SameBoy
		// has it), and the LCD off. The Mega Duck has no boot ROM: it starts the cartridge at 0000.
		gb->bootMapped = !gb->megaDuck;
		if (gb->duckLaptop) {
			cpu->sp = 0xFFFF;
		}
		gb->timer.counter = 8;
		gb->timer.reloadedAt = gb->now - 0x10000;
		gbMapRom(gb);
		gbApuReset(gb);
		gbPpuReset(gb);
		gb->ppu.lcdc = 0;
		gbUnschedule(gb, GB_EVENT_PPU);
		updateNext(gb);
		return;
	}
	// As each model's boot ROM leaves them (Pan Docs, Power Up Sequence): the Advance's B is 1 and
	// its Z clear, the Pocket's A is FF.
	if (gbColor(gb)) {
		cpu->a = 0x11;
		cpu->f = model == GB_MODEL_AGB ? 0x00 : 0x80;
		cpu->b = model == GB_MODEL_AGB ? 0x01 : 0x00;
		cpu->d = 0xFF;
		cpu->e = 0x56;
		cpu->l = 0x0D;
	} else {
		cpu->a = model == GB_MODEL_MGB ? 0xFF : 0x01;
		cpu->f = 0xB0;
		cpu->c = 0x13;
		cpu->e = 0xD8;
		cpu->h = 0x01;
		cpu->l = 0x4D;
	}
	if (!gbColor(gb)) {
		bootLogo(gb);
	} else if (gb->cgbMode) {
		// The Color's boot ROM leaves the background's palettes white.
		for (int i = 0; i < 64; i += 2) {
			gb->cgb.bgPalette[i] = 0xFF;
			gb->cgb.bgPalette[i + 1] = 0x7F;
		}
	} else {
		// An original Game Boy game on the Color: the four shades as grays, for the background and both
		// sprite palettes, where the boot ROM would have chosen colors.
		static const uint16_t grays[4] = { 0x7FFF, 0x5294, 0x294A, 0x0000 };
		gb->cgb.compatShades = true;
		for (int i = 0; i < 8; ++i) {
			gb->cgb.bgPalette[i] = gb->cgb.objPalette[i] = gb->cgb.objPalette[8 + i] = grays[i >> 1] >> (i & 1 ? 8 : 0);
		}
	}
	cpu->sp = 0xFFFE;
	cpu->pc = 0x100;
	gb->timer.counter = 0xABCC;
	gb->timer.reloadedAt = gb->now - 0x10000;
	gb->ifl = 0x01;
	gbMapRom(gb);
	gbApuReset(gb);
	gb->apu.power = true;
	gb->apu.regs[0x24 - 0x10] = 0x77;
	gb->apu.regs[0x25 - 0x10] = 0xF3;
	gbPpuReset(gb);
	updateNext(gb);
}

// The screen showing nothing, as with the LCD off.
void gbBlankFrame(struct GB* gb) {
	for (int y = 0; y < GB_HEIGHT; ++y) {
		for (int x = 0; x < GB_WIDTH; ++x) {
			gb->frame[y][x] = gbColor(gb) ? 0x7FFF : GB_SHADE_OFF;
			if (gb->video) {
				gb->video[y * GB_WIDTH + x] = gbColor(gb) && gb->videoTable ? gb->videoTable[0x7FFF] : gb->videoColors[4];
			}
		}
	}
}

// A state is the struct up to the cartridge's pointer: everything after it is set again on loading.
// It must not end in padding, which 64-bit builds have and 32-bit ones don't (see stateEnd).
_Static_assert(offsetof(struct GB, rom) % 8 == 0, "a state is as long on 32-bit and 64-bit builds");

size_t gbStateSize(void) {
	return offsetof(struct GB, rom);
}

void gbSaveState(const struct GB* gb, void* data) {
	memcpy(data, gb, gbStateSize());
	// The device's time the clock last went by isn't the machine's: a load takes it from now
	// (gbLoadState), so a state loaded and saved again comes out the same.
	memset((uint8_t*) data + offsetof(struct GB, cart.rtc.lastHost), 0, sizeof(gb->cart.rtc.lastHost));
	// Whether the CPU looks again before its next instruction means nothing between runs, as every run
	// looks first, and the recompiler leaves it otherwise than the interpreter (after RETI or EI), so
	// it is saved clear: the same console comes out the same on either.
	memset((uint8_t*) data + offsetof(struct GB, attention), 0, sizeof(gb->attention));
	memset((uint8_t*) data + offsetof(struct GB, stateEnd), 0, sizeof(gb->stateEnd));
	gbDotsSave(gb, data);
}

// A state comes from a file, or from another console over netplay, so it is checked before it is
// taken. What gbLoad set up from the cartridge and the frontend's choices must be this console's own
// (stateFits), or the state is refused and the console left as it was. Past that, each value used as
// an index, a divisor, a shift, a loop's bound or an event's slot is brought into its range
// (stateChecked), in ways that leave every value the console itself makes as it is, so a state it
// saved loads as it always did.
#define AT(field) offsetof(struct GB, field)

// What gbCartInit sets from the ROM: cartridge RAM and ROM are indexed through these. (The Mega Duck laptop's slot sets some from the cartridge in it, so a state saved with
// one there loads after gbSwapMegaDuckRom puts it back, the ROM being no part of a state.)
static const struct {
	uint32_t offset, size;
} stateFixed[] = {
#define FIXED(field) { AT(field), sizeof(((struct GB*) 0)->field) }
	FIXED(cart.mapper), FIXED(cart.hasRam), FIXED(cart.hasBattery), FIXED(cart.hasRtc),
	FIXED(cart.mbc1Multicart), FIXED(cart.romBanks), FIXED(cart.ramSize), FIXED(cart.variant), FIXED(cart.mbc30),
	FIXED(cart.bank0Mapped), FIXED(cart.duckKind),
#undef FIXED
};

// Every other bool a state holds, by its offset: a byte other than 0 or 1 there is no bool, and the
// compiler may count on that, in arithmetic or as an index.
static const uint32_t stateBools[] = {
	AT(cpu.ime), AT(cpu.imePending), AT(cpu.halted), AT(cpu.justHalted), AT(cpu.haltBug), AT(cpu.stopped),
	AT(cpu.locked), AT(cpu.stalled), AT(cgbMode), AT(doubleSpeed), AT(timer.held), AT(timer.reloading),
	AT(ppu.coincidence), AT(ppu.lycLine), AT(ppu.statLine), AT(ppu.windowSeen), AT(ppu.firstLine), AT(ppu.halfDotLate),
	AT(ppu.hiddenFrame), AT(ppu.oamReadBlocked), AT(ppu.oamWriteBlocked), AT(ppu.vramReadBlocked),
	AT(ppu.vramWriteBlocked), AT(serial.linked), AT(serial.clocked), AT(cart.ramEnabled), AT(cart.romTransformed),
	AT(cart.vf.config), AT(cart.vf.decided), AT(cart.vf.opened), AT(cart.irMode), AT(cart.mbc7.secondary),
	AT(cart.mbc7.cs), AT(cart.mbc7.clk), AT(cart.mbc7.di), AT(cart.mbc7.dout), AT(cart.mbc7.writeEnabled),
	AT(cart.huc3.alarmOn), AT(cart.camera.mapped), AT(cart.halves), AT(cart.ntSwapped), AT(cart.ntSplit),
	AT(cart.mmm01Locked), AT(dma.active), AT(dma.overlap), AT(apu.power), AT(apu.duringDivWrite),
	AT(apu.envelopePending), AT(apu.sweepUnshifted), AT(apu.sweepInstantDone), AT(apu.waveJustRead), AT(apu.wavePulsed),
	AT(apu.narrow), AT(apu.lfsrSample), AT(apu.lfsrSteppedNarrow), AT(apu.lfsrBit7), AT(apu.noiseDelayed),
	AT(apu.noiseReloaded), AT(apu.noiseDidStep), AT(apu.noiseCounting), AT(apu.noiseBackground),
	AT(apu.noiseStartedDacOff), AT(cgb.compatShades), AT(cgb.hdmaHblank), AT(cgb.hdmaDue), AT(bootMapped),
	AT(frameEnded), AT(attention),
};

// And each sound channel's.
static const uint8_t channelBools[] = {
#define CH(field) offsetof(struct GBChannel, field)
	CH(on), CH(dac), CH(lengthOn), CH(envClock), CH(envShouldLock), CH(envLocked), CH(suppressed), CH(didTick),
	CH(justReloaded),
#undef CH
};

static bool stateFits(const struct GB* gb, const uint8_t* data) {
	for (size_t i = 0; i < sizeof(stateFixed) / sizeof(stateFixed[0]); ++i) {
		if (memcmp((const uint8_t*) gb + stateFixed[i].offset, data + stateFixed[i].offset, stateFixed[i].size)) {
			return false;
		}
	}
	// Another model's state is taken, as it always was (a state saved as a Color goes on as one, whatever
	// the frontend chose since), but not in its boot ROM, which is this console's and may be shorter: a
	// state saved in the boot ROM goes on in this console's (gbRead reads it).
	const uint8_t model = data[AT(model)];
	if (model > GB_MODEL_AGB || (data[AT(bootMapped)] && (!gb->boot || model != gb->model))) {
		return false;
	}
	return true;
}

static void stateChecked(struct GB* gb) {
	uint8_t* bytes = (uint8_t*) gb;
	for (size_t i = 0; i < sizeof(stateBools) / sizeof(stateBools[0]); ++i) {
		bytes[stateBools[i]] = bytes[stateBools[i]] != 0;
	}
	struct GBApu* apu = &gb->apu;
	struct GBChannel* channels[4] = { &apu->square[0], &apu->square[1], &apu->wave, &apu->noise };
	for (int c = 0; c < 4; ++c) {
		for (size_t i = 0; i < sizeof(channelBools); ++i) {
			uint8_t* b = (uint8_t*) channels[c] + channelBools[i];
			*b = *b != 0;
		}
	}
	// The Color's hardware only on a Color, and an M-cycle as the speed has it: time moves by it, and
	// cpu.c's idle and wake divide by it. The CPU Clock's carry is left under its quarters (255 at
	// most) by each M-cycle, and from more gbCpuOverclockedCycle would move time on by up to 2^30 dots.
	if (!gbColor(gb)) {
		gb->cgbMode = false;
		gb->doubleSpeed = false;
	}
	gb->mcycle = gb->doubleSpeed ? 2 : 4;
	if (gb->cpuCarry > 0xFF) {
		gb->cpuCarry = 0;
	}
	// Only the events there are: updateNext and gbRunEvents index events by these bits.
	gb->eventsOn &= (1u << GB_EVENTS) - 1;
	// JOYP's select bits go to a Super Game Boy's ICD2 as they are; the banks as their registers keep them.
	gb->joypadSelect &= 0x30;
	gb->wramBank &= 7;
	gb->vramBank &= 1;
	// The frame's sound goes on from audioCount (render), up to the end of audio.
	if (gb->audioCount > sizeof(gb->audio) / sizeof(gb->audio[0])) {
		gb->audioCount = sizeof(gb->audio) / sizeof(gb->audio[0]);
	}

	gbPpuChecked(gb);

	// The timer catches up an overflow at a time (gbTimerSync).
	if ((gb->timer.tac & 4) && !gbNearNow(gb, gb->timer.lastSync)) {
		gb->timer.lastSync = gb->now;
	}
	// OAM DMA's bytes go to oam[done], 160 of them, a byte every step dots (dmaIndex divides by it).
	if (gb->dma.done > GB_SIZE_OAM) {
		gb->dma.done = GB_SIZE_OAM;
	}
	if (gb->dma.active && !gb->dma.step) {
		gb->dma.step = gb->mcycle;
	}
	// One under way started within 162 of those of now; from further it would wait, OAM locked, for
	// up to 2^31 dots.
	if (gb->dma.active && !gbNearNow(gb, gb->dma.start)) {
		gb->dma.start = gb->now;
	}

	// The sound: the squares' place in their duty (squareLevel shifts by 7 less it), and the wave's in
	// its 32 nibbles (read from io[0x30 + position / 2]).
	apu->square[0].position &= 7;
	apu->square[1].position &= 7;
	apu->wave.position &= 31;
	// It is rendered from lastSync, near now, into the sample that starts at sampleStart: render() sizes
	// its mix, and indexes it, by the samples between, so lastSync is always within that sample.
	if (!gbNearNow(gb, apu->lastSync)) {
		// On a whole cycle from power on, as render() keeps it.
		apu->lastSync = gb->now - ((gb->now - apu->epoch) & 1);
	}
	if ((uint32_t) (apu->lastSync - apu->sampleStart) >= GB_SAMPLE_DOTS) {
		apu->sampleStart = apu->lastSync;
	}
	// That sample's sums so far, which render() adds to: all four channels at full volume make 61440.
	int32_t* partials[4] = { &apu->partialLeft, &apu->partialRight, &apu->partialHeardLeft, &apu->partialHeardRight };
	for (int i = 0; i < 4; ++i) {
		if (*partials[i] > 1 << 20 || *partials[i] < -(1 << 20)) {
			*partials[i] = 0;
		}
	}

	// The unlicensed variants' bit orders, rows of tables (romScramble, variantWrite): Sintax has 16
	// bank orders, the others 8.
	struct GBCart* cart = &gb->cart;
	cart->bankOrder &= cart->variant == GB_SINTAX ? 0xF : 7;
	cart->dataOrder &= 7;
	cart->vf.dataMode &= 7;
	// Vast Fame's armed read gives at7000[4 + length - left - 1], left being at most the length, 4.
	if (cart->vf.left > 4) {
		cart->vf.left = 4;
	}
	// MBC7's EEPROM takes 16 bits after a write command, and mbc7Write shifts 1 by those left.
	if (cart->mbc7.argumentBits > 16) {
		cart->mbc7.argumentBits = 16;
	}
}

#undef AT

bool gbLoadState(struct GB* gb, const void* data, size_t size) {
	if (size < gbStateSize() || !stateFits(gb, data)) {
		return false;
	}
	memcpy(gb, data, gbStateSize());
	gb->stateEnd = 0;
	gb->colorsBuilt = false;
	stateChecked(gb);
	gbDotsLoaded(gb);
	gbMapRom(gb);
	if (gb->jit) {
		gbJitStateLoaded(gb);
	}
	// The device's time goes on from now, not from when the state was saved.
	gb->cart.rtc.lastHost = gb->hostMicros;
	// A frontend's picture isn't in a state: blank while the screen shows nothing, else redrawn by
	// the next frame.
	if (gb->video && (!(gb->ppu.lcdc & 0x80) || gb->ppu.hiddenFrame)) {
		gbBlankFrame(gb);
	}
	return true;
}

bool gbLoad(struct GB* gb, const uint8_t* rom, size_t size, enum GBModel model) {
	// The ROM is mapped two 16 KiB banks at a time, a bank's number masked by size - 1: from less, or
	// a size not a power of two, the map would reach past its end.
	if (size < 0x8000 || (size & (size - 1))) {
		return false;
	}
	const uint8_t* boot = gb->boot;
	size_t bootSize = gb->bootSize;
	uint32_t* video = gb->video;
	const uint32_t* videoTable = gb->videoTable;
	uint8_t layersHidden = gb->layersHidden, channelsMuted = gb->channelsMuted;
	unsigned cpuQuarters = gb->cpuQuarters ? gb->cpuQuarters : 4;
	bool rtcRealTime = gb->rtcRealTime;
	unsigned rtcPercent = gb->rtcSpeedSet ? gb->rtcPercent : 100;
	bool rtcSpeedSet = gb->rtcSpeedSet;
	int64_t hostMicros = gb->hostMicros;
	uint8_t megaDuck = gb->megaDuck;
	bool duckLaptop = gb->duckLaptop;
	uint32_t videoColors[5];
	memcpy(videoColors, gb->videoColors, sizeof(videoColors));
	gbFreeCheats(gb);
	memset(gb, 0, sizeof(*gb));
	gb->boot = boot;
	gb->bootSize = bootSize;
	gb->video = video;
	gb->videoTable = videoTable;
	gb->layersHidden = layersHidden;
	gb->cpuQuarters = cpuQuarters;
	gb->channelsMuted = channelsMuted;
	gb->rtcRealTime = rtcRealTime;
	gb->rtcPercent = rtcPercent;
	gb->rtcSpeedSet = rtcSpeedSet;
	gb->hostMicros = hostMicros;
	gb->megaDuck = megaDuck;
	gb->duckLaptop = duckLaptop;
	memcpy(gb->videoColors, videoColors, sizeof(videoColors));
	gb->rom = rom;
	gb->romSize = size;
	gb->model = model;
	// Cartridge RAM with no save yet reads as all 1s, as other emulators start it.
	memset(gb->sram, 0xFF, sizeof(gb->sram));
	if (!gbCartInit(gb)) {
		return false;
	}
	gbReset(gb);
	return true;
}

// Runs to the start of the next V-blank, or a frame's time with the LCD off.
void gbRunFrame(struct GB* gb) {
	gb->audioCount = 0;
	uint32_t dots = 4 * GB_FRAME_DOTS;
	gbRunFor(gb, &dots);
}

bool gbRunFor(struct GB* gb, uint32_t* dots) {
	uint32_t start = gb->now;
	uint32_t until = start + *dots;
	gb->frameEnded = false;
	while (!gb->frameEnded && gbSince(until, gb->now) > 0) {
		gbCpuRun(gb, gbSince(gb->frameLimit, until) < 0 ? gb->frameLimit : until);
		if (!gb->frameEnded && gbSince(gb->now, gb->frameLimit) >= 0) {
			// With the LCD on, a frame goes on to V-blank, however late it started.
			if (gb->ppu.lcdc & 0x80) {
				gb->frameLimit = gb->now + GB_FRAME_DOTS;
			} else {
				gb->frameEnded = true;
			}
		}
	}
	if (gb->frameEnded) {
		gb->frameLimit = gb->now + GB_FRAME_DOTS;
		gbApplySharkCodes(gb);
		// The clock counts in a time that wraps after some minutes: up to date every frame.
		if (gb->cart.hasRtc) {
			gbRtcSync(gb);
		}
	}
	gbApuSync(gb);
	gb->elapsed = gbTime(gb);
	gb->elapsedAt = gb->now;
	*dots = gb->now - start;
	return gb->frameEnded;
}
