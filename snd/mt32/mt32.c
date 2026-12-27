/* Copyright (C) 2003-2026 Dean Beeler, Jerome Fisher, Sergey V. Mikayev (Munt's mt32emu)
 * Copyright (c) 2026 Magnominus (this port)
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later */
// Ported from Munt's mt32emu; what is known of the machine, and how it was found out, is in its comments. Left out: the display, the
// floating-point model, reading the memory back, and Munt's copies of the timbres, which its notes are started from (a drum's timbre
// written while it is in use is heard from the next note on). Each partial's timer has a random number of its own and partials
// become free in the order they end, so that a sound doesn't depend on how many samples are asked for at a time.

#include "mt32.h"

#include <math.h>
#include <string.h>

enum { NONE = MT32_NONE, RHYTHM = 8, NO_PCM = 0xffff };
enum { PLAYING, HELD, RELEASING, INACTIVE };
enum { AMP_BASIC, AMP_ATTACK, AMP_2, AMP_3, AMP_4, AMP_SUSTAIN, AMP_RELEASE, AMP_DEAD };
enum { CUTOFF_ATTACK = 1, CUTOFF_SUSTAIN = 5, CUTOFF_RELEASE, CUTOFF_DONE };
enum { UP_SINE, HIGH, DOWN_SINE, DOWN_SINE_2, LOW, UP_SINE_2 };       // the square wave's parts
#define SEGMENT (1u << 18)
#define CUTOFF_MIDDLE (128u << 18)
#define CUTOFF_FADES (144u << 18)
#define CUTOFF_MOST (240u << 18)
#define RAMP_MOST (255u << 18)

typedef struct Mt32 M;
typedef struct Mt32Roms R;
typedef struct Mt32Partial P;

static int16_t clip(int32_t v) { return (int16_t) (v < -32768 ? -32768 : v > 32767 ? 32767 : v); }
static int down(int v, unsigned by) { return v < 0 ? ~(~v >> by) : v >> by; }

// --- The ROMs

struct Version {
	char const* name;
	uint8_t sha[20];
	uint32_t size;
	uint8_t old, fast, packed, big;
	uint16_t waves, toneA, toneB, addB, toneR, drums, reserve, pans, programs, drumMost, partMost, systemMost, toneMost;
};
#define OLD 1, 0, 0, 0, 0x3000, 0x8000, 0xc000, 0x4000, 0x3200
#define NEW 0, 0, 1, 0, 0x8100, 0x8000, 0x8080, 0x8000, 0x8500
#define CM 0, 0, 1, 1, 0x8100, 0x8000, 0x8080, 0x8000, 0x8500
#define CMN 0, 1, 1, 1, 0x8100, 0x8000, 0x8080, 0x8000, 0x8500
static struct Version const versions[] = {
	{ "MT-32 1.04", { 0x5a, 0x5c, 0xb5, 0xa7, 0x7d, 0x7d, 0x55, 0xee, 0x69, 0x65, 0x7c, 0x2f, 0x87, 0x04, 0x16, 0xda, 0xed, 0x52, 0xde, 0xa7 }, 65536, OLD, 0x73a6, 0x57c7, 0x57e2, 0x57d0, 0x5252, 0x525e, 0x526e, 0x520a },
	{ "MT-32 1.05", { 0xe1, 0x7a, 0x3a, 0x6d, 0x26, 0x5b, 0xf1, 0xfa, 0x15, 0x03, 0x12, 0x06, 0x11, 0x34, 0x29, 0x3d, 0x2b, 0x58, 0x28, 0x8c }, 65536, OLD, 0x7414, 0x57c7, 0x57e2, 0x57d0, 0x5252, 0x525e, 0x526e, 0x520a },
	{ "MT-32 1.06", { 0xa5, 0x53, 0x48, 0x1f, 0x4e, 0x27, 0x94, 0xc1, 0x0c, 0xfe, 0x59, 0x7f, 0xef, 0x15, 0x4e, 0xef, 0x0d, 0x82, 0x57, 0xde }, 65536, OLD, 0x7414, 0x57d9, 0x57f4, 0x57e2, 0x5264, 0x5270, 0x5280, 0x521c },
	{ "MT-32 1.07", { 0xb0, 0x83, 0x51, 0x8f, 0xff, 0xb7, 0xf6, 0x6b, 0x03, 0xc2, 0x3b, 0x7e, 0xb4, 0xf8, 0x68, 0xe6, 0x2d, 0xc5, 0xa9, 0x87 }, 65536, OLD, 0x73fe, 0x57b1, 0x57cc, 0x57ba, 0x523c, 0x5248, 0x5258, 0x51f4 },
	{ "MT-32 Blue Ridge", { 0x7b, 0x8c, 0x2a, 0x5d, 0xdb, 0x42, 0xfd, 0x07, 0x32, 0xe2, 0xf2, 0x2b, 0x33, 0x40, 0xdc, 0xf5, 0x36, 0x0e, 0xdf, 0x92 }, 65536, OLD, 0x741c, 0x57e5, 0x5800, 0x57ee, 0x5270, 0x527c, 0x528c, 0x5228 },
	{ "MT-32 2.03", { 0x58, 0x37, 0x06, 0x4c, 0x9d, 0xf4, 0x74, 0x1a, 0x55, 0xf7, 0xc4, 0xd8, 0x78, 0x7a, 0xc1, 0x58, 0xdf, 0xf2, 0xd3, 0xce }, 131072, NEW, 0x8580, 0x4f49, 0x4f64, 0x4f52, 0x4885, 0x4889, 0x48a2, 0x48b9 },
	{ "MT-32 2.04", { 0x2c, 0x16, 0x43, 0x2b, 0x6c, 0x73, 0xdd, 0x2a, 0x39, 0x47, 0xcb, 0xa9, 0x50, 0xa0, 0xf4, 0xc1, 0x9d, 0x61, 0x80, 0xeb }, 131072, NEW, 0x8580, 0x4f5d, 0x4f78, 0x4f66, 0x4899, 0x489d, 0x48b6, 0x48cd },
	{ "MT-32 2.06", { 0x28, 0x69, 0xcf, 0x4c, 0x23, 0x5d, 0x67, 0x16, 0x68, 0xcf, 0xcb, 0x62, 0x41, 0x5e, 0x2c, 0xe8, 0x32, 0x3a, 0xd4, 0xed }, 131072, NEW, 0x8580, 0x4f69, 0x4f84, 0x4f72, 0x48a5, 0x48a9, 0x48c2, 0x48d9 },
	{ "MT-32 2.07", { 0x47, 0xb5, 0x2a, 0xde, 0xfe, 0xda, 0xec, 0x47, 0x5c, 0x92, 0x5e, 0x54, 0x34, 0x0e, 0x37, 0x67, 0x3c, 0x11, 0x70, 0x7c }, 131072, NEW, 0x8580, 0x4f81, 0x4f9c, 0x4f8a, 0x48b9, 0x48bd, 0x48d6, 0x48ed },
	{ "CM-32L 1.00", { 0x73, 0x68, 0x3d, 0x58, 0x5c, 0xd6, 0x94, 0x8c, 0xc1, 0x95, 0x47, 0x94, 0x2c, 0xa0, 0xe1, 0x4a, 0x03, 0x19, 0x45, 0x6d }, 65536, CM, 0x8580, 0x4f65, 0x4f80, 0x4f6e, 0x48a1, 0x48a5, 0x48be, 0x48d5 },
	{ "CM-32L 1.02", { 0xa4, 0x39, 0xfb, 0xb3, 0x90, 0xda, 0x38, 0xca, 0xda, 0x95, 0xa7, 0xcb, 0xb1, 0xd6, 0xca, 0x19, 0x9c, 0xd6, 0x6e, 0xf8 }, 65536, CM, 0x8580, 0x4f93, 0x4fae, 0x4f9c, 0x48cb, 0x48cf, 0x48e8, 0x48ff },
	{ "CM-32LN 1.00", { 0xdc, 0x1c, 0x5b, 0x1b, 0x90, 0xa4, 0x64, 0x6d, 0x00, 0xf7, 0xda, 0xf3, 0x67, 0x97, 0x33, 0xc7, 0xba, 0xdc, 0x70, 0x77 }, 65536, CMN, 0x8580, 0x4ec7, 0x4ee2, 0x4ed0, 0x47ff, 0x4803, 0x481c, 0x4833 },
};
enum { VERSIONS = sizeof(versions) / sizeof(*versions) };
static uint8_t const pcmShas[2][20] = {
	{ 0xf6, 0xb1, 0xee, 0xbc, 0x4b, 0x2d, 0x20, 0x0e, 0xc6, 0xd3, 0xd2, 0x1d, 0x51, 0x32, 0x5d, 0x5b, 0x48, 0xc6, 0x02, 0x52 },
	{ 0x28, 0x9c, 0xc2, 0x98, 0xad, 0x53, 0x2b, 0x70, 0x24, 0x61, 0xbf, 0xc7, 0x38, 0x00, 0x9d, 0x9e, 0xbe, 0x80, 0x25, 0xea },
};

static uint32_t turn(uint32_t v, unsigned by) { return v << by | v >> (32 - by); }

static void sha1(const uint8_t* data, size_t size, uint8_t out[20]) {
	uint32_t h[5] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0 };
	for (size_t at = 0; at < (size + 9 + 63) / 64 * 64; at += 64) {
		uint32_t w[80];
		for (unsigned n = 0; n < 16; n++) {
			w[n] = 0;
			for (unsigned k = 0; k < 4; k++) {
				size_t const i = at + n * 4 + k;
				w[n] = w[n] << 8 | (i < size ? data[i] : i == size ? 0x80 : 0);
			}
		}
		if (at + 64 >= size + 9) {
			w[14] = (uint32_t) ((uint64_t) size >> 29), w[15] = (uint32_t) (size << 3);
		}
		for (unsigned n = 16; n < 80; n++) {
			w[n] = turn(w[n - 3] ^ w[n - 8] ^ w[n - 14] ^ w[n - 16], 1);
		}
		uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
		for (unsigned n = 0; n < 80; n++) {
			uint32_t const f = n < 20 ? ((b & c) | (~b & d)) + 0x5a827999 : n < 40 ? (b ^ c ^ d) + 0x6ed9eba1 : n < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8f1bbcdc : (b ^ c ^ d) + 0xca62c1d6;
			uint32_t const t = turn(a, 5) + f + e + w[n];
			e = d, d = c, c = turn(b, 30), b = a, a = t;
		}
		h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
	}
	for (unsigned n = 0; n < 20; n++) {
		out[n] = (uint8_t) (h[n / 4] >> (24 - n % 4 * 8));
	}
}

int mt32Version(const void* control, size_t size) {
	uint8_t sha[20];
	if (size != 65536 && size != 131072) {
		return -1;
	}
	sha1(control, size, sha);
	for (int n = 0; n < VERSIONS; n++) {
		if (versions[n].size == size && !memcmp(sha, versions[n].sha, 20)) {
			return n;
		}
	}
	return -1;
}

const char* mt32Name(int version) { return version >= 0 && version < VERSIONS ? versions[version].name : ""; }
size_t mt32PcmSize(int version) { return version >= 0 && version < VERSIONS ? versions[version].big ? 1048576 : 524288 : 0; }

bool mt32IsPcm(int version, const void* pcm, size_t size) {
	uint8_t sha[20];
	if (!size || size != mt32PcmSize(version)) {
		return false;
	}
	sha1(pcm, size, sha);
	return !memcmp(sha, pcmShas[versions[version].big], 20);
}

// The most each byte can be for what is done with it here; the ROM's own limits are at or below these
static uint8_t const sliceMost[58] = {
	96, 100, 16, 1, 3, 127, 100, 14, 10, 100, 4, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100,
	100, 30, 16, 127, 14, 100, 100, 4, 4, 100, 100, 100, 100, 100, 100, 100, 100, 100,
	100, 100, 127, 12, 127, 12, 4, 4, 100, 100, 100, 100, 100, 100, 100, 100, 100,
};
static uint8_t const headMost[14] = { 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 12, 12, 15, 1 };
static uint8_t const partMost[16] = { 3, 63, 48, 100, 24, 255, 255, 255, 100, 14, 255, 255, 255, 255, 255, 255 };
static uint8_t const drumMost[4] = { 127, 100, 14, 255 };
static uint8_t const systemMost[23] = { 127, 3, 7, 7, 32, 32, 32, 32, 32, 32, 32, 32, 32, 16, 16, 16, 16, 16, 16, 16, 16, 16, 100 };
static uint8_t most(unsigned at) { return at < 14 ? headMost[at] : at < 246 ? sliceMost[(at - 14) % 58] : 255; }

static uint8_t least(uint8_t a, uint8_t b) { return a < b ? a : b; }

static bool tones(R* r, const uint8_t* control, unsigned map, unsigned add, unsigned count, unsigned to, bool packed) {
	for (unsigned n = 0; n < count; n++) {
		uint32_t at = ((control[map + n * 2] | (uint32_t) control[map + n * 2 + 1] << 8) + add) & 0xffff;
		uint8_t* const tone = (uint8_t*) &r->tones[to + n];
		if (at + 14 > 65536) {
			return false;
		}
		memcpy(tone, control + at, 14);
		at += 14;
		for (unsigned k = 0; k < 4; k++) {
			// (Packed, a slice that is mute isn't there: it is as the one before)
			at -= packed && k && !(tone[12] >> k & 1) ? 58 : 0;
			if (at + 58 > 65536) {
				return false;
			}
			memcpy(tone + 14 + k * 58, control + at, 58);
			at += 58;
		}
		for (unsigned k = 0; k < 246; k++) {
			tone[k] = least(tone[k], r->toneMost[k]);
		}
	}
	return true;
}

static void tables(R* r) {
	double const pi = 3.14159265358979323846;
	for (int n = 0; n <= 100; n++) {
		int const v = (int) ((2 - log10(n + 1.)) * 128 + 1);
		r->levelDown[n] = (uint8_t) (v > 255 ? 255 : v);
		r->volumeDown[n] = n ? (uint8_t) (106.31 - 16 * log2(n)) : 255;
		r->width[n] = (uint8_t) (n * 255 / 100. + 0.5);
	}
	r->logTime[0] = 64;
	for (int n = 1; n < 256; n++) {
		r->logTime[n] = (uint8_t) ceil(64 + log2(n) * 8);
	}
	for (int n = 0; n < 512; n++) {
		r->exponent[n] = (uint16_t) (8191.5 - exp2(13 - (n + 1) / 512.));
		r->logSine[n] = n ? (uint16_t) (0.5 - log2(sin((n + 0.5) / 1024 * pi)) * 1024) : 8191;
	}
	for (int n = 0; n < 15; n++) {
		r->pan[n] = (int32_t) (0.5 + n * 8192 / 14.);
	}
}

bool mt32Open(R* r, int version, const void* control, size_t size, const void* pcm, int16_t* samples) {
	if (version < 0 || version >= VERSIONS || size < 65536) {
		return false;
	}
	struct Version const* const v = &versions[version];
	const uint8_t* const c = control;
	const uint8_t* const p = pcm;
	memset(r, 0, sizeof(*r));
	tables(r);
	r->samples = samples;
	r->old = v->old;
	r->fast = v->fast;
	r->drumTones = v->old ? 94 : 128;
	uint32_t const count = (uint32_t) (mt32PcmSize(version) / 2);
	for (uint32_t n = 0; n < count; n++) {
		// (The data lines are mixed up)
		static uint8_t const order[16] = { 0, 9, 1, 2, 3, 4, 5, 6, 7, 10, 11, 12, 13, 14, 15, 8 };
		unsigned const from = (unsigned) p[n * 2] << 8 | p[n * 2 + 1];
		unsigned to = 0;
		for (unsigned k = 0; k < 16; k++) {
			to = to << 1 | (from >> (15 - order[k]) & 1);
		}
		samples[n] = (int16_t) (uint16_t) to;
	}
	r->waveCount = v->big ? 256 : 128;
	for (unsigned n = 0; n < r->waveCount; n++) {
		const uint8_t* const e = c + v->waves + n * 4;
		r->waves[n].at = e[0] * 0x800u;
		r->waves[n].length = 0x800u << (e[1] >> 4 & 7);
		r->waves[n].loops = e[1] >> 7;
		r->waves[n].untuned = e[1] & 1;
		r->waves[n].pitch = (uint16_t) (e[2] | e[3] << 8);
		if (r->waves[n].at + r->waves[n].length > count) {
			return false;
		}
	}
	for (unsigned n = 0; n < 256; n++) {
		r->toneMost[n] = n < 246 ? least(c[v->toneMost + (n < 72 ? n : 14 + (n - 14) % 58)], most(n)) : 0;
	}
	for (unsigned n = 0; n < 16; n++) {
		r->partMost[n] = least(c[v->partMost + n], partMost[n]);
	}
	for (unsigned n = 0; n < 4; n++) {
		r->drumMost[n] = least(c[v->drumMost + n], drumMost[n]);
	}
	for (unsigned n = 0; n < 23; n++) {
		r->systemMost[n] = least(c[v->systemMost + n], systemMost[n]);
	}
	unsigned const rhythm = v->old ? 30 : 64;
	if (!tones(r, c, v->toneA, v->old ? 0 : 0x8000, 64, 0, v->packed) || !tones(r, c, v->toneB, v->addB, 64, 64, v->packed) ||
			!tones(r, c, v->toneR, 0, rhythm, 128, true)) {
		return false;
	}
	if (v->old) {
		// (They come again after the 30th; the last four there are nothing to play)
		memcpy(&r->tones[158], &r->tones[128], sizeof(*r->tones) * 30);
	}
	for (unsigned n = 0; n < sizeof(r->drums); n++) {
		r->drums[n] = least(c[v->drums + n], drumMost[n % 4]);
	}
	for (unsigned n = 0; n < 9; n++) {
		r->reserve[n] = least(c[v->reserve + n], 32);
		r->pans[n] = least(c[v->pans + n], 14);
	}
	for (unsigned n = 0; n < 8; n++) {
		r->programs[n] = c[v->programs + n] & 127;
	}
	return true;
}

static const struct Mt32Tone* toneOf(const M* m, const R* r, unsigned n) {
	return n < 128 ? &r->tones[n] : n < 192 ? &m->memory.own[n - 128].tone : n < 256 ? &r->tones[n - 64] : &m->memory.tones[n - 256];
}
static const struct Mt32Slice* sliceOf(const M* m, const R* r, const P* p) { return &toneOf(m, r, p->tone)->slices[p->slice]; }

// --- The LA32: everything in logarithms, so that what would multiply is added

static unsigned expOf(const R* r, unsigned part) {
	unsigned const n = part >> 3 & 511, more = ~part & 7;
	unsigned const to = 8191u - r->exponent[n], from = n ? 8191u - r->exponent[n - 1] : 8191;
	return (uint16_t) (to + ((from - to) * more >> 3));
}
static int16_t linear(const R* r, unsigned log, bool minus) {
	int const v = (int) (expOf(r, log & 4095) >> (log >> 12));
	return (int16_t) (minus ? -v : v);
}
static uint16_t most16(uint32_t v) { return (uint16_t) (v < 65536 ? v : 65535); }

static void rampStart(const R* r, struct Mt32Ramp* p, uint8_t target, uint8_t step) {
	p->step = 0;
	if (step) {
		unsigned const n = step & 127;
		p->step = (((8191u - r->exponent[~(n << 6) & 511]) << (n >> 3)) + 64) >> 9;
	}
	p->down = step >> 7;
	p->step += p->down;
	p->target = (uint32_t) target << 18;
	p->countdown = p->raised = 0;
}

static uint32_t rampNext(struct Mt32Ramp* p) {
	if (p->countdown) {
		p->raised |= !--p->countdown;
	} else if (p->step) {
		bool const there = p->down ? p->step > p->now || p->now - p->step <= p->target : RAMP_MOST - p->now < p->step || p->now + p->step >= p->target;
		p->now = there ? p->target : p->down ? p->now - p->step : p->now + p->step;
		p->countdown = there ? 7 : 0;    // (the processor takes a while to hear of it)
	}
	return p->now;
}

static void waveCutoff(const R* r, struct Mt32Wave* w, uint32_t cutoff) {
	uint32_t const c = cutoff > CUTOFF_MIDDLE ? (cutoff - CUTOFF_MIDDLE) >> 10 : 0, narrow = w->width > 128 ? (w->width - 128u) << 6 : 0;
	w->factor = (uint32_t) expOf(r, ~c & 4095) << (c >> 12);
	w->high = narrow < c ? ((uint32_t) expOf(r, ~(c - narrow) & 4095) << (7 + ((c - narrow) >> 12))) - 2 * SEGMENT : 0;
	w->low = (w->factor << 8) - 4 * SEGMENT - w->high;
	w->squareFade = cutoff < CUTOFF_MIDDLE ? (CUTOFF_MIDDLE - cutoff) >> 9 : 0;
	w->resonanceFade = cutoff < CUTOFF_MIDDLE ? 31743 + w->squareFade : cutoff < CUTOFF_FADES ? (uint32_t) r->logSine[(cutoff - CUTOFF_MIDDLE) >> 13] << 2 : 0;
}

static void wavePitch(const R* r, struct Mt32Wave* w, uint16_t pitch) {
	uint32_t const step = (uint32_t) expOf(r, ~pitch & 4095u) << (pitch >> 12);
	w->step = w->pcm != NO_PCM ? step >> 9 : step >> 8 & ~1u;
}

static void wavePlace(struct Mt32Wave* w) {
	uint32_t at = (w->at >> 8) * (w->factor >> 4);
	uint32_t const lengths[5] = { SEGMENT, w->high, SEGMENT, SEGMENT, w->low };
	w->sineAt = at;
	w->part = 0;
	while (w->part < 5 && at >= lengths[w->part]) {
		at -= lengths[w->part++];
		w->sineAt = w->part == DOWN_SINE_2 ? at : w->sineAt;
	}
	w->squareAt = at;
	w->sinePart = (uint8_t) ((w->sineAt >> 18) + (w->part > DOWN_SINE ? 2 : 0)) & 3;
}

static void waveStart(const R* r, struct Mt32Wave* w, unsigned pcm, bool saw, uint8_t width, unsigned resonance, bool plain) {
	static uint8_t const decays[8] = { 31, 16, 12, 8, 5, 3, 2, 1 };
	memset(w, 0, sizeof(*w));
	w->pcm = (uint16_t) pcm;
	w->active = 1;
	w->plain = plain;
	if (pcm == NO_PCM) {
		w->saw = saw;
		w->width = width;
		w->resonanceDown = (32 - resonance) << 10;
		w->decay = (uint32_t) decays[resonance >> 2] << 2;
		waveCutoff(r, w, 0);
	}
	wavePitch(r, w, 0);
}

static void logOf(const struct Mt32Wave* w, int16_t sample, uint16_t* log, uint8_t* minus) {
	*log = most16(((uint32_t) (32787 - (sample & 32767)) << 1) + w->amp);
	*minus = sample < 0;
}

static void waveNext(const R* r, struct Mt32Wave* w) {
	if (!w->active) {
		return;
	}
	if (w->pcm != NO_PCM) {
		const int16_t* const s = r->samples + r->waves[w->pcm].at;
		uint32_t const length = r->waves[w->pcm].length, at = w->at >> 8;
		bool const loops = r->waves[w->pcm].loops;
		w->between = (uint8_t) ((w->at & 255) >> 1);
		logOf(w, s[at], &w->logs[0], &w->minus[0]);
		if (!w->plain && (at + 1 < length || loops)) {
			logOf(w, s[at + 1 < length ? at + 1 : 0], &w->logs[1], &w->minus[1]);
		} else {
			w->logs[1] = 65535, w->minus[1] = 0;
		}
		w->at += w->step;
		if (w->at >= length << 8) {
			w->at -= loops ? length << 8 : 0;
			w->active = loops;
		}
		return;
	}
	unsigned const part = w->part;
	bool const straight = part == HIGH || part == LOW, back = part == DOWN_SINE || part == UP_SINE_2;
	uint32_t const edge = straight ? 0 : r->logSine[(back ? ~(w->squareAt >> 9) : w->squareAt >> 9) & 511];
	uint32_t const square = (edge << 2) + w->amp + w->squareFade;
	uint32_t sine = (uint32_t) r->logSine[(w->sinePart & 1 ? ~(w->sineAt >> 9) : w->sineAt >> 9) & 511] << 2;
	sine += w->amp + w->resonanceDown + ((w->sineAt >> 4) * (w->decay + (part >= DOWN_SINE_2)) >> 8);
	sine += straight ? 0 : edge << (back ? 3 : 2);
	sine += w->resonanceFade - 4096;
	w->logs[0] = most16(square), w->minus[0] = part >= DOWN_SINE_2;
	w->logs[1] = most16(sine), w->minus[1] = w->sinePart >= 2;
	if (w->saw) {
		uint32_t const at = w->at + SEGMENT;
		uint32_t const cosine = (uint32_t) r->logSine[(at & SEGMENT ? ~(at >> 9) : at >> 9) & 511] << 2;
		bool const minus = at >> 19 & 1;
		for (unsigned n = 0; n < 2; n++) {
			w->logs[n] = most16(w->logs[n] + cosine);
			w->minus[n] ^= minus;
		}
	}
	w->at = (w->at + w->step) & (4 * SEGMENT - 1);
	wavePlace(w);
}

static int16_t waveOut(const R* r, const struct Mt32Wave* w) {
	if (!w->active) {
		return 0;
	}
	int const first = linear(r, w->logs[0], w->minus[0]), second = linear(r, w->logs[1], w->minus[1]);
	return (int16_t) (w->pcm != NO_PCM ? first + down((second - first) * w->between, 7) : first + second);
}

// --- Loudness

static int biasOf(uint8_t point, uint8_t level, int key) {
	static uint8_t const times[13] = { 255, 187, 137, 100, 74, 54, 40, 29, 21, 15, 10, 5, 0 };
	int const v = point & 0x40 ? key + 31 - point : point + 33 - key;
	return v > 0 ? v * times[level] >> 5 : 0;
}

static bool ringSlave(const P* p) { return p->pair != NONE && p->position == 1 && (p->mix == 1 || p->mix == 2); }
static bool hasRingSlave(const P* p) { return p->pair != NONE && p->position == 0 && (p->mix == 1 || p->mix == 2); }
static bool ringUnmixed(const P* p) { return p->pair != NONE && ((p->position == 1 && p->mix == 1) || p->mix == 2); }

static int ampOf(const M* m, const R* r, const P* p) {
	const struct Mt32Slice* const s = sliceOf(m, r, p);
	int amp = 155;
	if (!(r->old ? ringUnmixed(p) : ringSlave(p))) {
		amp -= r->volumeDown[m->memory.system.volume];
		amp -= r->levelDown[m->memory.parts[p->owner].level];
		amp -= r->levelDown[m->parts[p->owner].expression];
		amp -= p->drum != NONE ? r->levelDown[m->memory.drums[p->drum].level] : 0;
	}
	amp -= p->biasDown + r->levelDown[s->level];
	if (amp < 0) {
		return 0;
	}
	amp -= p->velocityDown;          // (this one may be below zero)
	if (amp < 0) {
		return 0;
	}
	amp = (amp > 155 ? 155 : amp) - (s->resonance >> 1);
	return amp < 0 ? 0 : amp;
}

static void ampRamp(const R* r, P* p, int target, int step, int phase) {
	p->ampTarget = (uint8_t) target;
	p->ampPhase = (uint8_t) phase;
	rampStart(r, &p->amp, (uint8_t) target, (uint8_t) step);
}

static void ampStart(M* m, const R* r, P* p, int key, int velocity) {
	const struct Mt32Slice* const s = sliceOf(m, r, p);
	int const one = biasOf(s->bias1, s->biasLevel1, key), two = biasOf(s->bias2, s->biasLevel2, key);
	int const by = s->levelVelocity - 50;
	p->playing = 1;
	p->keyDown = s->timeFollow ? down(key - 60, 5u - s->timeFollow) : 0;
	p->biasDown = one + two > 255 ? 255 : one + two;
	p->velocityDown = (by < 0 ? -by : by) - down(by * (velocity - 64) * 4, 8);
	int target = ampOf(m, r, p);
	target += s->time[0] ? 0 : s->levels[0];
	memset(&p->amp, 0, sizeof(p->amp));
	ampRamp(r, p, target, 255, s->time[0] ? AMP_BASIC : AMP_ATTACK);
}

static void ampRelease(const M* m, const R* r, P* p) {
	if (p->ampPhase < AMP_RELEASE) {
		uint8_t const time = sliceOf(m, r, p)->time[4];
		ampRamp(r, p, 0, time ? -time : 1, AMP_RELEASE);
	}
}

// While a note is held, the volume's changes are followed whenever the pitch is seen to
static void ampFollow(const M* m, const R* r, P* p) {
	const struct Mt32Slice* const s = sliceOf(m, r, p);
	if (p->ampPhase != AMP_SUSTAIN || !s->levels[3]) {
		return;
	}
	int const target = ampOf(m, r, p) + s->levels[3], delta = target - p->ampTarget;
	bool const lower = delta < 0;
	uint8_t step = (uint8_t) (r->logTime[(uint8_t) (lower ? -delta : delta)] - 2);
	step |= lower ? 0x80 : 0;
	// (A ramp may still be going: it turns round then)
	step ^= lower != (((uint32_t) (uint8_t) target << 18) < p->amp.now) ? 0x80 : 0;
	ampRamp(r, p, target, step, AMP_SUSTAIN - 1);
}

static void ampNext(M* m, const R* r, P* p) {
	const struct Mt32Slice* const s = sliceOf(m, r, p);
	if (p->ampPhase >= AMP_DEAD || !p->playing) {
		return;
	}
	int const point = p->ampPhase;
	int phase = point + 1, target = 0, step = 0;
	if (phase == AMP_DEAD) {
		p->ampPhase = AMP_DEAD;
		p->playing = 0;
		return;
	}
	bool silent = !s->levels[3] && phase == AMP_4;
	if (!s->levels[3] && !r->old && !s->levels[2]) {
		silent |= phase == AMP_3 || (!s->levels[1] && (phase == AMP_2 || (!s->levels[0] && phase == AMP_ATTACK)));
	}
	if (!silent) {
		target = ampOf(m, r, p);
		if (phase >= AMP_SUSTAIN) {
			if (!s->levels[3]) {
				p->ampPhase = (uint8_t) phase;
				p->playing = 0;
				return;
			}
			if (!m->polys[p->poly].sustain) {
				phase = AMP_RELEASE;
				target = 0;
				step = s->time[4] ? -s->time[4] : 1;
			} else {
				target += s->levels[3];
			}
		} else {
			target += s->levels[point];
		}
	}
	if (phase < AMP_SUSTAIN || silent) {
		int time = s->time[point];
		if (phase == AMP_ATTACK) {
			time -= down(m->polys[p->poly].velocity - 64, 6u - s->timeVelocity);
			time = time <= 0 && s->time[point] ? 1 : time;
		} else {
			time -= p->keyDown;
		}
		if (time > 0) {
			int delta = target - p->ampTarget;
			bool const lower = delta <= 0;
			if (!delta) {
				// (With nothing to do no ramp would ever end)
				delta = -1;
				if (--target < 0) {
					delta = 1;
					target = 1;
				}
			}
			step = r->logTime[(uint8_t) (lower ? -delta : delta)] - time;
			step = step <= 0 ? 1 : step;
			step |= lower ? 0x80 : 0;
		} else {
			step = target >= p->ampTarget ? 0xff : 127;
		}
	}
	ampRamp(r, p, target, step, phase);
}

// --- The filter

static int8_t const follow21[17] = { -21, -10, -5, 0, 2, 5, 8, 10, 13, 16, 18, 21, 26, 32, 42, 21, 21 };

static void cutoffRamp(const R* r, P* p, int target, int step, int phase) {
	p->cutoffTarget = (uint8_t) target;
	p->cutoffPhase = (uint8_t) phase;
	rampStart(r, &p->cutoff, (uint8_t) target, (uint8_t) step);
}

static void cutoffStart(const M* m, const R* r, P* p, int key, int velocity) {
	static int8_t const biases[15] = { 85, 42, 21, 16, 10, 5, 2, 0, -2, -5, -10, -16, -21, -74, -85 };
	const struct Mt32Slice* const s = sliceOf(m, r, p);
	int base = (follow21[s->cutoffFollow] - follow21[s->pitchFollow]) * (key - 60);
	int const bias = s->cutoffBias & 0x40 ? s->cutoffBias - 31 - key : key - 33 - s->cutoffBias;
	base += bias < 0 ? bias * biases[s->cutoffBiasLevel] : 0;
	base += (s->cutoff << 4) - 800;
	if (base >= 0) {
		int const over = (int) (p->basePitch >> 4) + base - 3584;
		base -= over > 0 ? over : 0;
	} else if (r->old) {
		base = base <= -0x400 ? -400 : base;
	} else {
		base = base < -2048 ? -2048 : base;
	}
	base = down(base + 2056, 4);
	p->cutoffBase = (uint8_t) (base > 255 ? 255 : base);

	int times = (velocity * s->cutoffVelocity >> 6) + 109 - s->cutoffVelocity + down(key - 60, 4u - s->cutoffDepthFollow);
	times = (times < 0 ? 0 : times) * s->cutoffDepth >> 6;
	p->cutoffMultiple = times > 255 ? 255 : (uint32_t) times;
	p->cutoffKeyDown = s->cutoffTimeFollow ? down(key - 60, 5u - s->cutoffTimeFollow) : 0;
	int const target = (int) (p->cutoffMultiple * s->cutoffLevel[0] >> 8), time = s->cutoffTime[0] - p->cutoffKeyDown;
	int const step = time <= 0 ? 0xff : r->logTime[target] - time;
	memset(&p->cutoff, 0, sizeof(p->cutoff));
	cutoffRamp(r, p, target, step <= 0 ? 1 : step, CUTOFF_ATTACK);
}

static void cutoffRelease(const M* m, const R* r, P* p) {
	if (p->cutoffPhase < CUTOFF_RELEASE) {
		uint8_t const time = sliceOf(m, r, p)->cutoffTime[4];
		cutoffRamp(r, p, 0, time ? -time : 1, CUTOFF_DONE - 1);
	}
}

static void cutoffNext(const M* m, const R* r, P* p) {
	const struct Mt32Slice* const s = sliceOf(m, r, p);
	int const point = p->cutoffPhase, phase = point + 1;
	if (phase >= CUTOFF_DONE) {
		cutoffRamp(r, p, 0, 0, CUTOFF_DONE);
		return;
	}
	if (phase >= CUTOFF_SUSTAIN) {
		if (m->polys[p->poly].sustain) {
			cutoffRamp(r, p, (int) (p->cutoffMultiple * s->cutoffLevel[3] >> 8), 0, phase);
		} else {
			p->cutoffPhase = (uint8_t) phase;
			cutoffRelease(m, r, p);
		}
		return;
	}
	int const time = s->cutoffTime[point] - p->cutoffKeyDown;
	int target = (int) (p->cutoffMultiple * s->cutoffLevel[point] >> 8), step;
	if (time > 0) {
		int delta = target - p->cutoffTarget;
		if (!delta) {
			delta = target ? -1 : 1;
			target += delta;
		}
		step = r->logTime[delta < 0 ? -delta : delta] - time;
		step = step <= 0 ? 1 : step;
		step |= delta < 0 ? 0x80 : 0;
	} else {
		step = target >= p->cutoffTarget ? 0xff : 127;
	}
	cutoffRamp(r, p, target, step, phase);
}

// --- Pitch: 4096 to the octave

static int pitchOfKey(int key) {
	int const n = key < 60 ? 60 - key : key - 60, v = (n * 8192 + 12) / 24;   // (never halfway between two)
	return key < 60 ? -v : v;
}
static int coarse(int v) { return (v - 36) * 4096 / 12; }
static int fine(int v) { return (v - 50) * 4096 / 1200; }

static int pitchLevel(const struct Mt32Slice* s, unsigned n, int velocity) {
	uint32_t times = 21845;
	if (s->pitchVelocity) {
		uint32_t const v = 127u - (uint32_t) velocity;
		// (The old one has nothing to stop it going above 3, and what it does then is Munt's guess)
		uint32_t const scaled = s->pitchVelocity > 3 ? (v << 8) >> ((3u - s->pitchVelocity) & 31) : v << (5 + s->pitchVelocity);
		times = (32768 - scaled) * 21845 >> 15;
	}
	return down((int) ((uint32_t) (s->pitchLevel[n] - 50) * times), 16u - s->pitchDepth);
}

static void pitchStart(const M* m, const R* r, P* p, int key, int velocity) {
	static int16_t const follow[17] = { -8192, -4096, -2048, 0, 1024, 2048, 3072, 4096, 5120, 6144, 7168, 8192, 10240, 12288, 16384, 8198, 8226 };
	const struct Mt32Slice* const s = sliceOf(m, r, p);
	const struct Mt32Patch* const patch = &m->memory.parts[p->owner].patch;
	int base = down(pitchOfKey(key) * follow[s->pitchFollow], 13) + coarse(s->coarse) + fine(s->fine) + fine(patch->fine);
	base += r->old ? coarse(patch->keyShift + 12) : 0;
	base += p->wave.pcm != NO_PCM ? r->waves[p->wave.pcm].pitch : s->waveform & 1 ? 33037 : 37133;
	base = r->old ? base & 0xffff : base < 0 ? 0 : base > 59392 ? 59392 : base;   // (it runs over in the old one, and some games' sounds count on it)
	p->basePitch = (uint32_t) base;
	p->pitchNow = p->pitchTarget = pitchLevel(s, 0, velocity);
	p->pitchPhase = 0;
	p->pitchKeyDown = s->pitchTimeFollow ? (int8_t) down(key - 60, 5u - s->pitchTimeFollow) : 0;
	p->elapsed = 0;
	p->increment = p->counter = 0;
	p->lfo = p->pitchStep = 0;
	p->pitchDue = 0;
	p->shifts = 0;
	p->pitch = (uint16_t) base;
}

static void pitchSet(const M* m, const R* r, P* p) {
	int v = (int) p->basePitch + p->pitchNow;
	v += p->wave.pcm == NO_PCM || !r->waves[p->wave.pcm].untuned ? m->tune : 0;
	v += sliceOf(m, r, p)->bender & 1 ? m->parts[p->owner].bend : 0;
	v = r->old ? v & 0xffff : v < 0 ? 0 : v;
	p->pitch = (uint16_t) (v > 59392 ? 59392 : v);
	ampFollow(m, r, p);
}

static void pitchGo(P* p, int target, uint8_t time) {
	static uint16_t const divisors[8] = { 34078, 37162, 40526, 44194, 48194, 52556, 57312, 62499 };
	bool const lower = target < p->pitchNow;
	int delta = target - p->pitchNow;
	delta = delta > 32767 || delta < -32768 ? 32767 : delta;
	uint32_t v = ((uint32_t) (lower ? -delta : delta) & 0xffff) << 16;
	unsigned up = 0;
	for (; up < 31 && !(v >> 31); up++) {
		v <<= 1;
	}
	time--;
	unsigned const long_ = time >> 3;
	uint16_t const divisor = divisors[time & 7];
	int16_t const step = (int16_t) ((v >> 1 & 0xffff0000) / divisor >> 1);
	int const most = long_ <= 12 ? divisor >> (12 - long_) : 0;
	p->shifts = up + long_ + 2;
	p->pitchStep = (int16_t) (lower ? -step : step);
	p->pitchDue = (uint16_t) ((p->elapsed >> 8) + (uint32_t) (most > 32767 ? 32767 : most));
}

static void pitchThere(const M* m, const R* r, P* p) {
	const struct Mt32Slice* const s = sliceOf(m, r, p);
	for (;;) {
		p->pitchNow = p->pitchTarget + p->lfo;
		if (p->pitchPhase == 3 || p->pitchPhase == 4) {
			int const swing = ((m->parts[p->owner].modulation * s->lfoModulation >> 7) + s->lfoDepth) << 1;
			p->lfo = (int16_t) (p->pitchStep > 0 ? -swing : swing);
			pitchGo(p, p->pitchTarget + p->lfo, (uint8_t) (101 - s->lfoRate));
			break;
		}
		if (p->pitchPhase == 6) {
			break;
		}
		unsigned const n = ++p->pitchPhase == 6 ? 4 : p->pitchPhase;
		p->pitchTarget = pitchLevel(s, n, m->polys[p->poly].velocity);
		int const time = s->pitchTime[n - 1] - p->pitchKeyDown;
		if (time > 0) {
			pitchGo(p, p->pitchTarget, (uint8_t) time);
			break;
		}
	}
	pitchSet(m, r, p);
}

static void pitchNext(const M* m, const R* r, P* p) {
	if (!p->pitchPhase) {
		pitchThere(m, r, p);
		return;
	}
	if (p->pitchPhase == 5) {
		// (On to the last phase at once, without what the arrival would have set)
		const struct Mt32Slice* const s = sliceOf(m, r, p);
		p->pitchPhase = 6;
		p->pitchTarget = pitchLevel(s, 4, m->polys[p->poly].velocity);
		int const time = s->pitchTime[3] - p->pitchKeyDown;
		if (time > 0) {
			pitchGo(p, p->pitchTarget, (uint8_t) time);
			pitchSet(m, r, p);
		} else {
			pitchThere(m, r, p);
		}
		return;
	}
	int left = (int16_t) (uint16_t) ((p->elapsed >> 8) - p->pitchDue);
	if (left >= 0) {
		pitchThere(m, r, p);
		return;
	}
	unsigned by = p->shifts;
	if (by > 13) {
		left = down(left, (by - 13) & 31);
		by = 13;
	}
	p->pitchNow = down(left * p->pitchStep, by) + p->pitchTarget + p->lfo;
	pitchSet(m, r, p);
}

static uint16_t pitchTick(const M* m, const R* r, P* p) {
	if (!p->counter) {
		p->elapsed = (p->elapsed + (uint32_t) p->increment) & 0xffffff;
		// (About 4000 times a second: the processor is never quite in time)
#ifdef MT32_STEADY
		p->counter = 8;
#else
		p->random = p->random * 1103515245 + 12345;
		p->counter = 8 + (int32_t) (p->random >> 16 & 3);
#endif
		p->increment = (r->fast ? 375 : 250) * p->counter >> 4;
		pitchNext(m, r, p);
	}
	p->counter--;
	return p->pitch;
}

// --- Partials and notes

static void polyEnds(M* m, unsigned n);

static void partialStop(M* m, unsigned n) {
	P* const p = &m->partials[n];
	if (p->owner == NONE) {
		return;
	}
	struct Mt32Poly* const y = &m->polys[p->poly];
	p->owner = NONE;
	m->idle[m->idleCount++] = (uint8_t) n;
	for (unsigned k = 0; k < 4; k++) {
		if (y->partials[k] == n) {
			y->partials[k] = NONE;
			y->count--;
		}
	}
	m->parts[y->part].count--;
	if (!y->count) {
		polyEnds(m, p->poly);
	}
	p->wave.active = 0;
	if (hasRingSlave(p)) {
		partialStop(m, p->pair);
		p->pair = NONE;
	}
	if (p->pair != NONE) {
		m->partials[p->pair].pair = NONE;
		p->pair = NONE;
	}
}

static void partialStart(M* m, const R* r, unsigned n, unsigned poly, unsigned tone, unsigned slice, unsigned drum, unsigned pair) {
	static uint8_t const pcms[13] = { 0, 0, 2, 2, 1, 3, 3, 0, 3, 0, 2, 1, 3 }, mixes[13] = { 0, 1, 0, 1, 1, 0, 1, 3, 3, 2, 2, 2, 2 };
	P* const p = &m->partials[n];
	struct Mt32Poly const* const y = &m->polys[poly];
	struct Mt32Tone const* const t = toneOf(m, r, tone);
	struct Mt32Slice const* const s = &t->slices[slice];
	unsigned const structure = slice < 2 ? t->structure12 : t->structure34;
	p->poly = (uint8_t) poly;
	p->tone = (uint16_t) tone;
	p->slice = (uint8_t) slice;
	p->drum = (uint8_t) drum;
	p->mix = mixes[structure];
	p->position = slice & 1;
	p->pair = (uint8_t) pair;
	p->echo = (drum != NONE ? m->memory.drums[drum].echo : m->memory.parts[y->part].patch.echo) != 0;
	int pan = drum != NONE ? m->memory.drums[drum].pan : m->memory.parts[y->part].pan;
	if (p->mix == 3) {
		// Two that are apart, each with half the way
		pan = (p->position ? pan < 7 ? pan : 7 : pan > 7 ? pan - 7 : 0) << 1;
		p->mix = 0;
		p->pair = NONE;
	} else {
		pan &= 14;
	}
	// (Every other four are mixed in upside down)
	p->left = n & 4 ? -r->pan[pan] : r->pan[pan];
	p->right = n & 4 ? -r->pan[14 - pan] : r->pan[14 - pan];
	unsigned pcm = NO_PCM;
	if (pcms[structure] >> (p->position ^ 1) & 1) {
		pcm = s->pcm + (r->waveCount > 128 && s->waveform > 1 ? 128u : 0);
	}
	int const width = (y->velocity - 64) * (s->widthVelocity - 7) + r->width[s->width];
	p->wave.pcm = (uint16_t) pcm;
	ampStart(m, r, p, y->key, y->velocity);
	pitchStart(m, r, p, y->key, y->velocity);
	cutoffStart(m, r, p, y->key, y->velocity);
	waveStart(r, &p->wave, pcm, s->waveform & 1, (uint8_t) (width < 0 ? 0 : width > 255 ? 255 : width), s->resonance + 1u, ringSlave(p));
	p->lastPitch = 0xffff;
	p->lastAmp = p->lastCutoff = 0xffffffff;
}

static void polyEnds(M* m, unsigned n) {
	struct Mt32Poly* const y = &m->polys[n];
	struct Mt32Part* const part = &m->parts[y->part];
	uint8_t before = NONE;
	for (uint8_t k = part->first; k != NONE && k != n; k = m->polys[k].next) {
		before = k;
	}
	if (before == NONE) {
		part->first = y->next;
	} else {
		m->polys[before].next = y->next;
	}
	part->last = part->last == n ? before : part->last;
	y->state = INACTIVE;
	y->next = y->part = NONE;
	m->aborting = m->aborting == n ? NONE : m->aborting;
}

static bool polyRelease(M* m, const R* r, unsigned n) {
	struct Mt32Poly* const y = &m->polys[n];
	if (y->state >= RELEASING) {
		return false;
	}
	y->state = RELEASING;
	for (unsigned k = 0; k < 4; k++) {
		if (y->partials[k] != NONE) {
			P* const p = &m->partials[y->partials[k]];
			ampRelease(m, r, p);
			p->pitchPhase = 5;
			p->lfo = 0;
			p->pitchDue = (uint16_t) (p->elapsed >> 8);
			cutoffRelease(m, r, p);
		}
	}
	return true;
}

static bool polyOff(M* m, const R* r, unsigned n, bool held) {
	struct Mt32Poly* const y = &m->polys[n];
	if (!held || y->state != PLAYING) {
		return !held && polyRelease(m, r, n);
	}
	y->state = HELD;
	return true;
}

static bool polyAbort(M* m, const R* r, unsigned n) {
	struct Mt32Poly* const y = &m->polys[n];
	if (m->aborting != NONE) {
		return false;
	}
	for (unsigned k = 0; k < 4; k++) {
		if (y->partials[k] != NONE) {
			ampRamp(r, &m->partials[y->partials[k]], 64, 255, AMP_RELEASE);
			m->aborting = (uint8_t) n;
		}
	}
	return true;
}

static bool abortState(M* m, const R* r, unsigned part, unsigned state) {
	for (uint8_t n = m->parts[part].first; n != NONE; n = m->polys[n].next) {
		if (m->polys[n].state == state) {
			return polyAbort(m, r, n);
		}
	}
	return false;
}
static bool abortHeld(M* m, const R* r, unsigned part) {
	return abortState(m, r, part, HELD) || (m->parts[part].first != NONE && polyAbort(m, r, m->parts[part].first));
}
static bool abortReleasing(M* m, const R* r, unsigned part) { return abortState(m, r, part, RELEASING) || abortHeld(m, r, part); }
static bool over(const M* m, unsigned part) { return m->parts[part].count > m->memory.system.reserve[part]; }

static unsigned sounding(const M* m, unsigned part) {
	unsigned count = 0;
	for (uint8_t n = m->parts[part].first; n != NONE; n = m->polys[n].next) {
		count += m->polys[n].state != RELEASING ? m->polys[n].count : 0;
	}
	return count;
}

// From the last part up to this one (the rhythm is above all of them), one that has more than its reserve gives a note
static bool abortOver(M* m, const R* r, int from, bool releasing) {
	for (int n = 7; n >= from; n--) {
		unsigned const part = n < 0 ? RHYTHM : (unsigned) n;
		if (over(m, part) && (releasing ? abortState(m, r, part, RELEASING) : abortHeld(m, r, part))) {
			return true;
		}
	}
	return false;
}

static bool oldRoom(M* m, const R* r, unsigned need, unsigned part) {
	uint8_t const* const reserve = m->memory.system.reserve;
	while (m->aborting == NONE && m->idleCount < need) {
		bool const more = sounding(m, part) + need > reserve[part];
		if (more && m->memory.parts[part].patch.assign & 1) {
			return false;
		}
		if (more && need <= reserve[part]) {
			if (!abortReleasing(m, r, part)) {
				return false;
			}
			continue;
		}
		bool freed = false;
		for (int n = 7; n >= (more && part < 8 ? (int) part : 0); n--) {
			if (over(m, (unsigned) n)) {
				freed = abortReleasing(m, r, (unsigned) n);
				break;
			}
		}
		if (!freed && !(over(m, RHYTHM) && abortReleasing(m, r, RHYTHM)) && (more || !abortReleasing(m, r, part))) {
			return false;
		}
	}
	return true;
}

static bool newRoom(M* m, const R* r, unsigned need, unsigned part) {
	if (m->idleCount >= need || abortOver(m, r, 0, true)) {
		return true;
	}
	int const from = part == RHYTHM ? -1 : (int) part;
	if (sounding(m, part) + need > m->memory.system.reserve[part]) {
		if (m->memory.parts[part].patch.assign & 1) {
			return false;
		}
		if (abortOver(m, r, from, false)) {
			return true;
		}
		if (need > m->memory.system.reserve[part]) {
			return false;
		}
	} else if (abortOver(m, r, -1, false)) {
		return true;
	}
	return abortHeld(m, r, part);
}

static void play(M* m, const R* r, unsigned part, unsigned tone, unsigned drum, unsigned key, unsigned velocity) {
	struct Mt32Tone const* const t = toneOf(m, r, tone);
	uint8_t const assign = m->memory.parts[part].patch.assign;
	struct Mt32Part* const a = &m->parts[part];
	unsigned need = 0;
	for (unsigned n = 0; n < 4; n++) {
		need += t->mute >> n & 1;
	}
	if (!need) {
		return;
	}
	if (!(assign & 2)) {
		// One of each key only
		for (uint8_t n = a->first; n != NONE; n = m->polys[n].next) {
			if (m->polys[n].key == key) {
				polyAbort(m, r, n);
				break;
			}
		}
		if (m->aborting != NONE) {
			return;
		}
	}
	if (!(r->old ? oldRoom : newRoom)(m, r, need, part) || m->aborting != NONE || m->idleCount < need) {
		return;
	}
	uint8_t poly = 0;
	while (m->polys[poly].part != NONE) {
		poly++;                       // (there are as many as partials)
	}
	struct Mt32Poly* const y = &m->polys[poly];
	*y = (struct Mt32Poly) { (uint8_t) part, (uint8_t) key, (uint8_t) velocity, (uint8_t) need, !t->noSustain, PLAYING, { NONE, NONE, NONE, NONE }, NONE, 0 };
	if (a->first == NONE) {
		a->first = a->last = poly;
	} else if (assign & 1) {
		y->next = a->first;
		a->first = poly;
	} else {
		m->polys[a->last].next = poly;
		a->last = poly;
	}
	for (unsigned n = 0; n < 4; n++) {
		if (t->mute >> n & 1) {
			y->partials[n] = m->idle[--m->idleCount];
			m->partials[y->partials[n]].owner = (uint8_t) part;
			a->count++;
		}
	}
	for (unsigned n = 0; n < 4; n++) {
		if (y->partials[n] != NONE) {
			partialStart(m, r, y->partials[n], poly, tone, n, drum, y->partials[n ^ 1]);
		}
	}
}

// --- Parts

static void noteOff(M* m, const R* r, unsigned part, unsigned key) {
	bool const held = m->parts[part].pedal && key;
	for (uint8_t n = m->parts[part].first; n != NONE; n = m->polys[n].next) {
		if (m->polys[n].key == key && (m->polys[n].sustain || !key) && polyOff(m, r, n, held)) {
			break;
		}
	}
}

static unsigned keyOf(const M* m, const R* r, unsigned part, unsigned key) {
	if (part == RHYTHM || r->old) {
		return key;
	}
	int k = (int) key + m->memory.parts[part].patch.keyShift;
	while (k < 36) {
		k += 12;
	}
	while (k > 132) {
		k -= 12;
	}
	return (unsigned) k - 24;
}

static void noteOn(M* m, const R* r, unsigned part, unsigned key, unsigned velocity) {
	if (part != RHYTHM) {
		play(m, r, part, 256 + part, NONE, keyOf(m, r, part, key), velocity);
		return;
	}
	if (key < 24 || key > 108) {
		return;
	}
	unsigned const drum = key - 24, tone = m->memory.drums[drum].tone;
	if (tone == 127 || tone >= r->drumTones) {
		return;
	}
	if (tone == 64 + 6 || tone == 64 + 7) {
		noteOff(m, r, RHYTHM, 0);     // (the open hi-hat and what closes it)
		key = tone == 64 + 6;
	}
	play(m, r, RHYTHM, tone + 128, drum, key, velocity);
}

static void allRelease(M* m, const R* r, unsigned part) {
	for (uint8_t n = m->parts[part].first; n != NONE; n = m->polys[n].next) {
		polyRelease(m, r, n);
	}
}

static void pedal(M* m, const R* r, unsigned part, bool on) {
	bool const let = m->parts[part].pedal && !on;
	m->parts[part].pedal = on;
	for (uint8_t n = m->parts[part].first; let && n != NONE; n = m->polys[n].next) {
		if (m->polys[n].state == HELD) {
			polyRelease(m, r, n);
		}
	}
}

static void bendRange(M* m, unsigned part) { m->parts[part].bendRange = (uint16_t) (m->memory.parts[part].patch.benderRange * 683); }

static void controllers(M* m, const R* r, unsigned part) {
	m->parts[part].modulation = 0;
	m->parts[part].expression = 100;
	m->parts[part].bend = 0;
	pedal(m, r, part, false);
}

static void toneAnew(M* m, const R* r, unsigned part) {
	struct Mt32Patch const* const patch = &m->memory.parts[part].patch;
	m->parts[part].pedal = 0;
	allRelease(m, r, part);
	m->memory.tones[part] = *toneOf(m, r, patch->group * 64u + patch->tone);
}

static void program(M* m, const R* r, unsigned part, unsigned n) {
	if (part != RHYTHM) {
		m->memory.parts[part].patch = m->memory.patches[n];
		toneAnew(m, r, part);
		bendRange(m, part);
	}
}

static void control(M* m, const R* r, unsigned part, unsigned what, unsigned v) {
	struct Mt32Part* const a = &m->parts[part];
	struct Mt32PartSetup* const s = &m->memory.parts[part];
	switch (what) {
		case 0x01: a->modulation = (uint8_t) v; break;
		case 0x06:
			if (!a->nrpn && !a->rpn) {
				s->patch.benderRange = (uint8_t) (v > 24 ? 24 : v);
				bendRange(m, part);
			}
			break;
		case 0x07: s->level = (uint8_t) (v * 100 / 127); break;
		case 0x0a: s->pan = (uint8_t) (r->old ? v / 9 : (v << 3) / 68); break;
		case 0x0b: a->expression = (uint8_t) (v * 100 / 127); break;
		case 0x40: pedal(m, r, part, v >= 64); break;
		case 0x62: case 0x63: a->nrpn = 1; break;
		case 0x64: a->nrpn = 0; a->rpn = (uint16_t) ((a->rpn & 0xff00) | v); break;
		case 0x65: a->nrpn = 0; a->rpn = (uint16_t) ((a->rpn & 0xff) | v << 8); break;
		case 0x79: controllers(m, r, part); break;
		case 0x7c: case 0x7d: case 0x7e: case 0x7f: pedal(m, r, part, false);   // fallthrough
		case 0x7b:
			for (uint8_t n = a->first; n != NONE; n = m->polys[n].next) {
				if (m->polys[n].sustain) {
					polyOff(m, r, n, a->pedal);
				}
			}
			break;
		default: break;
	}
}

static void message(M* m, const R* r, unsigned status, unsigned one, unsigned two) {
	uint8_t const* const parts = m->channels[status & 15];
	for (unsigned n = m->abortingAt; n < 9 && parts[n] != NONE; n++) {
		unsigned const part = parts[n];
		switch (status >> 4) {
			case 0x9: if (two) { noteOn(m, r, part, one, two); break; }   // fallthrough
			case 0x8: noteOff(m, r, part, keyOf(m, r, part, one)); break;
			case 0xb: control(m, r, part, one, two); break;
			case 0xc: program(m, r, part, one); break;
			case 0xe: m->parts[part].bend = down(((int) (two << 7 | one) - 8192) * m->parts[part].bendRange, 14); break;
			default: break;
		}
		if (m->aborting != NONE) {
			m->abortingAt = (uint8_t) n;
			return;
		}
		m->abortingAt = 0;
	}
}

// --- The reverb: a delay with a filter, three all-passes and three combs, or one long delay

struct Room {
	uint16_t sizes[7];                // the all-passes', the delay's and the combs'
	uint16_t left[3], right[3];
	uint8_t filters[4], back[3][8], dry[8], wet[8], low;
};
static struct Room const rooms[2][3] = {
	{ { { 994, 729, 78, 706, 2349, 2839, 3632 }, { 2349, 141, 1960 }, { 1174, 1570, 145 }, { 0xa0, 0x60, 0x60, 0x60 },
			{ { 0x28, 0x48, 0x60, 0x78, 0x80, 0x88, 0x90, 0x98 }, { 0x28, 0x48, 0x60, 0x78, 0x80, 0x88, 0x90, 0x98 }, { 0x28, 0x48, 0x60, 0x78, 0x80, 0x88, 0x90, 0x98 } },
			{ 0xa0, 0xa0, 0xa0, 0xa0, 0xb0, 0xb0, 0xb0, 0xd0 }, { 0x10, 0x30, 0x50, 0x70, 0x90, 0xc0, 0xf0, 0xf0 }, 0x60 },
		{ { 1324, 809, 176, 962, 2619, 3545, 4519 }, { 2618, 1760, 4518 }, { 1300, 3532, 2274 }, { 0x80, 0x60, 0x60, 0x60 },
			{ { 0x28, 0x48, 0x60, 0x70, 0x78, 0x80, 0x90, 0x98 }, { 0x28, 0x48, 0x60, 0x78, 0x80, 0x88, 0x90, 0x98 }, { 0x28, 0x48, 0x60, 0x78, 0x80, 0x88, 0x90, 0x98 } },
			{ 0xa0, 0xa0, 0xb0, 0xb0, 0xb0, 0xb0, 0xb0, 0xe0 }, { 0x10, 0x30, 0x50, 0x70, 0x90, 0xc0, 0xf0, 0xf0 }, 0x60 },
		{ { 969, 644, 157, 117, 2259, 2839, 3539 }, { 2259, 718, 1769 }, { 1136, 2128, 1 }, { 0, 0x20, 0x20, 0x20 },
			{ { 0x30, 0x58, 0x78, 0x88, 0xa0, 0xb8, 0xc0, 0xd0 }, { 0x30, 0x58, 0x78, 0x88, 0xa0, 0xb8, 0xc0, 0xd0 }, { 0x30, 0x58, 0x78, 0x88, 0xa0, 0xb8, 0xc0, 0xd0 } },
			{ 0xa0, 0xa0, 0xb0, 0xb0, 0xb0, 0xb0, 0xc0, 0xe0 }, { 0x10, 0x30, 0x50, 0x70, 0x90, 0xc0, 0xf0, 0xf0 }, 0x80 } },
	{ { { 994, 729, 78, 576, 2040, 2752, 3629 }, { 2040, 687, 1814 }, { 1019, 2072, 1 }, { 0xb0, 0x60, 0x60, 0x60 },
			{ { 0x28, 0x48, 0x60, 0x70, 0x78, 0x80, 0x90, 0x98 }, { 0x28, 0x48, 0x60, 0x78, 0x80, 0x88, 0x90, 0x98 }, { 0x28, 0x48, 0x60, 0x78, 0x80, 0x88, 0x90, 0x98 } },
			{ 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80 }, { 0x10, 0x20, 0x30, 0x40, 0x50, 0x70, 0xa0, 0xe0 }, 0x80 },
		{ { 1324, 809, 176, 962, 2619, 3545, 4519 }, { 2618, 1760, 4518 }, { 1300, 3532, 2274 }, { 0x90, 0x60, 0x60, 0x60 },
			{ { 0x28, 0x48, 0x60, 0x70, 0x78, 0x80, 0x90, 0x98 }, { 0x28, 0x48, 0x60, 0x78, 0x80, 0x88, 0x90, 0x98 }, { 0x28, 0x48, 0x60, 0x78, 0x80, 0x88, 0x90, 0x98 } },
			{ 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80 }, { 0x10, 0x20, 0x30, 0x40, 0x50, 0x70, 0xa0, 0xe0 }, 0x80 },
		{ { 969, 644, 157, 117, 2259, 2839, 3539 }, { 2259, 718, 1769 }, { 1136, 2128, 1 }, { 0, 0x60, 0x60, 0x60 },
			{ { 0x28, 0x48, 0x60, 0x70, 0x78, 0x80, 0x90, 0x98 }, { 0x28, 0x48, 0x60, 0x78, 0x80, 0x88, 0x90, 0x98 }, { 0x28, 0x48, 0x60, 0x78, 0x80, 0x88, 0x90, 0x98 } },
			{ 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80 }, { 0x10, 0x20, 0x30, 0x40, 0x50, 0x70, 0xa0, 0xe0 }, 0x80 } },
};
enum { TAP = 3, TAP_SIZE = 16003, TAP_FILTER = 0x68 };
static uint16_t const tapsLeft[8] = { 400, 624, 960, 1488, 2256, 3472, 5280, 8000 }, tapsRight[8] = { 800, 1248, 1920, 2976, 4512, 6944, 10560, 16000 };
static uint8_t const tapDry[2][16] = {
	{ 0x20, 0x50, 0x50, 0x50, 0x50, 0x50, 0x50, 0x50, 0x20, 0x50, 0x50, 0x50, 0x50, 0x50, 0x50, 0x50 },
	{ 0x10, 0x10, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x10, 0x20, 0x20, 0x10, 0x20, 0x10, 0x20, 0x10 },
}, tapWet[2][8] = { { 0x18, 0x18, 0x28, 0x40, 0x60, 0x80, 0xa8, 0xf8 }, { 0x08, 0x18, 0x28, 0x40, 0x60, 0x80, 0xa8, 0xf8 } };

static void echoSet(M* m, const R* r) {
	struct Mt32System const* const s = &m->memory.system;
	uint8_t const time = s->echoTime & 7, level = s->echoLevel & 7, mode = !time && !level ? NONE : s->echoMode & 3;
	if (mode != m->echoMode) {
		m->echoMode = mode;
		memset(m->echo, 0, sizeof(m->echo));
		memset(m->echoAt, 0, sizeof(m->echoAt));
	}
	if (mode == TAP) {
		m->echoDry = tapDry[r->old][level + (!time || (time == 1 && level == 1) ? 8 : 0)];
		m->echoWet = tapWet[r->old][level];
		m->echoBack[0] = level < 3 || time < 6 ? 0x68 : 0x60;
	} else if (mode != NONE) {
		struct Room const* const room = &rooms[r->old][mode];
		m->echoDry = room->dry[level];
		m->echoWet = room->wet[level];
		for (unsigned n = 0; n < 3; n++) {
			m->echoBack[n] = room->back[n][time];
		}
	}
}

static int16_t by(int v, uint8_t times) { return (int16_t) down(v * times, 8); }
static int16_t back(const int16_t* line, unsigned size, unsigned at, unsigned by_) { return line[at >= by_ ? at - by_ : at + size - by_]; }

static void echo(M* m, const R* r, struct Mt32Streams* s, unsigned from, unsigned count) {
	if (m->echoMode == NONE) {
		memset(s->wet[0] + from, 0, count * sizeof(int16_t));
		memset(s->wet[1] + from, 0, count * sizeof(int16_t));
		return;
	}
	if (m->echoMode == TAP) {
		unsigned const left = tapsLeft[m->memory.system.echoTime & 7], right = tapsRight[m->memory.system.echoTime & 7];
		for (unsigned n = from; n < from + count; n++) {
			int16_t const in = by((int16_t) (down(s->send[0][n], 1) + down(s->send[1][n], 1)), m->echoDry), last = m->echo[m->echoAt[0]];
			unsigned const at = m->echoAt[0] + 1u < TAP_SIZE ? m->echoAt[0] + 1u : 0;
			m->echoAt[0] = (uint16_t) at;
			int16_t const with = (int16_t) (in + by(back(m->echo, TAP_SIZE, at, right + 1), m->echoBack[0]));
			m->echo[at] = (int16_t) (by(last, TAP_FILTER) - with);
			s->wet[0][n] = by(back(m->echo, TAP_SIZE, at, left + 2), m->echoWet);
			s->wet[1][n] = by(back(m->echo, TAP_SIZE, at, right + 2), m->echoWet);
		}
		return;
	}
	struct Room const* const room = &rooms[r->old][m->echoMode];
	int16_t* lines[7];
	int16_t* line = m->echo;
	for (unsigned n = 0; n < 7; line += room->sizes[n++]) {
		lines[n] = line;
	}
	uint16_t* const at = m->echoAt;
	for (unsigned n = from; n < from + count; n++) {
		int16_t const in = by((int16_t) (down(s->send[0][n], 2) + down(s->send[1][n], 2)), m->echoDry);
		int16_t const before = lines[3][at[3]];
		at[3] = (uint16_t) (at[3] + 1 < room->sizes[3] ? at[3] + 1 : 0);
		int16_t link = lines[3][at[3]];
		lines[3][at[3]] = by((int16_t) (by(before, room->filters[0]) + in), room->low);
		for (unsigned k = 0; k < 3; k++) {
			at[k] = (uint16_t) (at[k] + 1 < room->sizes[k] ? at[k] + 1 : 0);
			int16_t* const place = &lines[k][at[k]];
			int16_t const old = *place;
			*place = (int16_t) (link - down(old, 1));
			link = (int16_t) (old + down(*place, 1));
		}
		int16_t left[3], right[3];
		left[0] = back(lines[4], room->sizes[4], at[4], room->left[0] - 1u);
		for (unsigned k = 0; k < 3; k++) {
			unsigned const c = k + 4;
			int16_t const last = lines[c][at[c]];
			at[c] = (uint16_t) (at[c] + 1 < room->sizes[c] ? at[c] + 1 : 0);
			int16_t const with = (int16_t) (link + by(lines[c][at[c]], m->echoBack[k]));
			lines[c][at[c]] = (int16_t) (by(last, room->filters[k + 1]) - with);
			left[k] = k ? back(lines[c], room->sizes[c], at[c], room->left[k]) : left[0];
			right[k] = back(lines[c], room->sizes[c], at[c], room->right[k]);
		}
		s->wet[0][n] = by(clip(left[0] + down(left[0], 1) + left[1] + down(left[1], 1) + left[2]), m->echoWet);
		s->wet[1][n] = by(clip(right[0] + down(right[0], 1) + right[1] + down(right[1], 1) + right[2]), m->echoWet);
	}
}

// --- System messages: writes to its memory

static void channelsSet(M* m, const R* r, int first, int last) {
	memset(m->channels, NONE, sizeof(m->channels));
	for (int n = 0; n < 9; n++) {
		if (n >= first && n <= last) {
			allRelease(m, r, (unsigned) n);
			controllers(m, r, (unsigned) n);
		}
		uint8_t const channel = m->memory.system.channel[n];
		if (channel < 16) {
			uint8_t* p = m->channels[channel];
			while (*p != NONE) {
				p++;
			}
			*p = (uint8_t) n;
		}
	}
}

static void begin(M* m, const R* r) {
	struct Mt32Memory* const e = &m->memory;
	memset(e, 0, sizeof(*e));
	memcpy(e->drums, r->drums, sizeof(e->drums));
	for (unsigned n = 0; n < 128; n++) {
		e->patches[n] = (struct Mt32Patch) { (uint8_t) (n / 64), n % 64, 24, 50, 12, 0, 1, 0 };
	}
	e->system = (struct Mt32System) { .tune = 0x4a, .echoTime = 5, .echoLevel = 3, .volume = 100 };
	memcpy(e->system.reserve, r->reserve, 9);
	for (unsigned n = 0; n < 9; n++) {
		e->system.channel[n] = (uint8_t) (n + 1);
		e->parts[n] = (struct Mt32PartSetup) { { 0, 0, 24, 50, 12, 0, 1, 0 }, 80, r->pans[n], { 0, 127 } };
		controllers(m, r, n);
		m->parts[n].rpn = 0xffff;
		program(m, r, n, r->programs[n & 7]);
		bendRange(m, n);
	}
	echoSet(m, r);
	channelsSet(m, r, 0, 8);
	m->tune = 0;                      // (not what the memory says: the machine forgets to)
}

static void anew(M* m, const R* r) {
	for (unsigned n = 0; n < MT32_PARTIALS; n++) {
		partialStop(m, n);
	}
	begin(m, r);
}

static uint32_t place(uint32_t v) { return (v & 0x7f0000) >> 2 | (v & 0x7f00) >> 1 | (v & 0x7f); }

static void set(uint8_t* to, const uint8_t* data, unsigned at, unsigned count, const uint8_t* limits, unsigned each) {
	for (unsigned n = 0; n < count; n++, at++) {
		if (limits[at % each]) {
			to[at] = least(data[n], limits[at % each]);
		}
	}
}

static void writeAt(M* m, const R* r, uint32_t address, const uint8_t* data, unsigned count) {
	struct Mt32Memory* const e = &m->memory;
	struct { uint32_t at; unsigned each, entries; } const areas[8] = {
		{ place(0x030000), 16, 9 }, { place(0x030110), 4, 85 }, { place(0x040000), 246, 8 }, { place(0x050000), 8, 128 },
		{ place(0x080000), 256, 64 }, { place(0x100000), 23, 1 }, { place(0x200000), 0x4013, 1 }, { place(0x7f0000), 0x3fff, 1 },
	};
	while (count) {
		unsigned area = 0;
		while (area < 8 && (address < areas[area].at || address >= areas[area].at + areas[area].each * areas[area].entries)) {
			area++;
		}
		if (area == 8) {
			return;
		}
		unsigned const at = address - areas[area].at, room = areas[area].each * areas[area].entries - at, n = count < room ? count : room;
		unsigned const first = at / areas[area].each, last = (at + n - 1) / areas[area].each;
		switch (area) {
			case 0:
				set((uint8_t*) e->parts, data, at, n, r->partMost, 16);
				for (unsigned k = first; k <= last; k++) {
					if (k != RHYTHM && (k != first || at % 16 <= 2)) {
						toneAnew(m, r, k);   // (its number was written)
					}
					bendRange(m, k);
				}
				break;
			case 1:
				set((uint8_t*) e->drums, data, at, n, r->drumMost, 4);
				bendRange(m, RHYTHM);
				break;
			case 2:
				set((uint8_t*) e->tones, data, at, n, r->toneMost, 246);
				for (unsigned k = first; k <= last; k++) {
					bendRange(m, k);
				}
				break;
			case 3: set((uint8_t*) e->patches, data, at, n, r->partMost, 8); break;
			case 4: set((uint8_t*) e->own, data, at, n, r->toneMost, 256); break;
			case 5:
				set((uint8_t*) &e->system, data, at, n, r->systemMost, 23);
				m->tune = at ? m->tune : down((e->system.tune - 64) * 171, 6);
				if (at <= 3 && at + n > 1) {
					echoSet(m, r);
				}
				if (at <= 21 && at + n > 13) {
					channelsSet(m, r, (int) at - 13, (int) (at + n) - 13);
				}
				break;
			case 7: anew(m, r); break;
			default: break;
		}
		address += n, data += n, count -= n;
	}
}

static void systemMessage(M* m, const R* r, const uint8_t* s, unsigned count) {
	// Roland, the device or a channel, the MT-32, a write, the address, the data and their sum
	if (count < 6 || s[0] != 0x41 || s[1] > 0x10 || s[2] != 0x16 || (s[3] != 0x12 && s[3] != 0x42)) {
		return;
	}
	unsigned sum = 0;
	for (unsigned n = 4; n < count; n++) {
		sum += s[n];
	}
	if (sum & 127) {
		return;
	}
	if (s[4] == 0x7f) {
		anew(m, r);
		return;
	}
	if (count < 8) {
		return;
	}
	uint32_t address = place((uint32_t) s[4] << 16 | (uint32_t) s[5] << 8 | s[6]);
	const uint8_t* const data = s + 7;
	count -= 8;
	if (s[1] < 0x10) {
		// For the parts on that channel
		uint8_t const* const parts = m->channels[s[1]];
		unsigned each = 0;
		if (address < place(0x010000)) {
			address += place(0x030000);
			each = 16;
		} else if (address < place(0x020000)) {
			address += place(0x030110) - place(0x010000);
		} else if (address < place(0x030000)) {
			address += place(0x040000) - place(0x020000);
			each = 246;
		} else {
			return;
		}
		if (each && *parts != NONE) {
			for (unsigned n = 0; n < 9 && parts[n] != NONE; n++) {
				writeAt(m, r, address + (parts[n] == RHYTHM ? 0 : parts[n] * each), data, count);
			}
			return;
		}
	}
	writeAt(m, r, address, data, count);
}

// --- The cable

void mt32Byte(M* m, uint8_t data) {
	if (data < 0xf8 && m->queueCount < MT32_QUEUE) {
		m->queue[(m->queueAt + m->queueCount++) % MT32_QUEUE] = data;
	}
}

// Takes bytes until a message is done, true, or there are none
static bool take(M* m, const R* r) {
	if (m->waiting) {
		message(m, r, m->status, m->bytes[0], m->bytes[1]);
		m->waiting = m->aborting != NONE;
		return true;
	}
	while (m->queueCount) {
		uint8_t const data = m->queue[m->queueAt];
		m->queueAt = (m->queueAt + 1) % MT32_QUEUE;
		m->queueCount--;
		if (data >= 0x80) {
			unsigned const count = m->systemCount;
			m->systemCount = data == 0xf0;
			m->status = data < 0xf0 ? data : 0;
			m->have = 0;
			if (data == 0xf7 && count && count <= MT32_SYSTEM) {
				systemMessage(m, r, m->system, count - 1);
				return true;
			}
		} else if (m->systemCount) {
			if (m->systemCount <= MT32_SYSTEM) {
				m->system[m->systemCount++ - 1] = data;
			}
		} else if (m->status) {
			m->bytes[m->have++] = data;
			if (m->have == ((m->status & 0xe0) == 0xc0 ? 1 : 2)) {
				m->have = 0;
				message(m, r, m->status, m->bytes[0], (m->status & 0xe0) == 0xc0 ? 0 : m->bytes[1]);
				m->waiting = m->aborting != NONE;
				return true;
			}
		}
	}
	return false;
}

// --- Sound

static void partialMove(M* m, const R* r, P* p) {
	uint32_t const amp = rampNext(&p->amp);
	if (p->amp.raised) {
		p->amp.raised = 0;
		ampNext(m, r, p);
	}
	if (amp != p->lastAmp) {
		p->lastAmp = amp;
		p->wave.amp = (67117056 - amp) >> 10;
	}
	uint16_t const pitch = pitchTick(m, r, p);
	if (pitch != p->lastPitch) {
		p->lastPitch = pitch;
		wavePitch(r, &p->wave, pitch);
	}
	if (p->wave.pcm == NO_PCM) {
		uint32_t const cutoff = rampNext(&p->cutoff);
		if (p->cutoff.raised) {
			p->cutoff.raised = 0;
			cutoffNext(m, r, p);
		}
		if (cutoff != p->lastCutoff) {
			p->lastCutoff = cutoff;
			uint32_t const v = ((uint32_t) p->cutoffBase << 18) + cutoff;
			waveCutoff(r, &p->wave, v > CUTOFF_MOST ? CUTOFF_MOST : v);
		}
	}
	waveNext(r, &p->wave);
}

static int fold(int v) { return v & 0x2000 ? (v | ~0x1fff) : v & 0x1fff; }

// (ends: at which sample each one did)
static void partialRun(M* m, const R* r, unsigned n, int16_t* left, int16_t* right, unsigned count, uint8_t* ends) {
	P* const p = &m->partials[n];
	for (unsigned k = 0; k < count; k++) {
		ends[n] = (uint8_t) k;
		if (p->pair != NONE) {
			ends[p->pair] = (uint8_t) k;
		}
		if (!p->playing || !p->wave.active) {
			partialStop(m, n);
			return;
		}
		partialMove(m, r, p);
		int v;
		if (hasRingSlave(p)) {
			P* const q = &m->partials[p->pair];
			partialMove(m, r, q);
			if (!q->playing || !q->wave.active) {
				// (Its last sample isn't heard, unless it is a note's end alone)
				bool const alone = p->mix == 2;
				partialStop(m, p->pair);
				if (alone) {
					partialStop(m, n);
					return;
				}
			}
			int const master = waveOut(r, &p->wave), slave = !q->wave.active ? 0 : q->wave.pcm != NO_PCM ? linear(r, q->wave.logs[0], q->wave.minus[0]) : waveOut(r, &q->wave);
			int const ring = (int16_t) down(fold(master) * fold(slave), 13);
			v = (int16_t) (p->mix == 1 ? master + ring : ring);
		} else {
			v = waveOut(r, &p->wave);
		}
		left[k] = clip(left[k] + down(v * p->left, 13));
		right[k] = clip(right[k] + down(v * p->right, 13));
	}
}

static void streams(M* m, const R* r, struct Mt32Streams* s, unsigned from, unsigned count) {
	int16_t some[4][MT32_BLOCK];
	uint8_t ends[MT32_PARTIALS];
	unsigned const idle = m->idleCount;
	for (unsigned n = 0; n < 4; n++) {
		memset(some[n], 0, count * sizeof(int16_t));
	}
	for (unsigned n = 0; n < MT32_PARTIALS; n++) {
		if (m->partials[n].owner != NONE && !ringSlave(&m->partials[n])) {
			unsigned const to = m->partials[n].echo ? 2 : 0;
			partialRun(m, r, n, some[to], some[to + 1], count, ends);
		}
	}
	// (They become idle in the order they end, which is the one they are used again in)
	for (unsigned n = idle + 1; n < m->idleCount; n++) {
		uint8_t const which = m->idle[n];
		unsigned at = n;
		for (; at > idle && ends[m->idle[at - 1]] > ends[which]; at--) {
			m->idle[at] = m->idle[at - 1];
		}
		m->idle[at] = which;
	}
	for (unsigned n = 0; n < count; n++) {
		s->dry[0][from + n] = clip(some[0][n] * 2);
		s->dry[1][from + n] = clip(some[1][n] * 2);
		s->send[0][from + n] = clip(some[2][n] * 2);
		s->send[1][from + n] = clip(some[3][n] * 2);
	}
}

void mt32Streams(M* m, const R* r, struct Mt32Streams* s, unsigned count) {
	for (unsigned n = 0; n < count;) {
		// (A sample at a time while there are messages, or a note that is cut off for one)
		unsigned const some = m->aborting != NONE || take(m, r) ? 1 : count - n;
		streams(m, r, s, n, some);
		echo(m, r, s, n, some);
		n += some;
	}
}

// The converter's steps and the filter after it, from 32,000 samples a second to 48,000: three phases, every other one taken
static float const taps[2][49] = {
	{ 0.003917452f, 0.030693861f, 0.116424199f, 0.275101674f, 0.43217361f, 0.431247894f, 0.183255659f,
		-0.174955671f, -0.354240244f, -0.212401714f, 0.072259178f, 0.204655344f, 0.108336211f, -0.039099027f,
		-0.075138174f, -0.026261906f, 0.00582663f, 0.003052193f, 0.00613657f, 0.017017951f, 0.008732535f,
		-0.011027427f, -0.012933664f, 0.001158097f, 0.006765958f, 0.00046778f, -0.002191106f, 0.001561017f,
		0.001842871f, -0.001996876f, -0.002315836f, 0.000980965f, 0.001817454f, -0.000243272f, -0.000972848f,
		0.000149941f, 0.000498886f, -0.000204436f, -0.000347415f, 0.000142386f, 0.000249137f, -4.32946E-05f,
		-0.000131231f, 3.88575E-07f, 4.48813E-05f, -1.31906E-06f, -1.03499E-05f, 7.71971E-06f, 2.86721E-06f },
	{ 0.003429281f, 0.025929869f, 0.096587777f, 0.228884848f, 0.372413431f, 0.412386503f, 0.263980018f,
		-0.014504962f, -0.237394528f, -0.257043496f, -0.103436603f, 0.063996095f, 0.124562333f, 0.083703206f,
		0.013921662f, -0.033475018f, -0.046239712f, -0.029310921f, 0.00126585f, 0.021060961f, 0.017925605f,
		0.003559874f, -0.005105248f, -0.005647917f, -0.004157918f, -0.002065664f, 0.00158747f, 0.003762585f,
		0.001867137f, -0.001090028f, -0.001433979f, -0.00022367f, 4.34308E-05f, -0.000247827f, 0.000157087f,
		0.000605823f, 0.000197317f, -0.000370511f, -0.000261202f, 9.96069E-05f, 9.85073E-05f, -5.28754E-05f,
		-1.00912E-05f, 7.69943E-05f, 2.03162E-05f, -5.67967E-05f, -3.30637E-05f, 1.61958E-05f, 1.73041E-05f },
};

void mt32Render(M* m, const R* r, int32_t* out, unsigned count) {
	int const wet = r->old ? 256 : 174;   // (Munt starts an old one with the new one's 174, before it knows which it is)
	while (count) {
		// (Two in for three out)
		unsigned const some = count < MT32_BLOCK ? count : MT32_BLOCK;
		unsigned in = 0, phase = m->linePhase;
		for (unsigned n = 0; n < some; n++) {
			in += phase < 2;
			phase = (phase + 2) % 3;
		}
		struct Mt32Streams s;
		if (in) {
			mt32Streams(m, r, &s, in);
		}
		for (unsigned n = 0, k = 0; n < some; n++) {
			bool const next = m->linePhase < 2;
			for (unsigned side = 0; side < 2; side++) {
				float* const line = m->lines[side];
				float sum = m->linePhase ? 0 : taps[r->old][48] * line[m->lineAt];
				if (next) {
					line[m->lineAt] = (float) down((s.dry[side][k] + s.send[side][k]) * 256 + s.wet[side][k] * wet, 8);
				}
				for (unsigned t = 0; t < MT32_LINE; t++) {
					sum += taps[r->old][m->linePhase + t * 3] * line[(m->lineAt + t) % MT32_LINE];
				}
				out[side] += clip((int32_t) (3 * sum));
			}
			out += 2;
			k += next;
			m->linePhase += 2;
			if (m->linePhase >= 3) {
				m->linePhase -= 3;
				m->lineAt = (m->lineAt - 1) % MT32_LINE;
			}
		}
		count -= some;
	}
}

// --- Its state

void mt32Power(M* m, const R* r) {
	memset(m, 0, sizeof(*m));
	for (unsigned n = 0; n < MT32_PARTIALS; n++) {
		P* const p = &m->partials[n];
		p->owner = p->pair = p->drum = NONE;
		p->wave.pcm = NO_PCM;
		p->random = n * 0x9e3779b9u;
		m->idle[n] = (uint8_t) (MT32_PARTIALS - 1 - n);
		m->polys[n] = (struct Mt32Poly) { NONE, 0, 0, 0, 0, INACTIVE, { NONE, NONE, NONE, NONE }, NONE, 0 };
	}
	for (unsigned n = 0; n < MT32_PARTS; n++) {
		m->parts[n].first = m->parts[n].last = NONE;
	}
	m->idleCount = MT32_PARTIALS;
	m->aborting = m->echoMode = NONE;
	begin(m, r);
}

static bool rampSound(const struct Mt32Ramp* p) { return p->now <= RAMP_MOST && p->target <= RAMP_MOST && p->countdown <= 7; }

static bool sound(const M* m, const R* r) {
	uint32_t seen = 0, polys = 0;
	unsigned idle = 0;
	for (unsigned n = 0; n < MT32_PARTIALS; n++) {
		P const* const p = &m->partials[n];
		idle += p->owner == NONE;
		if (p->owner == NONE) {
			continue;
		}
		struct Mt32Wave const* const w = &p->wave;
		if (p->owner > RHYTHM || p->poly >= MT32_PARTIALS || p->tone >= 264 || p->slice > 3 || p->mix > 2 || p->position > 1 ||
				(p->drum != NONE && p->drum >= 85) || !rampSound(&p->amp) || !rampSound(&p->cutoff) || p->counter < 0 || p->counter > 11 ||
				p->increment < 0 || p->increment > 1000 || p->cutoffMultiple > 255 || p->pitchPhase > 6 || p->ampPhase > AMP_DEAD ||
				p->cutoffPhase < 1 || p->cutoffPhase > CUTOFF_DONE || p->basePitch > 65535 || p->pitchTarget < -65536 || p->pitchTarget > 65536 ||
				p->pitchNow < -(1 << 29) || p->pitchNow > 1 << 29 || p->left < -8192 || p->left > 8192 || p->right < -8192 || p->right > 8192 ||
				p->biasDown < 0 || p->biasDown > 255 || p->velocityDown < -255 || p->velocityDown > 255 || w->minus[0] > 1 || w->minus[1] > 1 ||
				p->keyDown < -127 || p->keyDown > 127 || p->cutoffKeyDown < -127 || p->cutoffKeyDown > 127 || w->between > 127 || (w->pcm != NO_PCM ? w->pcm >= r->waveCount || w->step >= 0x800 << 8 || (w->active && w->at >= r->waves[w->pcm].length << 8) : w->part > 5 || w->sinePart > 3)) {
			return false;
		}
		if (p->pair != NONE) {
			P const* const q = &m->partials[p->pair & 31];
			if (p->pair >= MT32_PARTIALS || p->pair == n || q->owner == NONE || q->pair != n || q->poly != p->poly || q->mix != p->mix || q->position == p->position) {
				return false;
			}
		}
	}
	if (m->idleCount != idle) {
		return false;
	}
	for (unsigned n = 0; n < idle; n++) {
		if (m->idle[n] >= MT32_PARTIALS || m->partials[m->idle[n]].owner != NONE || seen >> m->idle[n] & 1) {
			return false;
		}
		seen |= 1u << m->idle[n];
	}
	for (unsigned part = 0; part < MT32_PARTS; part++) {
		unsigned count = 0;
		uint8_t last = NONE;
		for (uint8_t n = m->parts[part].first; n != NONE; last = n, n = m->polys[n].next) {
			if (n >= MT32_PARTIALS || polys >> n & 1) {
				return false;
			}
			struct Mt32Poly const* const y = &m->polys[n];
			polys |= 1u << n;
			unsigned here = 0;
			for (unsigned k = 0; k < 4; k++) {
				uint8_t const p = y->partials[k];
				if (p != NONE) {
					if (p >= MT32_PARTIALS || m->partials[p].owner != part || m->partials[p].poly != n || seen >> p & 1) {
						return false;
					}
					seen |= 1u << p;
					here++;
				}
			}
			if (y->part != part || y->key > 127 || y->velocity > 127 || y->state > RELEASING || !here || y->count != here) {
				return false;
			}
			count += here;
		}
		if (m->parts[part].last != last || m->parts[part].count != count || m->parts[part].expression > 100 || m->parts[part].modulation > 127 ||
				m->parts[part].bend < -65536 || m->parts[part].bend > 65536 || m->parts[part].bendRange > 24 * 683) {
			return false;
		}
	}
	for (unsigned n = 0; n < MT32_PARTIALS; n++) {
		if (!(polys >> n & 1) && m->polys[n].part != NONE) {
			return false;
		}
	}
	return seen == 0xffffffff && (m->aborting == NONE || (m->aborting < MT32_PARTIALS && polys >> m->aborting & 1));
}

static void limit(uint8_t* p, unsigned count, const uint8_t* limits, unsigned each) {
	for (unsigned n = 0; n < count; n++) {
		uint8_t const v = limits ? limits[n % each] : most(n % each);
		p[n] = least(p[n], v);
	}
}

void mt32Loaded(M* m, const R* r) {
	struct Mt32Memory* const e = &m->memory;
	limit((uint8_t*) e->parts, sizeof(e->parts), partMost, 16);
	limit((uint8_t*) e->drums, sizeof(e->drums), drumMost, 4);
	limit((uint8_t*) e->tones, sizeof(e->tones), NULL, 246);
	limit((uint8_t*) e->patches, sizeof(e->patches), partMost, 8);
	limit((uint8_t*) e->own, sizeof(e->own), NULL, 256);
	limit((uint8_t*) &e->system, sizeof(e->system), systemMost, 23);
	bool good = sound(m, r) && m->tune >= -171 && m->tune <= 171 && m->abortingAt < 9 && m->waiting <= 1 && m->queueAt < MT32_QUEUE &&
		m->queueCount <= MT32_QUEUE && m->systemCount <= MT32_SYSTEM + 1 && m->have < 2 && (!m->status || (m->status >= 0x80 && m->status < 0xf0)) &&
		m->bytes[0] < 128 && m->bytes[1] < 128 && (!m->waiting || m->status) && m->lineAt < MT32_LINE && m->linePhase < 3;
	for (unsigned n = 0; good && n < 16 * 9; n++) {
		good = m->channels[n / 9][n % 9] == NONE || m->channels[n / 9][n % 9] < MT32_PARTS;
	}
	for (unsigned n = 0; good && n < 2 * MT32_LINE; n++) {
		float const v = m->lines[n / MT32_LINE][n % MT32_LINE];
		good = v >= -1e6f && v <= 1e6f;
	}
	uint8_t const mode = !e->system.echoTime && !e->system.echoLevel ? NONE : e->system.echoMode;
	good = good && m->echoMode == mode;
	for (unsigned n = 0; good && mode != NONE && n < 7; n++) {
		good = m->echoAt[n] < (mode == TAP ? n ? 1 : TAP_SIZE : rooms[r->old][mode].sizes[n]);
	}
	if (!good) {
		mt32Power(m, r);
	} else {
		echoSet(m, r);
	}
}
