/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQULATORS_LIBRETRO_LINKSESSION_H
#define ARQULATORS_LIBRETRO_LINKSESSION_H

#include "libretro.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The netplay session that carries a link cable between devices (Link Mode Separate), through
// RetroArch's netpacket interface, as arqGBA's has it (docs/LINK.md):
//
// - The host keeps the cable: itself and the first player who joined with the same console (the kind a
//   core gives; 0 is none, off every cable). Each player says which it runs (hello) when the session
//   starts and when it changes; the host tells everyone who is on the cable (the roster), and both
//   again every half second, since a packet sent while a player is still joining can be lost.
// - When a player leaves, the host tells the others (gone).
// - Each player can send the other on the cable a save, and its clock, a piece a frame.
// - Every other packet is the core's own: its first byte names it, and the session hands it on.
//
// Packet types: the session's are 1 (hello), 2 (roster), 9 (gone) and 10 (save), where arqGBA has
// always had them; a core's own are any others. libretro/linkmode.c's cable uses 3 and 4.

enum {
	ARQ_LINK_HELLO = 1,
	ARQ_LINK_ROSTER = 2,
	ARQ_LINK_GONE = 9,
	ARQ_LINK_SAVE = 10,
};

struct ArqLinkSession {
	// The protocol string RetroArch pairs players by (the core's link and its version)
	const char* protocol;
	// The most other players the host takes into the session
	unsigned players;
	// The session started (after its own reset, before this player's hello) or stopped (after the cable
	// is cleared, before cableChanged runs)
	void (*started)(void);
	void (*stopped)(void);
	// Who is on the cable changed (or the session started or stopped)
	void (*cableChanged)(void);
	// A packet of the core's own (at least 2 bytes)
	void (*packet)(const uint8_t* packet, size_t size, uint16_t from);
	// A player left the session
	void (*gone)(int id);
	// Every frame in a session, and every half second, after the session's own
	void (*frame)(void);
	void (*halfSecond)(void);
	// A save, and its clock, from the other player
	void (*saveArrived)(const char* game, const uint8_t* save, size_t saveSize, const uint8_t* clock, size_t clockSize);
};

// Offers RetroArch the netplay that carries the cable, or leaves it its usual netplay (NULL)
void arqLinkSessionOffer(retro_environment_t environment, const struct ArqLinkSession* session);
// The console this player runs: a change says hello again
void arqLinkSessionSetKind(uint8_t kind);

// The session as it stands, kept by linksession.c alone. A console asks about it many times a frame
// while linked (arqGBA's Exact timing, at every step of a Game Boy), so the questions below are inline
// and cost no more than the console's own variables did.
struct ArqLinkSessionState {
	retro_netpacket_send_t send;
	retro_netpacket_poll_receive_t poll;
	bool on;
	uint8_t kind;
	uint16_t self;
	// The cable: this player and the other, in the host's order, the host first
	int cableCount;
	uint16_t cable[2];
};
extern struct ArqLinkSessionState arqLinkSessionState;

static inline bool arqLinkSessionOn(void) {
	return arqLinkSessionState.on;
}

static inline bool arqLinkSessionHosting(void) {
	return arqLinkSessionState.on && arqLinkSessionState.self == 0;
}

static inline uint16_t arqLinkSessionSelf(void) {
	return arqLinkSessionState.self;
}

static inline uint8_t arqLinkSessionKind(void) {
	return arqLinkSessionState.kind;
}

// Whether this player is on the host's cable, and the cable's players (0 to 2, the host first)
static inline bool arqLinkSessionOnCable(void) {
	struct ArqLinkSessionState const* const s = &arqLinkSessionState;
	return s->on && s->cableCount == 2 && (s->cable[0] == s->self || s->cable[1] == s->self);
}

static inline int arqLinkSessionCableCount(void) {
	return arqLinkSessionState.cableCount;
}

static inline uint16_t arqLinkSessionCable(int end) {
	return arqLinkSessionState.cable[end & 1];
}

// Whether a player is the other end of this player's cable
static inline bool arqLinkSessionPartner(uint16_t id) {
	struct ArqLinkSessionState const* const s = &arqLinkSessionState;
	return arqLinkSessionOnCable() && id != s->self && (s->cable[0] == id || s->cable[1] == id);
}

// Sends a packet to every player (each looks at who sent it)
static inline void arqLinkSessionSend(const uint8_t* packet, size_t size) {
	if (arqLinkSessionState.on && arqLinkSessionState.send) {
		arqLinkSessionState.send(RETRO_NETPACKET_RELIABLE | RETRO_NETPACKET_FLUSH_HINT, packet, size, RETRO_NETPACKET_BROADCAST);
	}
}

// Reads the network now
static inline void arqLinkSessionPoll(void) {
	if (arqLinkSessionState.poll) {
		arqLinkSessionState.poll();
	}
}
// Reads the network until the condition holds, the session ends, or the time runs out (ns). Returns
// whether the condition holds.
bool arqLinkSessionWait(bool (*ready)(void), int64_t limit);
// A monotonic clock (ns)
int64_t arqLinkNow(void);

// Sends this player's save of a game (named without its extension), and clock, to the other player on
// the cable, a piece a frame. False with no one on it, or a save too big (1 MiB).
bool arqLinkSessionSendSave(const char* game, const void* save, size_t saveSize, const void* clock, size_t clockSize);

#endif
