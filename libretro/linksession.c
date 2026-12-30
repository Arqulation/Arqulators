/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "linksession.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { MAX_PEERS = 8 };

struct ArqLinkSessionState arqLinkSessionState;
static struct ArqLinkSessionState* const state = &arqLinkSessionState;
static const struct ArqLinkSession* hooks;

// The players the host knows, and the console each runs.
static struct {
	uint16_t id;
	uint8_t kind;
} peers[MAX_PEERS];
static int peerCount;

// Saves passed between the players: this player's, sent a piece a frame, and the other's as it arrives
// (the save, then its clock).
enum { SAVE_PIECE = 4096, SAVE_MOST = 1 << 20 };
static struct {
	uint8_t* data;
	uint32_t size;
	uint32_t saveSize;
	uint32_t done;
	char game[256];
} outgoing, incoming;

static void put16(uint8_t* to, uint16_t value) {
	to[0] = (uint8_t) value;
	to[1] = (uint8_t) (value >> 8);
}

static void put32(uint8_t* to, uint32_t value) {
	put16(to, (uint16_t) value);
	put16(to + 2, (uint16_t) (value >> 16));
}

static uint16_t get16(const uint8_t* from) {
	return (uint16_t) (from[0] | from[1] << 8);
}

static uint32_t get32(const uint8_t* from) {
	return get16(from) | (uint32_t) get16(from + 2) << 16;
}

int64_t arqLinkNow(void) {
	struct timespec time;
	clock_gettime(CLOCK_MONOTONIC, &time);
	return time.tv_sec * 1000000000LL + time.tv_nsec;
}

bool arqLinkSessionWait(bool (*ready)(void), int64_t limit) {
	int64_t const start = arqLinkNow();
	while (state->on && !ready() && arqLinkNow() - start < limit) {
		arqLinkSessionPoll();
		if (ready()) {
			break;
		}
		struct timespec pause = { 0, 100000 };
		nanosleep(&pause, NULL);
	}
	return ready();
}

// ---- The cable ----

static void cableChanged(void) {
	if (hooks && hooks->cableChanged) {
		hooks->cableChanged();
	}
}

// The host's cable: itself and the first player who joined with the same console.
static void hostRebuild(void) {
	state->cableCount = 0;
	if (state->kind != 0) {
		state->cable[state->cableCount++] = state->self;
		for (int i = 0; i < peerCount && state->cableCount < 2; ++i) {
			if (peers[i].kind == state->kind) {
				state->cable[state->cableCount++] = peers[i].id;
			}
		}
	}
	uint8_t message[6] = { ARQ_LINK_ROSTER, (uint8_t) state->cableCount };
	for (int i = 0; i < state->cableCount; ++i) {
		put16(message + 2 + 2 * i, state->cable[i]);
	}
	arqLinkSessionSend(message, 2 + 2 * state->cableCount);
	cableChanged();
}

static void hello(void) {
	if (state->self == 0) {
		hostRebuild();
	} else {
		uint8_t message[2] = { ARQ_LINK_HELLO, state->kind };
		arqLinkSessionSend(message, sizeof(message));
	}
}

void arqLinkSessionSetKind(uint8_t newKind) {
	state->kind = newKind;
	if (state->on) {
		hello();
	}
}

// The host hears which console a player runs.
static void heardHello(uint16_t from, uint8_t theirKind) {
	int i = 0;
	while (i < peerCount && peers[i].id != from) {
		++i;
	}
	if (i == peerCount && peerCount < MAX_PEERS) {
		peers[peerCount++].id = from;
	}
	if (i < peerCount) {
		peers[i].kind = theirKind;
		hostRebuild();
	}
}

// ---- Saves ----

// A save going to the other player: the next piece. Each piece names where it goes in the whole, the
// whole's size, where the clock starts and the game.
static void sendSavePiece(void) {
	if (!outgoing.data || !arqLinkSessionOnCable()) {
		return;
	}
	size_t const nameLength = strlen(outgoing.game);
	uint32_t const length = outgoing.size - outgoing.done < SAVE_PIECE ? outgoing.size - outgoing.done : SAVE_PIECE;
	uint8_t message[14 + 255 + SAVE_PIECE] = { ARQ_LINK_SAVE };
	put32(message + 1, outgoing.done);
	put32(message + 5, outgoing.size);
	put32(message + 9, outgoing.saveSize);
	message[13] = (uint8_t) nameLength;
	memcpy(message + 14, outgoing.game, nameLength);
	memcpy(message + 14 + nameLength, outgoing.data + outgoing.done, length);
	arqLinkSessionSend(message, 14 + nameLength + length);
	outgoing.done += length;
	if (outgoing.done == outgoing.size) {
		free(outgoing.data);
		outgoing.data = NULL;
	}
}

// A piece of the other player's save. Pieces come in order; the first starts a new save.
static void receiveSavePiece(const uint8_t* message, size_t size) {
	if (size < 14 || size < 14u + message[13]) {
		return;
	}
	uint32_t const offset = get32(message + 1);
	uint32_t const total = get32(message + 5);
	uint32_t const saveSize = get32(message + 9);
	size_t const nameLength = message[13];
	size_t const length = size - 14 - nameLength;
	if (offset == 0) {
		free(incoming.data);
		incoming.data = total && total <= SAVE_MOST && saveSize <= total ? malloc(total) : NULL;
		incoming.size = total;
		incoming.saveSize = saveSize;
		incoming.done = 0;
		snprintf(incoming.game, sizeof(incoming.game), "%.*s", (int) nameLength, (const char*) message + 14);
	}
	if (!incoming.data || offset != incoming.done || total != incoming.size || length > total - offset) {
		return;
	}
	memcpy(incoming.data + offset, message + 14 + nameLength, length);
	incoming.done += length;
	if (incoming.done == incoming.size) {
		if (hooks && hooks->saveArrived) {
			hooks->saveArrived(incoming.game, incoming.data, incoming.saveSize, incoming.data + incoming.saveSize,
				incoming.size - incoming.saveSize);
		}
		free(incoming.data);
		incoming.data = NULL;
	}
}

bool arqLinkSessionSendSave(const char* game, const void* save, size_t saveSize, const void* clock, size_t clockSize) {
	if (!arqLinkSessionOnCable() || !saveSize || saveSize + clockSize > SAVE_MOST) {
		return false;
	}
	free(outgoing.data);
	outgoing.data = malloc(saveSize + clockSize);
	if (!outgoing.data) {
		return false;
	}
	memcpy(outgoing.data, save, saveSize);
	if (clockSize) {
		memcpy(outgoing.data + saveSize, clock, clockSize);
	}
	outgoing.size = (uint32_t) (saveSize + clockSize);
	outgoing.saveSize = (uint32_t) saveSize;
	outgoing.done = 0;
	snprintf(outgoing.game, sizeof(outgoing.game), "%.255s", game);
	return true;
}

// ---- RetroArch's netpacket interface ----

static void RETRO_CALLCONV receive(const void* buffer, size_t size, uint16_t from) {
	const uint8_t* message = buffer;
	if (size < 2) {
		return;
	}
	switch (message[0]) {
	case ARQ_LINK_HELLO:
		if (state->self == 0) {
			heardHello(from, message[1]);
		}
		break;
	case ARQ_LINK_ROSTER:
		if (from == 0 && message[1] <= 2 && size >= 2u + 2u * message[1]) {
			state->cableCount = message[1];
			for (int i = 0; i < state->cableCount; ++i) {
				state->cable[i] = get16(message + 2 + 2 * i);
			}
			cableChanged();
		}
		break;
	case ARQ_LINK_GONE:
		if (from == 0 && size >= 3 && hooks && hooks->gone) {
			hooks->gone(get16(message + 1));
		}
		break;
	case ARQ_LINK_SAVE:
		if (arqLinkSessionPartner(from)) {
			receiveSavePiece(message, size);
		}
		break;
	default:
		if (hooks && hooks->packet) {
			hooks->packet(message, size, from);
		}
		break;
	}
}

static void RETRO_CALLCONV start(uint16_t id, retro_netpacket_send_t sendFunction, retro_netpacket_poll_receive_t pollFunction) {
	state->send = sendFunction;
	state->poll = pollFunction;
	state->on = true;
	state->self = id;
	peerCount = 0;
	if (hooks && hooks->started) {
		hooks->started();
	}
	hello();
}

static void RETRO_CALLCONV stop(void) {
	free(outgoing.data);
	free(incoming.data);
	outgoing.data = incoming.data = NULL;
	state->on = false;
	state->send = NULL;
	state->poll = NULL;
	state->cableCount = 0;
	if (hooks && hooks->stopped) {
		hooks->stopped();
	}
	cableChanged();
}

// Every frame a piece of a save being sent; every half second the host repeats the cable and a player
// not on it says hello again, since a packet sent while a player is still joining can be lost.
static void RETRO_CALLCONV sessionPoll(void) {
	static unsigned frames;
	if (state->on) {
		sendSavePiece();
		if (hooks && hooks->frame) {
			hooks->frame();
		}
	}
	if (!state->on || ++frames % 30) {
		return;
	}
	if (state->self == 0) {
		hostRebuild();
	} else if (!arqLinkSessionOnCable()) {
		hello();
	}
	if (hooks && hooks->halfSecond) {
		hooks->halfSecond();
	}
}

static void peerRemove(int i) {
	memmove(&peers[i], &peers[i + 1], (peerCount - i - 1) * sizeof(peers[0]));
	--peerCount;
}

// Whether there's room for a player. RetroArch asks after their hello has come, so they may be counted
// already; one it turns away must not stay counted, as it doesn't say they've gone.
static bool RETRO_CALLCONV connected(uint16_t id) {
	unsigned const most = hooks && hooks->players && hooks->players < MAX_PEERS ? hooks->players : MAX_PEERS;
	int at = -1;
	for (int i = 0; i < peerCount; ++i) {
		at = peers[i].id == id ? i : at;
	}
	bool const room = (unsigned) (peerCount - (at >= 0)) < most;
	if (!room && at >= 0) {
		peerRemove(at);
		hostRebuild();
	}
	return room;
}

static void RETRO_CALLCONV disconnected(uint16_t id) {
	for (int i = 0; i < peerCount; ++i) {
		if (peers[i].id == id) {
			peerRemove(i);
			uint8_t message[3] = { ARQ_LINK_GONE };
			put16(message + 1, id);
			arqLinkSessionSend(message, sizeof(message));
			if (hooks && hooks->gone) {
				hooks->gone(id);
			}
			hostRebuild();
			return;
		}
	}
}

void arqLinkSessionOffer(retro_environment_t environment, const struct ArqLinkSession* session_) {
	static struct retro_netpacket_callback callbacks;
	if (session_) {
		hooks = session_;
		callbacks = (struct retro_netpacket_callback) {
			start, receive, stop, sessionPoll, connected, disconnected, session_->protocol,
		};
	}
	environment(RETRO_ENVIRONMENT_SET_NETPACKET_INTERFACE, session_ ? (void*) &callbacks : NULL);
}
