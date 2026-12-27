/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// The General MIDI synthesizer with a font made here: a looped sine that is A4, a drum that ends by itself, a preset of two layers. What
// is heard is checked by pitch and loudness; then made-up states and damaged fonts.

#include "gm.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;
#define CHECK(ok) do { if (!(ok)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #ok); failed = 1; } } while (0)
enum { WAVE = 100, TOTAL = 4096, SECOND = GM_RATE };
#define A4 441.                      // (100 samples at 44,100)

static uint8_t file[32768] __attribute__((aligned(4)));
static size_t size;
static struct GmFont font;
static struct Gm gm;
static int32_t out[SECOND * 2];

static void put(const void* p, size_t n) { memcpy(file + size, p, n), size += n; }
static void w16(unsigned v) { uint8_t const b[2] = { (uint8_t) v, (uint8_t) (v >> 8) }; put(b, 2); }
static void w32(uint32_t v) { w16(v & 0xffff), w16(v >> 16); }
static void name20(const char* s) { char b[20] = ""; memcpy(b, s, strlen(s)); put(b, 20); }
static size_t open_(const char* id) { put(id, 4), w32(0); return size; }
static void close_(size_t at) { uint32_t const n = (uint32_t) (size - at); for (unsigned k = 0; k < 4; k++) { file[at - 4 + k] = (uint8_t) (n >> 8 * k); } }
static void gen(unsigned what, int value) { w16(what), w16((unsigned) value & 0xffff); }
static void preset(const char* s, unsigned program, unsigned bank, unsigned bag) { name20(s), w16(program), w16(bank), w16(bag), w32(0), w32(0), w32(0); }

static void make(void) {
	size_t const riff = open_("RIFF");
	put("sfbk", 4);
	size_t at = open_("LIST");
	put("INFO", 4);
	size_t in = open_("INAM");
	put("Made up\0", 8);
	close_(in), close_(at);
	at = open_("LIST");
	put("sdta", 4);
	in = open_("smpl");
	for (unsigned n = 0; n < TOTAL; n++) {
		w16((unsigned) lrint(20000 * sin(2 * M_PI * n / WAVE)) & 0xffff);
	}
	close_(in), close_(at);
	at = open_("LIST");
	put("pdta", 4);
	in = open_("phdr");
	preset("Sine", 0, 0, 0), preset("Two", 5, 0, 1), preset("Drum", 0, 128, 3), preset("Other bank", 0, 8, 4), preset("EOP", 0, 0, 5);
	close_(in);
	in = open_("pbag");
	for (unsigned n = 0; n < 6; n++) {
		w16(n < 3 ? n : n == 3 ? 4 : n == 4 ? 5 : 7), w16(0);
	}
	close_(in);
	in = open_("pmod"), put("\0\0\0\0\0\0\0\0\0\0", 10), close_(in);
	in = open_("pgen");
	gen(41, 0);                      // the sine
	gen(41, 0);                      // the same and an octave above it
	gen(51, 12), gen(41, 0);
	gen(41, 1);                      // the drum
	gen(17, -500), gen(41, 0);       // to the left
	gen(0, 0);
	close_(in);
	in = open_("inst");
	name20("Sine"), w16(0), name20("Drum"), w16(1), name20("EOI"), w16(2);
	close_(in);
	in = open_("ibag");
	w16(0), w16(0), w16(3), w16(0), w16(4), w16(0);
	close_(in);
	in = open_("imod"), put("\0\0\0\0\0\0\0\0\0\0", 10), close_(in);
	in = open_("igen");
	gen(38, -1200), gen(54, 1), gen(53, 0);   // half a second to let go for 96 dB
	gen(53, 0);
	gen(0, 0);
	close_(in);
	in = open_("shdr");
	name20("Wave"), w32(0), w32(TOTAL), w32(WAVE), w32(WAVE * 31), w32(44100), put("\x45\0", 2), w16(0), w16(1);
	name20("EOS"), w32(0), w32(0), w32(0), w32(0), w32(0), w16(0), w16(0), w16(0);
	close_(in), close_(at), close_(riff);
}

static void send(unsigned n, const uint8_t* p) { while (n--) { gmByte(&gm, &font, *p++); } }
#define SEND(...) send(sizeof((uint8_t[]) { __VA_ARGS__ }), (uint8_t[]) { __VA_ARGS__ })
static void run(unsigned count) { memset(out, 0, sizeof(out)), gmRender(&gm, &font, out, count); }
static double loud(unsigned side, double frequency) {
	double re = 0, im = 0;
	unsigned const from = SECOND / 4, all = SECOND / 2;
	for (unsigned n = 0; n < all; n++) {
		double const window = 1 - cos(2 * M_PI * n / all), at = 2 * M_PI * frequency * n / GM_RATE;
		re += window * out[(from + n) * 2 + side] * cos(at), im += window * out[(from + n) * 2 + side] * sin(at);
	}
	return 2 * sqrt(re * re + im * im) / all;
}
static bool near(double v, double want, double part) { return fabs(v - want) <= want * part; }
static void start(void) { gmPower(&gm); for (uint8_t n = 0; n < 16; n++) { SEND((uint8_t) (0xb0 | n), 91, 0, 7, 127); } }

static void sounds(void) {
	double const middle = 20000 * M_SQRT1_2;
	start();
	SEND(0x90, 69, 127), run(SECOND);
	CHECK(near(loud(0, A4), middle, 0.02) && near(loud(1, A4), middle, 0.02) && loud(0, A4 * 2) < 20);
	SEND(80, 127), run(SECOND);      // (without its status) another one, 11 semitones up
	CHECK(near(loud(0, A4), middle, 0.02) && near(loud(0, A4 * pow(2, 11 / 12.)), middle, 0.02));
	SEND(0x80, 80, 0, 0xb0, 10, 0), run(SECOND), run(SECOND);
	CHECK(near(loud(0, A4), 20000, 0.02) && loud(1, A4) < 1 && loud(0, A4 * pow(2, 11 / 12.)) < 1);
	SEND(0xb0, 10, 127, 7, 64, 11, 90), run(SECOND);
	CHECK(loud(0, A4) < 1 && near(loud(1, A4), 20000 * pow(64 / 127., 2) * pow(90 / 127., 2), 0.02));
	SEND(0xb0, 7, 127, 11, 127, 0xe0, 0x7f, 0x7f), run(SECOND);   // two semitones up
	CHECK(near(loud(1, A4 * pow(2, 2 / 12.)), 20000, 0.03));
	SEND(0xb0, 101, 0, 100, 0, 6, 12, 0xe0, 0, 0), run(SECOND);   // and an octave down
	CHECK(near(loud(1, A4 / 2), 20000, 0.03));
	// The pedal holds it
	start();
	SEND(0x90, 69, 100, 0xb0, 64, 127, 0x80, 69, 0), run(SECOND);
	CHECK(near(loud(0, A4), middle * pow(100 / 127., 2), 0.02));
	SEND(0xb0, 64, 0), run(SECOND), run(SECOND);
	CHECK(loud(0, A4) < 1 && !gm.voices[0].on);
	// Layers, banks that aren't there, and the drums that end by themselves
	SEND(0xc0, 5, 0x90, 69, 127), run(SECOND);
	CHECK(near(loud(0, A4), middle, 0.02) && near(loud(0, A4 * 2), middle, 0.02));
	start();
	SEND(0xb0, 0, 8, 0x90, 69, 127), run(SECOND);
	CHECK(near(loud(0, A4), 20000, 0.02) && loud(1, A4) < 1);
	start();
	SEND(0xb0, 0, 3, 0x90, 69, 127), run(SECOND);
	CHECK(near(loud(0, A4), middle, 0.02));
	start();
	SEND(0x99, 69, 127), run(1000);
	CHECK(gm.voices[0].on && abs(out[900]) + abs(out[950]) > 100);
	run(4000);
	CHECK(!gm.voices[0].on);
	// What is for all: the volume, and GS's reset
	start();
	SEND(0xf0, 0x7f, 0x7f, 4, 1, 0, 64, 0xf7, 0x90, 69, 127), run(SECOND);
	CHECK(near(loud(0, A4), middle * pow(64 / 127., 2), 0.02));
	SEND(0xf0, 0x41, 0x10, 0x42, 0x12, 0x40, 0x11, 0x15, 1, 0x19, 0xf7);
	CHECK(gm.channels[0].drums && gm.channels[9].drums);
	SEND(0xf0, 0x41, 0x10, 0x42, 0x12, 0x40, 0, 0x7f, 0, 0x41, 0xf7), run(SECOND);
	CHECK(!gm.channels[0].drums && gm.master == 1 && gm.channels[0].volume == 100 && !gm.voices[0].on);
	// An echo comes after the sound and dies away
	SEND(0xb0, 91, 127, 0x90, 69, 127), run(SECOND / 2), SEND(0xb0, 120, 0), run(SECOND);
	double early = 0, late = 0;
	for (unsigned n = 0; n < 4800; n++) {
		early += fabs((double) out[(2400 + n) * 2]), late += fabs((double) out[(43000 + n) * 2]);
	}
	CHECK(early / 4800 > 20 && late < early / 20);
	// More notes than voices
	start();
	for (uint8_t n = 0; n < 100; n++) {
		SEND(0x90, (uint8_t) (n + 10), 100), run(100);
	}
	SEND(0xb0, 123, 0), run(SECOND), run(SECOND);
	for (unsigned n = 0; n < GM_VOICES; n++) {
		CHECK(!gm.voices[n].on);
	}
}

static uint32_t seed = 1;
static uint32_t rnd(void) { return seed = seed * 1664525 + 1013904223, seed >> 8; }

static void states(void) {
	static struct Gm kept, again;
	static int32_t first[SECOND * 2];
	start();
	SEND(0xb0, 91, 90, 0x90, 60, 90, 64, 90, 67, 90, 0x99, 40, 90), run(1234);
	kept = gm;
	SEND(0x80, 64, 0), run(20000);
	memcpy(first, out, sizeof(out));
	again = gm;
	gm = kept;
	gmLoaded(&gm, &font);
	CHECK(!memcmp(&gm, &kept, sizeof(gm)));
	SEND(0x80, 64, 0), run(20000);
	CHECK(!memcmp(first, out, sizeof(out)) && !memcmp(&gm, &again, sizeof(gm)));
	for (unsigned round = 0; round < 300; round++) {
		uint8_t* const p = (uint8_t*) &gm;
		gm = kept;
		for (size_t n = 0; n < sizeof(gm); n++) {
			p[n] = round & 1 || rnd() % 40 == 0 ? (uint8_t) rnd() : p[n];
		}
		gmLoaded(&gm, &font);
		again = gm;
		gmLoaded(&again, &font);
		CHECK(!memcmp(&gm, &again, sizeof(gm)));
		run(300);
	}
	// Damaged fonts are refused, or harmless; and so is any noise on the cable
	static uint8_t good[sizeof(file)];
	memcpy(good, file, size);
	unsigned opened = 0;
	for (unsigned round = 0; round < 1500; round++) {
		memcpy(file, good, size);
		for (unsigned n = rnd() % 6 + 1; n--;) {
			file[rnd() % 4 ? size - 1 - rnd() % 620 : rnd() % size] = (uint8_t) rnd();
		}
		if (!gmOpen(&font, file, round % 5 ? size : rnd() % size)) {
			continue;
		}
		opened++;
		gmPower(&gm);
		for (uint8_t n = 0; n < 8; n++) {
			SEND(0xc0, (uint8_t) (n & 1 ? 5 : 0), 0x90, (uint8_t) (rnd() & 127), 100, 0x99, 50, 100);
		}
		run(200);
		for (unsigned n = 0; n < 200; n++) {
			gmByte(&gm, &font, (uint8_t) rnd());
		}
		run(200);
	}
	CHECK(opened > 100);
	memcpy(file, good, size);
}

int main(int count, char** given) {
	make();
	CHECK(gmOpen(&font, file, size) && !strcmp(font.name, "Made up") && font.sampleCount == TOTAL);
	sounds();
	states();
	if (count > 1) {                 // a real font: what a chord of each program does, loudness and time
		FILE* const in = fopen(given[1], "rb");
		static uint8_t* data;
		if (!in || fseek(in, 0, SEEK_END)) { return 1; }
		size_t const length = (size_t) ftell(in);
		rewind(in);
		data = malloc(length);
		if (!data || fread(data, 1, length, in) != length || !gmOpen(&font, data, length)) { puts("not a font"); return 1; }
		printf("%s: %u presets, %u samples\n", font.name, font.count[0], font.sampleCount);
		for (uint8_t p = 0; p < 128; p++) {
			gmPower(&gm);
			SEND(0xc0, p, 0x90, 60, 100, 64, 100, 67, 100, 0x99, (uint8_t) (35 + p % 40), 100), run(SECOND / 2);
			int32_t most = 0;
			unsigned voices = 0;
			for (unsigned n = 0; n < SECOND; n++) { most = abs(out[n]) > most ? abs(out[n]) : most; }
			for (unsigned n = 0; n < GM_VOICES; n++) { voices += gm.voices[n].on; }
			printf("%5d/%u%s", most, voices, p % 8 == 7 ? "\n" : " ");
		}
		fclose(in);
		free(data);
	}
	puts(failed ? "FAILED" : "all right");
	return failed;
}
