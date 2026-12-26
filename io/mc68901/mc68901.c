/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mc68901.h"

#include <string.h>

enum { SOFTWARE_END = 8 };                                        // the vector register's S bit
enum { EVENTS = 8 };
enum { RECEIVE_ON = 1, OVERRUN = 0x40, FULL = 0x80 };             // the receiver's status
enum { SEND_ON = 1, LOOP = 6, ENDED = 0x10, UNDERRUN = 0x40, EMPTY = 0x80 };   // the transmitter's

static uint8_t const divisors[8] = { 0, 4, 10, 16, 50, 64, 100, 200 };
static uint8_t const channels[4] = { MFP_TIMER_A, MFP_TIMER_B, MFP_TIMER_C, MFP_TIMER_D };
static uint8_t const pinChannels[8] = { 0, 1, 2, 3, 6, 7, 14, 15 };

static void interrupt(struct Mfp* m, unsigned channel) { m->pending |= m->enabled & 1u << channel; }

// --- The pins

static bool measures(const struct MfpTimer* t) { return t->mode > EVENTS; }
static bool counts(const struct MfpTimer* t, bool activeHigh) { return t->mode && t->mode != EVENTS && (!measures(t) || t->input == activeHigh); }
static bool activeHigh(const struct Mfp* m, int timer) { return timer > 1 || m->aer >> (timer ? 3 : 4) & 1; }

static uint8_t levels(const struct Mfp* m) { return (uint8_t) ((m->gpip & m->ddr) | (m->pins & ~m->ddr)); }

// Each pin's channel is asked as its level comes to be the edge register's bit. A timer that measures a pulse has its own input in
// place of pin 4 or 3, and asks at the pulse's end
static void lookAtEdges(struct Mfp* m) {
	uint8_t now = (uint8_t) ~(levels(m) ^ m->aer);
	for (int i = 0; i < 2; i++) {
		if (measures(&m->timer[i])) {
			uint8_t const bit = i ? 8 : 16;
			now = (uint8_t) ((now & ~bit) | (m->timer[i].input != activeHigh(m, i) ? bit : 0));
		}
	}
	uint8_t const risen = now & (uint8_t) ~m->edges;
	m->edges = now;
	for (int i = 0; i < 8; i++) {
		if (risen >> i & 1) {
			interrupt(m, pinChannels[i]);
		}
	}
}

void mfpPins(struct Mfp* m, uint8_t pins) {
	m->pins = pins;
	lookAtEdges(m);
}

// --- The timers

static void timedOut(struct Mfp* m, int timer) {
	m->timer[timer].output ^= 1;
	interrupt(m, channels[timer]);
}

static void count(struct Mfp* m, int timer, uint32_t n) {
	struct MfpTimer* const t = &m->timer[timer];
	for (;;) {
		uint32_t const left = t->counter ? t->counter : 256;
		if (n < left) {
			t->counter = (uint8_t) (left - n);
			return;
		}
		n -= left;
		t->counter = t->data;
		timedOut(m, timer);
	}
}

void mfpRun(struct Mfp* m, uint32_t clocks) {
	for (int i = 0; i < 4; i++) {
		struct MfpTimer* const t = &m->timer[i];
		if (counts(t, activeHigh(m, i))) {
			uint32_t const divisor = divisors[t->mode & 7], all = t->prescale + clocks;
			t->prescale = (uint8_t) (all % divisor);
			count(m, i, all / divisor);
		}
	}
}

uint32_t mfpNext(const struct Mfp* m) {
	uint32_t next = UINT32_MAX;
	for (int i = 0; i < 4; i++) {
		const struct MfpTimer* const t = &m->timer[i];
		if (counts(t, activeHigh(m, i)) && m->enabled & m->mask & ~m->pending & 1u << channels[i]) {
			uint32_t const n = (t->counter ? t->counter : 256u) * divisors[t->mode & 7] - t->prescale;
			next = n < next ? n : next;
		}
	}
	return next;
}

static void countsEvents(struct Mfp* m, int timer, bool was, bool is) {
	if (m->timer[timer].mode == EVENTS && !was && is) {
		count(m, timer, 1);
	}
}

void mfpInput(struct Mfp* m, int timer, bool level) {
	struct MfpTimer* const t = &m->timer[timer];
	bool const high = activeHigh(m, timer), was = t->input == high;
	t->input = level;
	countsEvents(m, timer, was, level == high);
	lookAtEdges(m);
}

static void setMode(struct Mfp* m, int timer, uint8_t mode) {
	struct MfpTimer* const t = &m->timer[timer];
	if (!mode || !t->mode) {
		t->prescale = 0;   // (what it had counted is lost as it stops)
	} else if (mode & 7) {
		t->prescale = (uint8_t) (t->prescale % divisors[mode & 7]);
	}
	t->mode = mode;
}

static void setData(struct MfpTimer* t, uint8_t v) {
	t->data = v;
	if (!t->mode) {
		t->counter = v;
	}
}

// --- The serial port

static uint16_t bits(const struct Mfp* m) {
	unsigned const stops = m->control >> 3 & 3;   // (none is the synchronous mode, and 1½ is taken for 2)
	unsigned const all = 8 - (m->control >> 5 & 3) + (m->control >> 2 & 1) + (stops ? 1 + (stops > 1 ? 2 : 1) : 0);
	return (uint16_t) (all * (m->control & 0x80 ? 16 : 1));
}

static void feed(struct Mfp* m) {
	if (!m->shifting && m->sendFull && m->send & SEND_ON) {
		m->shifter = m->sendBuffer;
		m->sendFull = 0;
		m->shifting = bits(m);
		interrupt(m, MFP_SEND_EMPTY);
	}
}

void mfpReceive(struct Mfp* m, uint8_t v) {
	if (!(m->receive & RECEIVE_ON)) {
		return;
	}
	if (m->receive & FULL) {
		m->receive |= OVERRUN;   // (and the byte's lost)
		interrupt(m, m->enabled >> MFP_RECEIVE_ERROR & 1 ? MFP_RECEIVE_ERROR : MFP_RECEIVED);
		return;
	}
	m->received = v;
	m->receive |= FULL;
	interrupt(m, MFP_RECEIVED);
}

void mfpSerialClock(struct Mfp* m, uint32_t clocks) {
	while (m->shifting && clocks) {
		uint32_t const n = clocks < m->shifting ? clocks : m->shifting;
		clocks -= n;
		m->shifting = (uint16_t) (m->shifting - n);
		if (m->shifting) {
			return;
		}
		if ((m->send & LOOP) == LOOP) {
			mfpReceive(m, m->shifter);
		} else {
			m->sent = m->shifter;
			m->hasSent = 1;
		}
		if (!(m->send & SEND_ON)) {
			m->send |= ENDED;
			interrupt(m, MFP_SEND_ERROR);
		} else if (!m->sendFull) {
			m->send |= UNDERRUN;
			interrupt(m, MFP_SEND_ERROR);
		}
		feed(m);
	}
}

// --- The interrupts

static int highest(const struct Mfp* m) {
	uint16_t const asking = m->pending & m->mask;
	for (int i = 15; i >= 0; i--) {
		if (m->inService >> i & 1) {
			return -1;
		}
		if (asking >> i & 1) {
			return i;
		}
	}
	return -1;
}

bool mfpAsks(const struct Mfp* m) { return highest(m) >= 0; }

int mfpAcknowledge(struct Mfp* m) {
	int const n = highest(m);
	if (n < 0) {
		return -1;
	}
	m->pending &= (uint16_t) ~(1u << n);
	if (m->vector & SOFTWARE_END) {
		m->inService |= (uint16_t) (1u << n);
	}
	return (m->vector & 0xF0) | n;
}

// --- The registers

static uint16_t half(uint16_t was, bool high, uint8_t v) { return (uint16_t) (high ? (was & 0x00FF) | v << 8 : (was & 0xFF00) | v); }

uint8_t mfpRead(struct Mfp* m, unsigned reg) {
	switch (reg) {
	case MFP_GPIP: return levels(m);
	case MFP_AER: return m->aer;
	case MFP_DDR: return m->ddr;
	case MFP_IERA: return (uint8_t) (m->enabled >> 8);
	case MFP_IERB: return (uint8_t) m->enabled;
	case MFP_IPRA: return (uint8_t) (m->pending >> 8);
	case MFP_IPRB: return (uint8_t) m->pending;
	case MFP_ISRA: return (uint8_t) (m->inService >> 8);
	case MFP_ISRB: return (uint8_t) m->inService;
	case MFP_IMRA: return (uint8_t) (m->mask >> 8);
	case MFP_IMRB: return (uint8_t) m->mask;
	case MFP_VR: return m->vector;
	case MFP_TACR: return m->timer[0].mode;
	case MFP_TBCR: return m->timer[1].mode;
	case MFP_TCDCR: return (uint8_t) (m->timer[2].mode << 4 | m->timer[3].mode);
	case MFP_TADR: case MFP_TBDR: case MFP_TCDR: case MFP_TDDR: return m->timer[reg - MFP_TADR].counter;
	case MFP_SCR: return m->sync;
	case MFP_UCR: return m->control;
	case MFP_RSR: {
		uint8_t const v = m->receive;
		m->receive &= (uint8_t) ~OVERRUN;
		return v;
	}
	case MFP_TSR: {
		uint8_t const v = (uint8_t) (m->send | (m->sendFull ? 0 : EMPTY));
		m->send &= (uint8_t) ~UNDERRUN;
		return v;
	}
	case MFP_UDR:
		m->receive &= (uint8_t) ~FULL;
		return m->received;
	}
	return 0xFF;
}

void mfpWrite(struct Mfp* m, unsigned reg, uint8_t v) {
	switch (reg) {
	case MFP_GPIP: m->gpip = v; break;
	case MFP_AER: {
		bool was[2];
		for (int i = 0; i < 2; i++) {
			was[i] = m->timer[i].input == activeHigh(m, i);
		}
		m->aer = v;
		for (int i = 0; i < 2; i++) {
			countsEvents(m, i, was[i], m->timer[i].input == activeHigh(m, i));
		}
		break;
	}
	case MFP_DDR: m->ddr = v; break;
	case MFP_IERA: case MFP_IERB:
		m->enabled = half(m->enabled, reg == MFP_IERA, v);
		m->pending &= m->enabled;
		return;
	case MFP_IPRA: case MFP_IPRB: m->pending &= half(0xFFFF, reg == MFP_IPRA, v); return;
	case MFP_ISRA: case MFP_ISRB: m->inService &= half(0xFFFF, reg == MFP_ISRA, v); return;
	case MFP_IMRA: case MFP_IMRB: m->mask = half(m->mask, reg == MFP_IMRA, v); return;
	case MFP_VR:
		m->vector = v & 0xF8;
		m->inService = v & SOFTWARE_END ? m->inService : 0;
		return;
	case MFP_TACR: case MFP_TBCR:
		if (v & 0x10) {
			m->timer[reg - MFP_TACR].output = 0;
		}
		setMode(m, (int) reg - MFP_TACR, v & 15);
		break;
	case MFP_TCDCR:
		setMode(m, 2, v >> 4 & 7);
		setMode(m, 3, v & 7);
		return;
	case MFP_TADR: case MFP_TBDR: case MFP_TCDR: case MFP_TDDR: setData(&m->timer[reg - MFP_TADR], v); return;
	case MFP_SCR: m->sync = v; return;
	case MFP_UCR: m->control = v & 0xFE; return;
	case MFP_RSR:
		m->receive = (uint8_t) (v & RECEIVE_ON ? (m->receive & (FULL | OVERRUN)) | (v & 3) : v & 2);
		return;
	case MFP_TSR:
		m->send = (uint8_t) ((v & 0x2F) | (v & SEND_ON ? 0 : m->send & ENDED));
		if (!(v & SEND_ON) && !m->shifting) {
			m->send |= ENDED;
		}
		feed(m);
		return;
	case MFP_UDR:
		m->sendBuffer = v;
		m->sendFull = 1;
		feed(m);
		return;
	default: return;
	}
	lookAtEdges(m);
}

// The timers' data and what they've counted stay through a reset
void mfpReset(struct Mfp* m) {
	struct Mfp const was = *m;
	memset(m, 0, sizeof(*m));
	m->pins = was.pins;
	for (int i = 0; i < 4; i++) {
		m->timer[i].data = was.timer[i].data, m->timer[i].counter = was.timer[i].counter, m->timer[i].input = was.timer[i].input;
	}
	m->edges = (uint8_t) ~(levels(m) ^ m->aer);
}

void mfpLoaded(struct Mfp* m) {
	for (int i = 0; i < 4; i++) {
		struct MfpTimer* const t = &m->timer[i];
		t->mode &= i < 2 ? 15 : 7;
		t->prescale = t->mode & 7 ? (uint8_t) (t->prescale % divisors[t->mode & 7]) : 0;
		t->input = t->input != 0, t->output &= 1;
	}
	m->shifting = m->shifting <= 13 * 16 ? m->shifting : 0;
}
