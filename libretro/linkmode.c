/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "linkmode.h"
#include "linksession.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if !defined(_WIN32)
#include <sched.h>
#else
#include <windows.h>
#endif

// This copy's end of the cable: its side of a Together pair, or Separate's
static struct {
	struct ArqCableShared* shared;
	unsigned side;
	struct ArqCable together, separate;
} here;

// ---- Together ----
//
// Each side puts what it sends in a queue the other takes from, and says how far it has got. A console
// that listens waits whenever the other hasn't got far enough for it to know what has reached it (its
// tick less the lookahead), or until the other has ended its frame: one that has ended its frame has sent
// all it will this frame, and anything sent in the next that should have come sooner comes as soon as
// it's known, the same every time. So a console must look at the cable more often than the lookahead,
// or both wait on each other.

enum { QUEUE = 512 };

struct Side {
	_Atomic uint64_t progress;
	_Atomic uint32_t head;  // written by this side
	_Atomic uint32_t tail;  // by the other
	_Atomic int64_t frame;  // the frame this side is in
	_Atomic int64_t parked; // the last frame it ended
	struct ArqCableEvent events[QUEUE];
};

struct ArqCableShared {
	struct Side side[2];
	uint64_t lookahead;
	_Atomic uint32_t lost; // events dropped on a full queue (never seen)
};

static void relax(unsigned* spins) {
#if !defined(_WIN32)
	if (++*spins > 64) {
		sched_yield();
	}
#else
	if (++*spins > 64) {
		SwitchToThread();
	}
#endif
}

static uint64_t togetherLookahead(void* context) {
	(void) context;
	return here.shared ? here.shared->lookahead : 0;
}

static void togetherSend(void* context, uint64_t tick, const struct ArqCableEvent* event) {
	(void) context;
	(void) tick;
	struct Side* const me = &here.shared->side[here.side];
	uint32_t const head = atomic_load_explicit(&me->head, memory_order_relaxed);
	if (head - atomic_load_explicit(&me->tail, memory_order_acquire) >= QUEUE) {
		atomic_fetch_add(&here.shared->lost, 1);
		return;
	}
	me->events[head % QUEUE] = *event;
	atomic_store_explicit(&me->head, head + 1, memory_order_release);
}

static bool takeEvent(struct Side* other, uint64_t tick, struct ArqCableEvent* event) {
	uint32_t const tail = atomic_load_explicit(&other->tail, memory_order_relaxed);
	if (tail == atomic_load_explicit(&other->head, memory_order_acquire) || other->events[tail % QUEUE].arrive > tick) {
		return false;
	}
	*event = other->events[tail % QUEUE];
	atomic_store_explicit(&other->tail, tail + 1, memory_order_release);
	return true;
}

static bool togetherReceive(void* context, uint64_t tick, bool listening, struct ArqCableEvent* event) {
	(void) context;
	struct Side* const me = &here.shared->side[here.side];
	struct Side* const other = &here.shared->side[!here.side];
	if (listening) {
		// Wait until nothing more can arrive by the tick: the other far enough on, or done with this frame
		int64_t const frame = atomic_load_explicit(&me->frame, memory_order_relaxed);
		unsigned spins = 0;
		while (atomic_load_explicit(&other->progress, memory_order_acquire) + here.shared->lookahead <= tick &&
			atomic_load_explicit(&other->parked, memory_order_acquire) != frame) {
			relax(&spins);
		}
	}
	return takeEvent(other, tick, event);
}

static void togetherProgress(void* context, uint64_t tick) {
	(void) context;
	atomic_store_explicit(&here.shared->side[here.side].progress, tick, memory_order_release);
}

struct ArqCableShared* arqCableSharedNew(uint64_t lookahead) {
	struct ArqCableShared* const shared = calloc(1, sizeof *shared);
	if (shared) {
		shared->lookahead = lookahead;
		arqCableSharedReset(shared);
	}
	return shared;
}

void arqCableSharedFree(struct ArqCableShared* shared) {
	if (here.shared == shared) {
		here.shared = NULL;
	}
	free(shared);
}

void arqCableSharedReset(struct ArqCableShared* shared) {
	for (int i = 0; i < 2; i++) {
		struct Side* const s = &shared->side[i];
		atomic_store(&s->progress, 0);
		atomic_store(&s->head, 0);
		atomic_store(&s->tail, 0);
		atomic_store(&s->frame, 0);
		atomic_store(&s->parked, -1);
	}
}

const struct ArqCable* arqCableTogether(struct ArqCableShared* shared, unsigned side) {
	here.shared = shared;
	here.side = side & 1;
	here.together = (struct ArqCable) { NULL, togetherLookahead, togetherSend, togetherReceive, togetherProgress };
	return shared ? &here.together : NULL;
}

// A state: each side's queue, its count then QUEUE events
size_t arqCableSharedStateSize(void) {
	return 2 * (4 + QUEUE * sizeof(struct ArqCableEvent));
}

void arqCableSharedSave(struct ArqCableShared* shared, uint8_t* data) {
	for (int i = 0; i < 2; i++) {
		struct Side* const s = &shared->side[i];
		uint32_t const tail = atomic_load(&s->tail), count = atomic_load(&s->head) - tail;
		memcpy(data, &count, 4);
		memset(data + 4, 0, QUEUE * sizeof(struct ArqCableEvent));
		for (uint32_t k = 0; k < count; k++) {
			memcpy(data + 4 + k * sizeof(struct ArqCableEvent), &s->events[(tail + k) % QUEUE], sizeof(struct ArqCableEvent));
		}
		data += 4 + QUEUE * sizeof(struct ArqCableEvent);
	}
}

void arqCableSharedLoad(struct ArqCableShared* shared, const uint8_t* data) {
	arqCableSharedReset(shared);
	for (int i = 0; i < 2; i++) {
		struct Side* const s = &shared->side[i];
		uint32_t count;
		memcpy(&count, data, 4);
		count = count > QUEUE ? QUEUE : count;
		for (uint32_t k = 0; k < count; k++) {
			memcpy(&s->events[k], data + 4 + k * sizeof(struct ArqCableEvent), sizeof(struct ArqCableEvent));
		}
		atomic_store(&s->head, count);
		data += 4 + QUEUE * sizeof(struct ArqCableEvent);
	}
}

// ---- Separate: RetroArch's netplay packets ----
//
// Each packet is something one console put on the cable, with the tick it named for it to arrive on (the
// sender's own count), or with Exact timing, how far the sender has got. Two timings, as arqGBA's:
//
// Standard: each console runs at its own pace and takes what came when it next looks; what comes together
// comes in as far apart as it was sent, so a burst isn't lost to overruns.
//
// Exact: whoever last put something on the cable leads, and the other follows just behind it, as far as
// the leader says it has got, taking what it sends at the very tick it arrives, as on a real cable. When
// the follower sends, the lead passes to it, and the old leader, which has run on ahead, moves its link
// clock back to meet what arrives. Both sending at once, the host keeps the lead. The follower waits for
// the leader, so the network's delay slows both: it wants a short ping. A follower kept waiting too long
// in a frame (the other paused, or the network stalled) runs on, and lines up again with the leader when
// it next hears it.
//
// The packets go through the netplay session (libretro/linksession.h), which joins the host and the first
// player to join: an event is type 3, a grant 4.

enum { PACKET_EVENT = 3, PACKET_GRANT = 4, PACKET_START = 5, PACKET_STEP = 6, EVENT_BYTES = 24, GRANT_BYTES = 9, INBOX = 256 };
// The longest a follower waits for the leader in a frame before running on alone
static const int64_t FOLLOW_WAIT_NS = 60000000;

static struct {
	retro_environment_t environment;
	struct ArqLinkSession session;
	char protocol[96];
	char name[64];
	bool on, connected, exact;
	uint64_t lookahead, pollTicks, grantTicks;
	struct ArqCableEvent inbox[INBOX];
	unsigned inHead, inTail;
	uint64_t polledAt;
	uint64_t now; // the last tick this console looked at the cable
	// Standard: the last thing taken, the sender's tick it named and the tick it came in here
	uint64_t longestGap;
	bool paced;
	uint64_t pacedSent, pacedHere;
	// Exact: link time = this console's tick - origin
	bool aligned, leading, following;
	uint64_t origin, granted, told;
	uint16_t sentSeq, seenSeq;
	int64_t waited; // this frame
} net;

static void put64(uint8_t* to, uint64_t value) {
	for (int i = 0; i < 8; i++) {
		to[i] = (uint8_t) (value >> 8 * i);
	}
}

static uint64_t get64(const uint8_t* from) {
	uint64_t value = 0;
	for (int i = 0; i < 8; i++) {
		value |= (uint64_t) from[i] << 8 * i;
	}
	return value;
}

static int64_t monotonicNs(void) {
#if !defined(_WIN32)
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (int64_t) t.tv_sec * 1000000000 + t.tv_nsec;
#else
	return (int64_t) GetTickCount64() * 1000000;
#endif
}

static void tell(const char* what, unsigned frames) {
	if (net.name[0] && net.environment) {
		char text[128];
		snprintf(text, sizeof text, "%s: %s", net.name, what);
		struct retro_message const message = { text, frames };
		net.environment(RETRO_ENVIRONMENT_SET_MESSAGE, (void*) &message);
	}
}

static uint64_t linkTime(uint64_t tick) {
	return tick - net.origin;
}

static uint64_t separateLookahead(void* context) {
	(void) context;
	return net.lookahead;
}

static void netSendPacket(const uint8_t* packet, size_t size) {
	if (net.connected) {
		arqLinkSessionSend(packet, size);
	}
}

// ---- Exact at even intervals: both run one, swap what they sent in it, and only then run the next ----
// What's sent arrives an interval later to the tick, however long the network took, so the network can
// slow the consoles but never change what they do. The host numbers each start; both count link time from
// the first look at the cable after it.
enum { STEP_EVENTS = 128, STEP_HEAD = 7, STEP_EVENT = 7 };
static const int64_t STEP_WAIT_NS = 2000000000; // then the other isn't there: run on, and start again when it is

static struct {
	uint64_t interval;
	uint8_t start; // this start's number, never 0
	bool ready, running;
	uint64_t origin, last;
	uint32_t closed, heard; // intervals this console has finished, and the other
	unsigned count;
	uint8_t out[STEP_HEAD + STEP_EVENTS * STEP_EVENT];
} step;

static void put32(uint8_t* to, uint32_t value) {
	for (int i = 0; i < 4; i++) {
		to[i] = (uint8_t) (value >> 8 * i);
	}
}

static uint32_t get32(const uint8_t* from) {
	return (uint32_t) from[0] | (uint32_t) from[1] << 8 | (uint32_t) from[2] << 16 | (uint32_t) from[3] << 24;
}

static void stepReset(void) {
	step.ready = step.running = false;
	step.closed = step.heard = 0;
	step.count = 0;
	net.inHead = net.inTail = 0;
}

static void stepSayStart(uint8_t start) {
	uint8_t const packet[2] = { PACKET_START, start };
	netSendPacket(packet, sizeof packet);
}

// The host starts the count again, or is asked to
static void stepStart(void) {
	stepReset();
	if (arqLinkSessionHosting()) {
		step.start = step.start == 255 ? 1 : step.start + 1;
		stepSayStart(step.start);
	} else {
		stepSayStart(0);
	}
}

static void stepPacket(const uint8_t* b, size_t size) {
	if (size == 2 && b[0] == PACKET_START) {
		if (!arqLinkSessionHosting()) {
			stepReset();
			step.start = b[1];
			stepSayStart(b[1]);
			step.ready = true;
		} else if (b[1] == 0) {
			stepStart();
		} else if (b[1] == step.start) {
			step.ready = true;
		}
		return;
	}
	if (size < STEP_HEAD || b[0] != PACKET_STEP || b[1] != step.start || size != (size_t) STEP_HEAD + b[6] * STEP_EVENT) {
		return;
	}
	uint32_t const index = get32(b + 2);
	for (const uint8_t* e = b + STEP_HEAD; e < b + size && net.inHead - net.inTail < INBOX; e += STEP_EVENT) {
		net.inbox[net.inHead++ % INBOX] = (struct ArqCableEvent) {
			(index + (uint64_t) 1) * step.interval + get32(e), e[4], e[5], e[6] };
	}
	step.heard = index + 1;
}

static void stepSend(uint64_t tick, const struct ArqCableEvent* event) {
	if (!step.running || step.count >= STEP_EVENTS) {
		return; // nothing plugged in yet
	}
	uint8_t* const e = step.out + STEP_HEAD + step.count++ * STEP_EVENT;
	put32(e, (uint32_t) (tick - step.origin - step.closed * step.interval));
	e[4] = event->kind;
	e[5] = event->value;
	e[6] = event->extra;
}

static bool stepReceive(uint64_t tick, struct ArqCableEvent* event) {
	if (!net.connected || !step.ready) {
		if (arqLinkSessionOn() && (tick < net.polledAt || tick - net.polledAt >= net.pollTicks)) {
			net.polledAt = tick;
			arqLinkSessionPoll();
		}
		return false;
	}
	if (!step.running) {
		step.running = true;
		step.origin = step.last = tick;
	}
	if (tick < step.last || tick - step.last >= step.interval) {
		stepStart(); // a state loaded
		return false;
	}
	step.last = tick;
	uint64_t const at = tick - step.origin;
	if (at >= (step.closed + (uint64_t) 1) * step.interval) {
		step.out[0] = PACKET_STEP;
		step.out[1] = step.start;
		put32(step.out + 2, step.closed++);
		step.out[6] = (uint8_t) step.count;
		netSendPacket(step.out, STEP_HEAD + step.count * STEP_EVENT);
		step.count = 0;
		uint8_t const start = step.start;
		int64_t const began = monotonicNs();
		arqLinkSessionPoll();
		while (step.heard < step.closed) {
			if (!net.connected || !step.ready || step.start != start || !arqLinkSessionOn()) {
				return false;
			}
			if (monotonicNs() - began > STEP_WAIT_NS) {
				tell("the other player isn't answering", 180);
				stepStart();
				return false;
			}
#if !defined(_WIN32)
			nanosleep(&(struct timespec) { 0, 200000 }, NULL);
#else
			Sleep(1);
#endif
			arqLinkSessionPoll();
		}
	}
	if (net.inHead == net.inTail || net.inbox[net.inTail % INBOX].arrive > at) {
		return false;
	}
	*event = net.inbox[net.inTail++ % INBOX];
	event->arrive += step.origin;
	return true;
}

static void separateSend(void* context, uint64_t tick, const struct ArqCableEvent* event) {
	(void) context;
	if (net.exact && step.interval) {
		stepSend(tick, event);
		return;
	}
	net.now = tick;
	uint8_t packet[EVENT_BYTES] = { PACKET_EVENT, event->kind, event->value, event->extra };
	if (net.exact) {
		if (!net.aligned) {
			net.origin = tick;
			net.aligned = true;
		}
		net.leading = true;
		net.following = false;
		net.told = linkTime(tick);
	}
	++net.sentSeq;
	packet[4] = (uint8_t) net.sentSeq;
	packet[5] = (uint8_t) (net.sentSeq >> 8);
	packet[6] = (uint8_t) net.seenSeq;
	packet[7] = (uint8_t) (net.seenSeq >> 8);
	put64(packet + 8, net.exact ? linkTime(event->arrive) : event->arrive);
	put64(packet + 16, net.exact ? linkTime(tick) : tick);
	netSendPacket(packet, sizeof packet);
}

static bool followerMayRun(uint64_t tick) {
	return !net.following || linkTime(tick) < net.granted + net.lookahead ||
		(net.inHead != net.inTail && net.inbox[net.inTail % INBOX].arrive <= linkTime(tick));
}

static bool separateReceive(void* context, uint64_t tick, bool listening, struct ArqCableEvent* event) {
	(void) context;
	if (net.exact && step.interval) {
		return stepReceive(tick, event);
	}
	if (tick < net.polledAt) {
		net.polledAt = tick; // a state loaded
	}
	net.now = tick;
	if (arqLinkSessionOn() && (listening || net.exact) && tick - net.polledAt >= net.pollTicks) {
		net.polledAt = tick;
		arqLinkSessionPoll();
	}
	if (net.exact && !followerMayRun(tick)) {
		// Wait for the leader to get further, a while at most in a frame
		int64_t const began = monotonicNs();
		while (arqLinkSessionOn() && !followerMayRun(tick) && net.connected && net.waited + monotonicNs() - began < FOLLOW_WAIT_NS) {
			arqLinkSessionPoll();
#if !defined(_WIN32)
			sched_yield();
#else
			SwitchToThread();
#endif
		}
		net.waited += monotonicNs() - began;
		if (!followerMayRun(tick)) {
			net.following = false; // run on, and line up again with what's heard next
		}
	}
	if (net.inHead == net.inTail) {
		return false;
	}
	struct ArqCableEvent* const head = &net.inbox[net.inTail % INBOX];
	if (net.exact) {
		if (!net.aligned) {
			net.origin = tick - head->arrive;
			net.aligned = true;
		}
		if (head->arrive < linkTime(tick) && !net.leading) {
			net.origin = tick - head->arrive; // the lead came back from behind: meet it
		}
		if (head->arrive > linkTime(tick)) {
			return false;
		}
		*event = *head;
		event->arrive = head->arrive < linkTime(tick) ? tick : head->arrive + net.origin;
	} else {
		// Keep the spacing a burst was sent with
		bool const near = net.paced && head->arrive > net.pacedSent &&
			(!net.longestGap || head->arrive - net.pacedSent <= net.longestGap);
		uint64_t const due = near ? net.pacedHere + (head->arrive - net.pacedSent) : 0;
		if (due > tick) {
			return false;
		}
		*event = *head;
		event->arrive = due > net.now ? due : tick;
		net.paced = true;
		net.pacedSent = head->arrive;
		net.pacedHere = event->arrive;
	}
	++net.inTail;
	return true;
}

static void separateProgress(void* context, uint64_t tick) {
	(void) context;
	if (!net.exact || !net.leading) {
		return;
	}
	uint64_t const at = linkTime(tick);
	if (at < net.told) {
		net.told = at; // a state loaded
	}
	if (at - net.told >= net.grantTicks) {
		net.told = at;
		uint8_t packet[GRANT_BYTES] = { PACKET_GRANT };
		put64(packet + 1, at);
		netSendPacket(packet, sizeof packet);
	}
}

static void netReset(void) {
	net.inHead = net.inTail = 0;
	net.paced = net.aligned = net.leading = net.following = false;
	net.granted = net.told = 0;
	net.sentSeq = net.seenSeq = 0;
	stepReset();
}

// What the leader says: it has got this far, and anything more it sends arrives after
static void heardLeader(uint64_t at) {
	uint64_t const now = linkTime(net.now);
	if (!net.aligned || !net.following || now > at + net.lookahead) {
		net.origin = net.now - at; // line up with the leader
		net.aligned = true;
		net.granted = at;
	}
	net.leading = false;
	net.following = true;
	net.granted = at > net.granted ? at : net.granted;
}

static void netPacket(const uint8_t* b, size_t size, uint16_t from) {
	if (!net.connected || !arqLinkSessionPartner(from)) {
		return;
	}
	if (net.exact && step.interval) {
		stepPacket(b, size);
		return;
	}
	if (size == GRANT_BYTES && b[0] == PACKET_GRANT) {
		if (net.exact && !net.leading) {
			heardLeader(get64(b + 1));
		}
		return;
	}
	if (size != EVENT_BYTES || b[0] != PACKET_EVENT || net.inHead - net.inTail >= INBOX) {
		return;
	}
	uint16_t const seq = (uint16_t) (b[4] | b[5] << 8), saw = (uint16_t) (b[6] | b[7] << 8);
	net.seenSeq = seq;
	uint64_t const arrive = get64(b + 8), sent = get64(b + 16);
	if (net.exact) {
		bool const crossed = saw != net.sentSeq; // sent before it heard this console's last
		if (!(net.leading && crossed && arqLinkSessionHosting())) {
			bool const wasLeading = net.leading;
			net.leading = false;
			if (!net.aligned || !wasLeading) {
				heardLeader(sent);
			} else {
				net.following = true;
				net.granted = sent; // the lead passes back; the link clock meets it as the byte comes in
			}
		}
	}
	net.inbox[net.inHead++ % INBOX] = (struct ArqCableEvent) { arrive, b[1], b[2], b[3] };
}

static void netStarted(void) {
	net.connected = false;
	netReset();
	if (arqLinkSessionHosting()) {
		tell("waiting for a player to join", 240);
	}
}

// The cable joins the host and the first who joins with the same console
static void netCableChanged(void) {
	bool const on = arqLinkSessionOnCable();
	if (on == net.connected) {
		return;
	}
	net.connected = on;
	netReset();
	if (on && net.exact && step.interval && arqLinkSessionHosting()) {
		stepStart();
	}
	if (on) {
		tell(arqLinkSessionHosting() ? "a player joined" : "joined to the host's console", arqLinkSessionHosting() ? 180 : 240);
	} else if (arqLinkSessionOn()) {
		tell("the other player left", 180);
	}
}

void arqCableSeparateLongestGap(uint64_t ticks) {
	net.longestGap = ticks;
}

void arqCableSeparateInterval(uint64_t ticks) {
	step.interval = ticks;
}

const struct ArqCable* arqCableSeparate(retro_environment_t environment, bool on, bool exact, uint64_t lookahead,
	const char* protocol, const char* name) {
	net.environment = environment;
	if (on) {
		net.exact = exact;
		net.lookahead = lookahead;
		net.pollTicks = lookahead * 8;
		net.grantTicks = lookahead * 16;
		snprintf(net.name, sizeof net.name, "%s", name ? name : "");
	}
	if (on != net.on) {
		net.on = on;
		if (on) {
			snprintf(net.protocol, sizeof net.protocol, "%s %s", protocol, exact ? "exact" : "standard");
			net.session = (struct ArqLinkSession) { .protocol = net.protocol, .players = 1, .started = netStarted,
				.cableChanged = netCableChanged, .packet = netPacket };
			here.separate = (struct ArqCable) { NULL, separateLookahead, separateSend, separateReceive, separateProgress };
			arqLinkSessionSetKind(1);
		}
		arqLinkSessionOffer(environment, on ? &net.session : NULL);
	}
	return on ? &here.separate : NULL;
}

// ---- Both ----

void arqCableFrameBegin(void) {
	net.waited = 0;
	if (here.shared) {
		struct Side* const me = &here.shared->side[here.side];
		atomic_store_explicit(&me->frame, atomic_load_explicit(&me->frame, memory_order_relaxed) + 1, memory_order_release);
	}
}

void arqCableFrameEnd(void) {
	if (here.shared) {
		struct Side* const me = &here.shared->side[here.side];
		atomic_store_explicit(&me->parked, atomic_load_explicit(&me->frame, memory_order_relaxed), memory_order_release);
	}
}
