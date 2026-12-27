/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
// Written from what is generally known of the SoundFont 2 format, General MIDI and Roland's GS. Of the format there are its generators
// and the modulators it has by itself; not the modulators a file brings, nor the chorus. The echo is one of our own.

#include "gm.h"

#include <math.h>
#include <string.h>

enum Part { PHDR, PBAG, PMOD, PGEN, INST, IBAG, IMOD, IGEN, SHDR };
static uint8_t const sizes[9] = { 38, 4, 10, 4, 22, 4, 10, 4, 46 };
static char const* const names[9] = { "phdr", "pbag", "pmod", "pgen", "inst", "ibag", "imod", "igen", "shdr" };

enum Generator {
	START, END, LOOP_START, LOOP_END, START_COARSE, WAVE_PITCH, VIBRATO_PITCH, ENV_PITCH, CUTOFF, RESONANCE, WAVE_CUTOFF, ENV_CUTOFF,
	END_COARSE, WAVE_VOLUME, ECHO = 16, PAN, WAVE_DELAY = 21, WAVE_RATE, VIBRATO_DELAY, VIBRATO_RATE,
	ENV_DELAY, ENV_ATTACK, ENV_HOLD, ENV_DECAY, ENV_SUSTAIN, ENV_RELEASE, ENV_KEY_HOLD, ENV_KEY_DECAY,
	VOL_DELAY, VOL_ATTACK, VOL_HOLD, VOL_DECAY, VOL_SUSTAIN, VOL_RELEASE, VOL_KEY_HOLD, VOL_KEY_DECAY,
	INSTRUMENT = 41, KEYS = 43, VELOCITIES, LOOP_START_COARSE, KEY, VELOCITY, DOWN, LOOP_END_COARSE = 50, COARSE, FINE, SAMPLE, MODES,
	SCALE = 56, GROUP, ROOT, GENERATORS = 61,
};
enum Stage { DELAY, ATTACK, HOLD, DECAY, SUSTAIN, RELEASE, OVER };
enum { DOWN_MOST = 96 };
static float const blockTime = (float) GM_BLOCK / GM_RATE;

static unsigned word(const uint8_t* p) { return p[0] | (unsigned) p[1] << 8; }
static uint32_t longWord(const uint8_t* p) { return word(p) | (uint32_t) word(p + 2) << 16; }
static float within(float v, float low, float high) { return v >= low ? v <= high ? v : high : low; }   // (what is no number is low)
static const uint8_t* entry(const struct GmFont* f, enum Part part, uint32_t n) { return f->part[part] + (size_t) n * sizes[part]; }

// --- The file

// The numbers of the first entries in the next list never go down, and end within it
static bool ordered(const struct GmFont* f, enum Part from, unsigned at, enum Part to) {
	unsigned last = 0;
	for (uint32_t n = 0; n <= f->count[from]; n++) {
		unsigned const now = word(entry(f, from, n) + at);
		if (now < last || now > f->count[to]) {
			return false;
		}
		last = now;
	}
	return true;
}

static void lists(struct GmFont* f, const uint8_t* p, size_t size) {
	while (size >= 8) {
		size_t const length = longWord(p + 4);
		if (length > size - 8) {
			return;
		}
		if (!memcmp(p, "LIST", 4) && length >= 4) {
			lists(f, p + 12, length - 4);
		} else if (!memcmp(p, "smpl", 4)) {
			f->samples = (const int16_t*) (const void*) (p + 8);
			f->sampleCount = (uint32_t) (length / 2);
		} else if (!memcmp(p, "INAM", 4)) {
			size_t const most = length < sizeof(f->name) - 1 ? length : sizeof(f->name) - 1;
			memcpy(f->name, p + 8, most);
			f->name[most] = 0;
		}
		for (unsigned n = 0; n < 9; n++) {
			if (!memcmp(p, names[n], 4) && length >= sizes[n]) {
				f->part[n] = p + 8;
				f->count[n] = (uint32_t) (length / sizes[n]) - 1;
			}
		}
		size_t const step = 8 + length + (length & 1);
		if (step >= size) {
			return;
		}
		p += step, size -= step;
	}
}

bool gmOpen(struct GmFont* f, const void* data, size_t size) {
	const uint8_t* const p = data;
	memset(f, 0, sizeof(*f));
	if (size < 12 || (uintptr_t) data & 1 || memcmp(p, "RIFF", 4) || memcmp(p + 8, "sfbk", 4)) {
		return false;
	}
	size_t const inside = longWord(p + 4);
	lists(f, p + 12, inside < 4 || inside - 4 > size - 12 ? size - 12 : inside - 4);
	f->data = p;
	for (unsigned n = 0; n < 9; n++) {
		if (!f->part[n]) {
			return false;
		}
	}
	return f->samples && f->count[PHDR] && ordered(f, PHDR, 24, PBAG) && ordered(f, PBAG, 0, PGEN) && ordered(f, INST, 20, IBAG) && ordered(f, IBAG, 0, IGEN);
}

// --- What a voice is made of

struct Sum { int32_t v[GENERATORS]; };

// A zone's generators over what is there; whether the note is in its ranges
static bool zone(const struct GmFont* f, enum Part bags, enum Part gens, uint32_t bag, int key, int velocity, struct Sum* s, int* link) {
	uint32_t const from = word(entry(f, bags, bag)), to = word(entry(f, bags, bag + 1));
	enum Generator const last = gens == PGEN ? INSTRUMENT : SAMPLE;
	bool in = true;
	*link = -1;
	for (uint32_t n = from; n < to; n++) {
		uint8_t const* const g = entry(f, gens, n);
		unsigned const what = word(g);
		if (what == KEYS) {
			in &= key >= g[2] && key <= g[3];
		} else if (what == VELOCITIES) {
			in &= velocity >= g[2] && velocity <= g[3];
		} else if (what == (unsigned) last) {
			*link = (int) word(g + 2);
		} else if (what < GENERATORS) {
			s->v[what] = (int16_t) word(g + 2);
		}
	}
	return in;
}

static float seconds(float timecents) { return timecents <= -12000 ? 0 : exp2f(within(timecents, -12000, 8000) / 1200); }
static int32_t blocks(float timecents) { return (int32_t) (seconds(timecents) / blockTime + 0.5f); }
static float each(float timecents) { float const s = seconds(timecents); return s <= blockTime ? 1 : blockTime / s; }
static float hertz(float cents) { return 8.176f * exp2f(within(cents, -16000, 14000) / 1200); }

static void envelope(struct GmEnvelope* e, const int32_t* v, int key) {
	memset(e, 0, sizeof(*e));
	e->delay = blocks((float) v[0]);
	e->attack = each((float) v[1]);
	e->hold = blocks((float) (v[2] + v[6] * (60 - key)));
	e->decay = each((float) (v[3] + v[7] * (60 - key)));
	e->sustain = (float) v[4];
	e->release = each((float) v[5]);
	e->stage = e->delay ? DELAY : ATTACK;
}

static float channelCents(const struct GmChannel* c) {
	return ((float) c->bend - 8192) / 8192 * ((float) c->range * 100 + c->rangeFine) + ((float) c->fine - 8192) / 81.92f + ((float) c->coarse - 64) * 100;
}

// 40 dB to a tenth: what the format has for velocities, volumes and expressions
static float curve(unsigned value) { return value ? -40 * log10f((float) value / 127) : DOWN_MOST; }

static void advance(struct GmEnvelope* e, bool volume) {
	switch (e->stage) {
	case DELAY:
		if (--e->delay <= 0) {
			e->stage = ATTACK;
		}
		break;
	case ATTACK:
		e->level += e->attack;
		if (e->level >= 1) {
			e->level = 1;
			e->stage = e->hold > 0 ? HOLD : DECAY;
		}
		break;
	case HOLD:
		if (--e->hold <= 0) {
			e->stage = DECAY;
		}
		break;
	case DECAY:
		e->level -= e->decay;
		if (e->level <= e->sustain) {
			e->level = e->sustain;
			e->stage = e->level > 0 || !volume ? SUSTAIN : OVER;
		}
		break;
	case RELEASE:
		e->level -= e->release;
		if (e->level <= 0) {
			e->level = 0;
			e->stage = OVER;
		}
		break;
	default: break;
	}
}

// From the attack's straight line to the others', which are in dB
static void letGo(struct GmEnvelope* e, bool volume) {
	if (e->stage == DELAY) {
		e->stage = OVER;
	} else if (e->stage != OVER) {
		if (e->stage == ATTACK && volume) {
			e->level = e->level > 0 ? within(1 + 20 * log10f(e->level) / DOWN_MOST, 0, 1) : 0;
		}
		e->stage = RELEASE;
	}
}

static float waveNow(struct GmWave* w) {
	if (w->delay > 0) {
		w->delay--;
		return 0;
	}
	w->at += w->by;
	w->at -= floorf(w->at);
	float const at = w->at + 0.25f - floorf(w->at + 0.25f);
	return at < 0.5f ? 4 * at - 1 : 3 - 4 * at;
}

// What a voice does in the samples to come, a block at most
static void control(struct Gm* g, struct GmVoice* v, unsigned samples) {
	struct GmChannel const* const c = &g->channels[v->channel];
	advance(&v->volume, true);
	advance(&v->other, false);
	if (v->volume.stage == OVER) {
		v->released = 1;
	}
	float const wave = waveNow(&v->wave), second = waveNow(&v->second), sweep = v->other.level;
	float const wheel = 50.f / 127 * (float) (c->wheel + c->pressure);
	float const cents = v->cents + channelCents(c) + wave * v->bend + second * (v->vibrato + wheel) + sweep * v->sweep;
	double const step = exp2((double) within(cents, -12000, 9600) / 1200);
	v->whole = (uint32_t) step;
	v->step = (uint32_t) ((step - v->whole) * 4294967296.0);
	float level = v->volume.stage == DELAY || v->volume.stage == OVER ? 0 : v->volume.stage == ATTACK ? v->volume.level : exp2f((v->volume.level - 1) * DOWN_MOST / 6.0206f);
	level *= g->master * exp2f(-(v->down + curve(c->volume) + curve(c->expression) + wave * v->tremolo) / 6.0206f);
	float const pan = within(v->pan + ((float) c->pan - 64) / 63, -1, 1), angle = (pan + 1) * 0.78539816f;
	float const want[3] = { level * cosf(angle), level * sinf(angle), level * within(v->echo + (float) c->echo / 127 * 0.4f, 0, 1) };
	for (unsigned n = 0; n < 3; n++) {
		v->fade[n] = (want[n] - v->gain[n]) / (float) samples;
	}
	float const cutoff = v->cutoff + wave * v->cutoffWave + sweep * v->cutoffSweep;
	v->filtered = cutoff < 13500 || v->resonance > 0;
	if (v->filtered) {
		float const w = 6.2831853f * within(hertz(within(cutoff, 1500, 13500)), 20, GM_RATE * 0.45f) / GM_RATE;
		float const alpha = sinf(w) / (2 * exp2f((v->resonance - 3.01f) / 6.0206f)), a0 = 1 + alpha;
		v->b0 = (1 - cosf(w)) / 2 / a0 * exp2f(-v->resonance / 2 / 6.0206f);
		v->a1 = -2 * cosf(w) / a0;
		v->a2 = (1 - alpha) / a0;
	}
}

static struct GmVoice* freeVoice(struct Gm* g) {
	struct GmVoice* best = &g->voices[0];
	float least = 1e30f;
	for (struct GmVoice* v = g->voices; v < g->voices + GM_VOICES; v++) {
		if (!v->on) {
			return v;
		}
		// (The quietest of those let go, or else the oldest)
		float const worth = v->volume.stage == RELEASE ? v->gain[0] + v->gain[1] - 100 : v->channel == 9 ? 1e20f : (float) (v->age - g->age + 0x80000000u);
		if (worth < least) {
			least = worth;
			best = v;
		}
	}
	return best;
}

static void start(struct Gm* g, const struct GmFont* f, unsigned channel, int key, int velocity, const struct Sum* s, unsigned sample) {
	uint8_t const* const h = entry(f, SHDR, sample);
	int64_t const from = (int64_t) longWord(h + 20) + s->v[START] + 32768 * s->v[START_COARSE];
	int64_t const to = (int64_t) longWord(h + 24) + s->v[END] + 32768 * s->v[END_COARSE];
	int64_t loop = (int64_t) longWord(h + 28) + s->v[LOOP_START] + 32768 * s->v[LOOP_START_COARSE];
	int64_t loopEnd = (int64_t) longWord(h + 32) + s->v[LOOP_END] + 32768 * s->v[LOOP_END_COARSE];
	uint32_t const rate = longWord(h + 36);
	if (from < 0 || to > f->sampleCount || from + 4 > to || !rate || word(h + 44) & 0x8000) {
		return;
	}
	bool const looped = loop >= from && loopEnd <= to && loopEnd > loop + 1;
	if (s->v[GROUP]) {
		for (struct GmVoice* v = g->voices; v < g->voices + GM_VOICES; v++) {
			if (v->on && v->channel == channel && v->group == (uint8_t) s->v[GROUP] && v->age != g->age) {
				letGo(&v->volume, true);
				v->volume.release = 0.2f;
				v->released = 1;
			}
		}
	}
	struct GmVoice* const v = freeVoice(g);
	memset(v, 0, sizeof(*v));
	v->on = 1;
	v->channel = (uint8_t) channel;
	v->key = (uint8_t) key;
	v->group = (uint8_t) s->v[GROUP];
	v->age = g->age;
	v->at = (uint32_t) from;
	v->end = (uint32_t) to;
	v->loops = looped ? s->v[MODES] & 1 ? s->v[MODES] & 3 : 0 : 0;
	v->loop = looped ? (uint32_t) loop : (uint32_t) from;
	v->loopEnd = looped ? (uint32_t) loopEnd : (uint32_t) to;
	int const played = s->v[KEY] >= 0 ? s->v[KEY] & 127 : key, hit = s->v[VELOCITY] > 0 ? s->v[VELOCITY] & 127 : velocity;
	int const root = s->v[ROOT] >= 0 ? s->v[ROOT] : h[40] < 128 ? h[40] : 60;
	v->cents = (float) ((played - root) * s->v[SCALE] + s->v[COARSE] * 100 + s->v[FINE] + (int8_t) h[41]) + 1200 * log2f((float) rate / GM_RATE);
	// (The cards this is from take two fifths of what the file says)
	v->down = within((float) s->v[DOWN] * 0.04f, 0, 144) + curve((unsigned) hit);
	v->pan = within((float) s->v[PAN] / 500, -1, 1);
	v->cutoff = (float) s->v[CUTOFF];
	v->resonance = within((float) s->v[RESONANCE] / 10, 0, 96);
	v->bend = (float) s->v[WAVE_PITCH];
	v->vibrato = (float) s->v[VIBRATO_PITCH];
	v->sweep = (float) s->v[ENV_PITCH];
	v->cutoffWave = (float) s->v[WAVE_CUTOFF];
	v->cutoffSweep = (float) s->v[ENV_CUTOFF];
	v->tremolo = (float) s->v[WAVE_VOLUME] / 10;
	v->echo = within((float) s->v[ECHO] / 1000, 0, 1);
	envelope(&v->volume, &s->v[VOL_DELAY], played);
	envelope(&v->other, &s->v[ENV_DELAY], played);
	v->volume.sustain = within(1 - v->volume.sustain / 10 / DOWN_MOST, 0, 1);
	v->other.sustain = within(1 - v->other.sustain / 1000, 0, 1);
	v->wave = (struct GmWave) { 0, hertz((float) s->v[WAVE_RATE]) * blockTime, blocks((float) s->v[WAVE_DELAY]) };
	v->second = (struct GmWave) { 0, hertz((float) s->v[VIBRATO_RATE]) * blockTime, blocks((float) s->v[VIBRATO_DELAY]) };
	control(g, v, GM_BLOCK - g->into);
}

static int findPreset(const struct GmFont* f, unsigned bank, unsigned program) {
	for (uint32_t n = 0; n < f->count[PHDR]; n++) {
		if (word(entry(f, PHDR, n) + 20) == program && word(entry(f, PHDR, n) + 22) == bank) {
			return (int) n;
		}
	}
	return -1;
}

static void noteOff(struct Gm* g, unsigned channel, int key) {
	for (struct GmVoice* v = g->voices; v < g->voices + GM_VOICES; v++) {
		if (v->on && v->channel == channel && v->key == key && !v->released && !v->held) {
			if (g->channels[channel].pedal) {
				v->held = 1;
				continue;
			}
			v->released = 1;
			letGo(&v->volume, true);
			letGo(&v->other, false);
		}
	}
}

static void noteOn(struct Gm* g, const struct GmFont* f, unsigned channel, int key, int velocity) {
	struct GmChannel const* const c = &g->channels[channel];
	int preset = findPreset(f, c->drums ? 128 : c->bank, c->program);
	if (preset < 0) {
		preset = findPreset(f, c->drums ? 128 : 0, c->drums ? 0 : c->program);
	}
	if (preset < 0) {
		return;
	}
	noteOff(g, channel, key);
	g->age++;
	struct Sum common, defaults = { .v = { [CUTOFF] = 13500, [WAVE_DELAY] = -12000, [VIBRATO_DELAY] = -12000, [ENV_DELAY] = -12000, [ENV_ATTACK] = -12000,
		[ENV_HOLD] = -12000, [ENV_DECAY] = -12000, [ENV_RELEASE] = -12000, [VOL_DELAY] = -12000, [VOL_ATTACK] = -12000, [VOL_HOLD] = -12000,
		[VOL_DECAY] = -12000, [VOL_RELEASE] = -12000, [KEY] = -1, [VELOCITY] = -1, [SCALE] = 100, [ROOT] = -1 } };
	memset(&common, 0, sizeof(common));
	uint32_t const from = word(entry(f, PHDR, (uint32_t) preset) + 24), to = word(entry(f, PHDR, (uint32_t) preset + 1) + 24);
	for (uint32_t bag = from; bag < to; bag++) {
		struct Sum over = common;
		int instrument, sample;
		bool const in = zone(f, PBAG, PGEN, bag, key, velocity, &over, &instrument);
		if (instrument < 0) {
			common = bag == from ? over : common;
			continue;
		}
		if (!in || instrument >= (int) f->count[INST]) {
			continue;
		}
		struct Sum all = defaults;
		uint32_t const first = word(entry(f, INST, (uint32_t) instrument) + 20), last = word(entry(f, INST, (uint32_t) instrument + 1) + 20);
		for (uint32_t n = first; n < last; n++) {
			struct Sum s = all;
			bool const inside = zone(f, IBAG, IGEN, n, key, velocity, &s, &sample);
			if (sample < 0) {
				all = n == first ? s : all;
				continue;
			}
			if (!inside || sample >= (int) f->count[SHDR]) {
				continue;
			}
			// (A preset's are added, but for those that only an instrument can have)
			for (unsigned k = 0; k < GENERATORS; k++) {
				bool const own = k <= START_COARSE || k == END_COARSE || (k >= LOOP_START_COARSE && k <= VELOCITY) || k == LOOP_END_COARSE || (k >= SAMPLE && k != SCALE);
				s.v[k] += own ? 0 : over.v[k];
			}
			start(g, f, channel, key, velocity, &s, (unsigned) sample);
		}
	}
}

// --- The messages

static void channelPower(struct GmChannel* c, bool drums) {
	*c = (struct GmChannel) { .volume = 100, .expression = 127, .pan = 64, .echo = 40, .drums = drums, .rpn = { 127, 127 }, .bend = 8192, .range = 2, .fine = 8192, .coarse = 64 };
}

static void allOff(struct Gm* g, unsigned channel, bool now) {
	for (struct GmVoice* v = g->voices; v < g->voices + GM_VOICES; v++) {
		if (v->on && v->channel == channel && (now || !v->released)) {
			v->released = 1;
			letGo(&v->volume, true);
			letGo(&v->other, false);
			v->volume.release = now ? 0.2f : v->volume.release;
		}
	}
}

static void fresh(struct Gm* g) {
	for (unsigned n = 0; n < GM_CHANNELS; n++) {
		allOff(g, n, true);
		channelPower(&g->channels[n], n == 9);
	}
	g->master = 1;
}

static void controller(struct Gm* g, unsigned channel, uint8_t which, uint8_t value) {
	struct GmChannel* const c = &g->channels[channel];
	switch (which) {
	case 0: c->bank = value; break;
	case 1: c->wheel = value; break;
	case 6: case 38:
		if (c->rpn[0] == 0 && c->rpn[1] == 0) {
			*(which == 6 ? &c->range : &c->rangeFine) = value;
		} else if (c->rpn[0] == 0 && c->rpn[1] == 1) {
			c->fine = (uint16_t) (which == 6 ? value << 7 | (c->fine & 127) : (c->fine & 0x3f80) | value);
		} else if (c->rpn[0] == 0 && c->rpn[1] == 2 && which == 6) {
			c->coarse = value;
		}
		break;
	case 7: c->volume = value; break;
	case 10: c->pan = value; break;
	case 11: c->expression = value; break;
	case 64:
		c->pedal = value >= 64;
		for (struct GmVoice* v = g->voices; !c->pedal && v < g->voices + GM_VOICES; v++) {
			if (v->on && v->channel == channel && v->held) {
				v->held = 0;
				v->released = 1;
				letGo(&v->volume, true);
				letGo(&v->other, false);
			}
		}
		break;
	case 91: c->echo = value; break;
	case 98: case 99: c->rpn[0] = c->rpn[1] = 127; break;   // (others' own numbers aren't known here)
	case 100: c->rpn[1] = value; break;
	case 101: c->rpn[0] = value; break;
	case 120: allOff(g, channel, true); break;
	case 121:
		c->wheel = c->pressure = 0;
		c->expression = 127;
		c->bend = 8192;
		c->rpn[0] = c->rpn[1] = 127;
		controller(g, channel, 64, 0);
		break;
	case 123: case 124: case 125: case 126: case 127: allOff(g, channel, false); break;
	default: break;
	}
}

static void systemMessage(struct Gm* g) {
	uint8_t const* const s = g->system;
	if (g->systemCount == 4 && s[0] == 0x7e && s[2] == 9) {
		fresh(g);
	} else if (g->systemCount == 6 && s[0] == 0x7f && s[2] == 4 && s[3] == 1) {
		g->master = powf((float) s[5] / 127, 2);
	} else if (g->systemCount == 9 && s[0] == 0x41 && s[2] == 0x42 && s[3] == 0x12 && s[4] == 0x40) {
		// (Roland's GS: its reset, the volume, and which channels are drums)
		if (s[5] == 0 && s[6] == 0x7f) {
			fresh(g);
		} else if (s[5] == 0 && s[6] == 4) {
			g->master = powf((float) s[7] / 127, 2);
		} else if ((s[5] & 0xf0) == 0x10 && s[6] == 0x15) {
			unsigned const part = s[5] & 15;
			g->channels[part == 0 ? 9 : part <= 9 ? part - 1 : part].drums = s[7] != 0;
		}
	}
}

void gmByte(struct Gm* g, const struct GmFont* f, uint8_t data) {
	if (data >= 0xf8) {
		return;
	}
	if (data & 0x80) {
		if (g->inSystem && data == 0xf7 && g->systemCount <= sizeof(g->system)) {
			systemMessage(g);
		}
		g->inSystem = data == 0xf0;
		g->systemCount = 0;
		g->status = data < 0xf0 ? data : 0;
		g->have = 0;
		return;
	}
	if (g->inSystem) {
		if (g->systemCount < sizeof(g->system)) {
			g->system[g->systemCount] = data;
		}
		g->systemCount += g->systemCount <= sizeof(g->system);
		return;
	}
	if (!g->status) {
		return;
	}
	g->bytes[g->have++] = data;
	uint8_t const kind = g->status >> 4, channel = g->status & 15;
	if (g->have < (kind == 0xc || kind == 0xd ? 1 : 2)) {
		return;
	}
	g->have = 0;
	uint8_t const one = g->bytes[0], two = g->bytes[1];
	switch (kind) {
	case 0x8: noteOff(g, channel, one); break;
	case 0x9:
		if (two) {
			noteOn(g, f, channel, one, two);
		} else {
			noteOff(g, channel, one);
		}
		break;
	case 0xb: controller(g, channel, one, two); break;
	case 0xc: g->channels[channel].program = one; break;
	case 0xd: g->channels[channel].pressure = one; break;
	case 0xe: g->channels[channel].bend = (uint16_t) (two << 7 | one); break;
	default: break;
	}
}

// --- What comes out

// The samples of a voice, with a curve through four of them
static void play(const struct GmFont* f, struct GmVoice* v, float (*out)[3], unsigned count) {
	int16_t const* const s = f->samples;
	bool const loops = v->loops == 1 || (v->loops == 3 && !v->released);
	uint32_t const end = loops ? v->loopEnd : v->end, back = v->loopEnd - v->loop;
	for (unsigned n = 0; n < count; n++) {
		if (v->at >= end) {
			if (!loops) {
				v->on = 0;
				return;
			}
			v->at = v->loop + (v->at - v->loop) % back;
		}
		float x[4];
		for (unsigned k = 0; k < 4; k++) {
			uint32_t at = v->at + k;
			at = at ? at - 1 : 0;
			if (at >= end) {
				at = loops ? v->loop + (at - end) % back : end - 1;
			}
			x[k] = s[at];
		}
		float const t = (float) v->part * (1 / 4294967296.f), c1 = (x[2] - x[0]) * 0.5f;
		float const c2 = x[0] - 2.5f * x[1] + 2 * x[2] - 0.5f * x[3], c3 = (x[3] - x[0]) * 0.5f + 1.5f * (x[1] - x[2]);
		float y = ((c3 * t + c2) * t + c1) * t + x[1];
		if (v->filtered) {
			float const in = y * v->b0;
			y = in + v->z1;
			v->z1 = 2 * in - v->a1 * y + v->z2;
			v->z2 = in - v->a2 * y;
		}
		for (unsigned k = 0; k < 3; k++) {
			out[n][k] += y * v->gain[k];
			v->gain[k] += v->fade[k];
		}
		uint32_t const was = v->part;
		v->part += v->step;
		v->at += v->whole + (v->part < was);
	}
}

// Four delays that come back duller each time, and one behind them for each side
static uint16_t const delays[6] = { 1423, 1559, 1693, 1811, 557, 631 };
static void echo(struct Gm* g, float in, float* left, float* right) {
	float sum = 0;
	unsigned from = 0;
	for (unsigned n = 0; n < 4; n++) {
		int16_t* const at = &g->echo[from + g->echoAt[n]];
		float const old = *at;
		g->echoLow[n] = old + (g->echoLow[n] - old) * 0.35f;
		*at = (int16_t) within(in * 0.25f + g->echoLow[n] * 0.8f, -32768, 32767);
		sum += n & 1 ? -old : old;
		from += delays[n];
	}
	float side[2];
	for (unsigned n = 0; n < 2; n++) {
		int16_t* const at = &g->echo[from + g->echoAt[4 + n]];
		float const old = *at, now = within(sum + old * 0.5f, -32768, 32767);
		*at = (int16_t) now;
		side[n] = old - now * 0.5f;
		from += delays[4 + n];
	}
	for (unsigned n = 0; n < 6; n++) {
		g->echoAt[n] = g->echoAt[n] + 1 < delays[n] ? (uint16_t) (g->echoAt[n] + 1) : 0;
	}
	*left += side[0];
	*right += side[1];
}
_Static_assert(1423 + 1559 + 1693 + 1811 + 557 + 631 <= GM_ECHO, "the delays fit");

void gmRender(struct Gm* g, const struct GmFont* f, int32_t* out, unsigned count) {
	while (count) {
		if (g->into == GM_BLOCK) {
			g->into = 0;
			for (struct GmVoice* v = g->voices; v < g->voices + GM_VOICES; v++) {
				if (v->on && v->volume.stage == OVER) {
					v->on = 0;
				} else if (v->on) {
					control(g, v, GM_BLOCK);
				}
			}
		}
		float all[GM_BLOCK][3];
		unsigned const some = count < GM_BLOCK - g->into ? count : GM_BLOCK - g->into;
		memset(all, 0, some * sizeof(*all));
		for (struct GmVoice* v = g->voices; v < g->voices + GM_VOICES; v++) {
			if (v->on) {
				play(f, v, all, some);
			}
		}
		for (unsigned n = 0; n < some; n++) {
			echo(g, all[n][2], &all[n][0], &all[n][1]);
			*out++ += (int32_t) within(all[n][0], -1e6f, 1e6f);
			*out++ += (int32_t) within(all[n][1], -1e6f, 1e6f);
		}
		g->into += some;
		count -= some;
	}
}

// --- Its state

void gmPower(struct Gm* g) {
	memset(g, 0, sizeof(*g));
	fresh(g);
}

static void fix(float* v, float low, float high) { *v = within(*v, low, high); }

void gmLoaded(struct Gm* g, const struct GmFont* f) {
	for (struct GmVoice* v = g->voices; v < g->voices + GM_VOICES; v++) {
		if (v->on != 1 || v->channel >= GM_CHANNELS || v->at > v->end || v->end > f->sampleCount || v->end < 4 || v->loopEnd > v->end || v->loop + 1 >= v->loopEnd || v->loop >= v->loopEnd) {
			memset(v, 0, sizeof(*v));
			continue;
		}
		float* const plain[] = { &v->cents, &v->bend, &v->vibrato, &v->sweep, &v->cutoff, &v->cutoffWave, &v->cutoffSweep, &v->tremolo };
		for (unsigned n = 0; n < sizeof(plain) / sizeof(*plain); n++) {
			fix(plain[n], -200000, 200000);
		}
		fix(&v->down, 0, 300), fix(&v->pan, -1, 1), fix(&v->resonance, 0, 96), fix(&v->echo, 0, 1);
		for (unsigned n = 0; n < 3; n++) {
			fix(&v->gain[n], -2, 2), fix(&v->fade[n], -2, 2);
		}
		// (Outside of these the filter would grow for ever)
		fix(&v->a2, -0.9999f, 0.9999f), fix(&v->a1, -1 - v->a2, 1 + v->a2), fix(&v->b0, 0, 1);
		fix(&v->z1, -1e6f, 1e6f), fix(&v->z2, -1e6f, 1e6f);
		for (unsigned n = 0; n < 2; n++) {
			struct GmEnvelope* const e = n ? &v->other : &v->volume;
			fix(&e->level, 0, 1), fix(&e->attack, 0, 1), fix(&e->decay, 0, 1), fix(&e->sustain, 0, 1), fix(&e->release, 0, 1);
			e->stage = e->stage <= OVER ? e->stage : OVER;
			e->delay = e->delay >= 0 ? e->delay : 0;
			e->hold = e->hold >= 0 ? e->hold : 0;
			memset(e->reserved, 0, sizeof(e->reserved));
			struct GmWave* const w = n ? &v->second : &v->wave;
			fix(&w->at, 0, 1), fix(&w->by, 0, 100);
		}
		v->whole &= 255;
		v->loops &= 3;
		v->released = v->released != 0;
		v->held = v->held != 0;
		v->filtered = v->filtered != 0;
	}
	for (unsigned n = 0; n < GM_CHANNELS; n++) {
		struct GmChannel* const c = &g->channels[n];
		uint8_t* const seven[] = { &c->program, &c->bank, &c->volume, &c->expression, &c->pan, &c->wheel, &c->pressure, &c->echo, &c->rpn[0], &c->rpn[1], &c->range, &c->rangeFine, &c->coarse };
		for (unsigned k = 0; k < sizeof(seven) / sizeof(*seven); k++) {
			*seven[k] &= 127;
		}
		c->bend &= 0x3fff, c->fine &= 0x3fff;
		c->pedal = c->pedal != 0;
		c->drums = c->drums != 0;
		c->reserved = 0;
	}
	g->into = g->into <= GM_BLOCK ? g->into : 0;
	fix(&g->master, 0, 1);
	g->status = g->status >= 0x80 && g->status < 0xf0 ? g->status : 0;
	g->have &= 1;
	g->bytes[0] &= 127, g->bytes[1] &= 127;
	g->inSystem = g->inSystem != 0;
	g->systemCount = g->systemCount <= sizeof(g->system) + 1 ? g->systemCount : 0;
	for (unsigned n = 0; n < 4; n++) {
		fix(&g->echoLow[n], -32768, 32767);
	}
	for (unsigned n = 0; n < 6; n++) {
		g->echoAt[n] = g->echoAt[n] < delays[n] ? g->echoAt[n] : 0;
	}
}
