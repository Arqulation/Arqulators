/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// Netplay over TCP, the host in the middle: every message from a player goes to the host, which
// passes it on to the others.
//
// Separate: each device runs its own console, and the core's link cable messages travel as
// RetroArch's netpacket interface carries them; the devices aren't kept in step.
//
// Together: every device runs every console. Each device sends its player's buttons for a frame a
// few frames ahead (the input delay); a frame whose other players' buttons haven't come yet runs
// with their last ones, and when the real ones differ the device goes back to the state saved
// before that frame and runs the frames again. The host sends its state to a player who joins, and
// a check of the state every few seconds; a player whose state differs is sent the host's again.

#include "frontend.h"
#include "app-hooks.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <limits.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include <file/file_path.h>

#ifdef __ANDROID__
#include <jni.h>
#endif

enum {
	PEERS = 4,
	// Frames of buttons kept, and of states for going back.
	RING = 128,
	STATES = 20,
	// How far a device may run past the last frame it has every player's buttons for.
	AHEAD_MOST = 10,
	CHECK_FRAMES = 180,
	CHECKS = 8,
	MESSAGE_MOST = 32 << 20,
	VERSION = 5,
	// A frame's controls in MSG_INPUT: buttons, four stick axes, the touch's x and y, and whether it
	// touches; the keys' five words, and the mouse's x, y and buttons.
	PAD_BYTES = 41,
	WELCOME_BYTES = 13 + PORTS * 4,
};

enum Message {
	MSG_HELLO = 1, // client: version, nickname, core version
	MSG_WELCOME,   // host: mode, your id, the game's name and CRC, options
	MSG_REFUSE,    // host: why
	MSG_READY,     // client, Together: the game and options are the host's
	MSG_STATE,     // host: frame, players, the state; their buttons from then follow
	MSG_PLAYER,    // host: a player joined or left
	MSG_INPUT,     // a player's buttons for frames from one on, and the frame its sender is at
	MSG_CHECK,     // host: a frame and its state's CRC
	MSG_RESYNC,    // client: send me your state
	MSG_PACKET,    // Separate: from, to, data
	MSG_PING,
	MSG_PONG,
	MSG_CANT_JOIN, // client: why it's leaving, a CANT_ reason, and for CANT_GAME the game's name
	MSG_SAVE,      // client, Together: its player, the save's size, its save, then its clock's
	MSG_SAVE_IN,   // host: whether it went in, or why not
	MSG_NAMES,     // host: each device's first player, its players and its name
};

// Why a client can't join a host's session.
enum {
	CANT_FIRMWARE,       // Together: no Nintendo BIOS or boot ROM, the host's being
	CANT_OTHER_FIRMWARE, // Together: another Nintendo BIOS or boot ROM file
	CANT_NO_CARTRIDGE,    // Together: joining with no cartridge
	CANT_GAME,           // Together: not the host's game
};

enum NetMode netMode;
bool netTogether;
char netStatus[256];

// A connection and what's waiting to be read from it and sent on it.
struct Connection {
	int fd;
	// Its players, id to id + count - 1: one for each controller on the device, Together.
	int id;
	int count;
	bool welcomed;
	// A player who can't join, leaving.
	bool turnedAway;
	bool wantsState;
	char nickname[32];
	// When the system was last asked about it, what it had sent again by then, and since when nothing has been answered.
	Uint32 lookedAt, unansweredAt;
	uint32_t sentAgain;
	bool unanswered;
	uint8_t* in;
	size_t inSize, inCap;
	uint8_t* out;
	size_t outSize, outCap;
	// A RetroArch peer (RetroArch's netplay, below): how far its handshake is, the protocol it
	// speaks, whether its states are compressed, the password salt asked of it, and when it was last
	// asked to wait.
	bool ra;
	int raStage;
	uint32_t raProtocol;
	bool raZlib;
	uint32_t raSalt;
	int raStallAt;
};

// A RetroArch connection's stages: its opening words, the names, the password, the cores, (joining) the
// host's game found, the sync, then watching until it plays.
enum { STAGE_HEADER, STAGE_NICK, STAGE_PASSWORD, STAGE_INFO, STAGE_GAME, STAGE_SYNC, STAGE_WATCHING, STAGE_PLAYING };

// The host's listening socket, and its socket for probes from devices looking for hosts.
static int listener = -1, answerer = -1;
// The host's connections to its players, or a client's to the host (connections[0]).
static struct Connection connections[PEERS];
// This device's players, self to self + selfCount - 1, its controllers in order.
static int self, selfCount = 1;
static unsigned pings;

static const struct retro_netpacket_callback* packets;
static bool packetsStarted;

// The options this device had before a session changed them, put back when it ends.
static struct {
	char* key;
	char* value;
} kept[OPTIONS_MAX];
static int keptCount;
// Set while a client loads the host's game, which would otherwise end the session.
static bool loadingForSession;
// The host's welcome, kept while the player chooses their copy of the host's game.
static uint8_t* heldWelcome;
static size_t heldWelcomeSize;
static char heldGame[256];
// Each player's name, as the host tells a device that joined; the host knows its connections'.
static char names[PEERS][32];

struct Check {
	int frame;
	uint32_t crc;
};

static struct {
	bool synced;
	int delay;
	// The next frame to run, and the one running.
	int frame;
	int running;
	// The first frame run with buttons that turned out wrong.
	int redoFrom;
	struct NetPad pads[PEERS][RING];
	struct NetPad used[PEERS][RING];
	// Each player's buttons are known up to a frame, from the frame they joined to the one they left.
	int known[PEERS];
	int joined[PEERS];
	int left[PEERS];
	void* states[STATES];
	int stateFrames[STATES];
	size_t stateSize;
	int nextCheck;
	struct Check hostChecks[CHECKS], ownChecks[CHECKS];
	int hostFrame;
	Uint32 hostFrameAt;
	Uint32 rtt;
	unsigned ticks;
} roll;

// RetroArch's netplay, below, where Together and the session reach it.
static bool raSession(void);
static uint32_t raDevice(int port);
static void raCarry(struct NetPad* pad, uint32_t device);
static void raHostSend(void);
static void raHostCheck(int frame, uint32_t crc);
static void raHostSync(struct Connection* c);
static void raSendState(struct Connection* c, int frame, uint32_t base);
static void raJoinSendOwn(int from, int to);
static void raAskForState(void);
static void raJoinChecks(void);
static void raSendPacket(struct Connection* c, unsigned id, const void* data, size_t size);
static void raHostMode(int first, int frame, bool playing);
static void raStopped(void);
static void raAnswer(void);
static int raHostNext(void);
static bool raWaiting(void);
static void raListen(void);
static void raHostStart(void);

// Messages: a 32-bit length, the type, then what it carries.

static void put16(uint8_t* p, unsigned v) {
	p[0] = (uint8_t) v;
	p[1] = (uint8_t) (v >> 8);
}

static void put32(uint8_t* p, uint32_t v) {
	put16(p, v & 0xFFFF);
	put16(p + 2, v >> 16);
}

static unsigned get16(const uint8_t* p) {
	return p[0] | p[1] << 8;
}

static uint32_t get32(const uint8_t* p) {
	return get16(p) | (uint32_t) get16(p + 2) << 16;
}

// A frame number from the host. Frames index the rings, so one below 0 is refused.
static bool isFrame(const uint8_t* p) {
	return (int) get32(p) >= 0;
}

// Room for need bytes in a connection's buffer, doubling it as often as that takes.
static bool grow(uint8_t** data, size_t* cap, size_t need) {
	if (need <= *cap) {
		return true;
	}
	size_t size = *cap ? *cap : 4096;
	while (size < need) {
		size *= 2;
	}
	uint8_t* bigger = realloc(*data, size);
	if (!bigger) {
		return false;
	}
	*data = bigger;
	*cap = size;
	return true;
}

// Sends what the socket will take now; the rest waits for the next time.
static void flushOne(struct Connection* c) {
	while (c->fd >= 0 && c->outSize) {
		ssize_t const n = send(c->fd, c->out, c->outSize, MSG_NOSIGNAL);
		if (n <= 0) {
			return;
		}
		memmove(c->out, c->out + n, c->outSize - n);
		c->outSize -= n;
	}
}

// Queues a message and sends what it can. Nothing is sent to no connection, one closed, or a
// RetroArch player, which has its own messages.
static void sendTo(struct Connection* c, int type, const void* payload, size_t size) {
	if (!c || c->fd < 0 || c->ra || !grow(&c->out, &c->outCap, c->outSize + 5 + size)) {
		return;
	}
	uint8_t* p = c->out + c->outSize;
	put32(p, (uint32_t) size + 1);
	p[4] = (uint8_t) type;
	if (size) {
		memcpy(p + 5, payload, size);
	}
	c->outSize += 5 + size;
	flushOne(c);
}

// The host's message to every player who has been welcomed but except.
static void sendOthers(int except, int type, const void* payload, size_t size) {
	for (int i = 0; i < PEERS; ++i) {
		if (connections[i].fd >= 0 && connections[i].welcomed && connections[i].id != except) {
			sendTo(&connections[i], type, payload, size);
		}
	}
}

static bool isLocal(int player) {
	return player >= self && player < self + selfCount;
}

static bool owns(const struct Connection* c, int player) {
	return c->fd >= 0 && player >= c->id && player < c->id + c->count;
}

// This device's controllers, a player each: up to the last one connected, at least one, as the
// keyboard plays player 1.
static int localPlayers(void) {
	int count = 1;
	for (int port = 1; port < PORTS; ++port) {
		count = app.pads[port] ? port + 1 : count;
	}
	return count;
}

// "player 2", "players 2 and 3" or "players 2 to 4".
static const char* playersText(int first, int count) {
	static char text[32];
	if (count <= 1) {
		snprintf(text, sizeof(text), "player %d", first + 1);
	} else {
		snprintf(text, sizeof(text), count == 2 ? "players %d and %d" : "players %d to %d", first + 1, first + count);
	}
	return text;
}

static struct Connection* connectionFor(int id) {
	for (int i = 0; i < PEERS; ++i) {
		if (connections[i].fd >= 0 && connections[i].id == id) {
			return &connections[i];
		}
	}
	return NULL;
}

static void closeConnection(struct Connection* c) {
	if (c->fd >= 0) {
		close(c->fd);
	}
	free(c->in);
	free(c->out);
	memset(c, 0, sizeof(*c));
	c->fd = -1;
}

// The netplay menu's status line.
static const char* optionValue(const char* key);

// Link Mode: a core without the option has one console, which the players share, as Off.
static const char* linkValue(void) {
	return optionFind(CORE_KEY("_link_mode")) ? optionValue(CORE_KEY("_link_mode")) : "off";
}

const char* const netLinkNames[] = { "Together", "Separate", "Off" };

static int sessionLink(void) {
	return !netTogether ? LINK_SEPARATE : !strcmp(linkValue(), "off") ? LINK_OFF : LINK_TOGETHER;
}

static void setStatus(void) {
	if (netMode == NET_OFF) {
		netStatus[0] = '\0';
		return;
	}
	int const players = netPlayers();
	const char* const how = netLinkNames[sessionLink()];
	if (netMode == NET_HOSTING) {
		snprintf(netStatus, sizeof(netStatus), players > 1 ? "Hosting, Link Mode %s: %d players" : "Hosting, Link Mode %s, waiting for players", how, players);
	} else if (!connections[0].welcomed) {
		snprintf(netStatus, sizeof(netStatus), "Joining...");
	} else if (connections[0].ra && connections[0].raStage != STAGE_PLAYING) {
		snprintf(netStatus, sizeof(netStatus), "Joining a RetroArch host, Link Mode %s, %u ms", how, (unsigned) roll.rtt);
	} else if (connections[0].ra && !netTogether) {
		snprintf(netStatus, sizeof(netStatus), "On a RetroArch host's link cable, %u ms", (unsigned) roll.rtt);
	} else {
		snprintf(netStatus, sizeof(netStatus), "%s, Link Mode %s, %u ms", playersText(self, selfCount), how, (unsigned) roll.rtt);
		netStatus[0] = 'P';
	}
}

// Options.

// A core option the host's session needs, the device's own value kept to put back after it.
static void setOption(const char* key, const char* value) {
	struct Option* o = optionFind(key);
	if (!o || !strcmp(o->value, value)) {
		return;
	}
	bool keptAlready = false;
	for (int i = 0; i < keptCount; ++i) {
		keptAlready |= !strcmp(kept[i].key, key);
	}
	if (!keptAlready && keptCount < OPTIONS_MAX) {
		kept[keptCount].key = strdup(key);
		kept[keptCount].value = strdup(o->value);
		++keptCount;
	}
	optionSet(o, value);
}

static void restoreOptions(void) {
	for (int i = 0; i < keptCount; ++i) {
		struct Option* o = optionFind(kept[i].key);
		if (o) {
			optionSet(o, kept[i].value);
		}
		free(kept[i].key);
		free(kept[i].value);
	}
	keptCount = 0;
}

static const char* optionValue(const char* key) {
	struct Option* o = optionFind(key);
	return o ? o->value : "";
}

static const char* baseName(const char* path) {
	const char* slash = strrchr(path, '/');
	return slash ? slash + 1 : path;
}

// This device's own save settings and save actions, which a host doesn't choose: they don't change
// how the game runs, only this device's save files.
static bool ownOption(const char* key) {
	const char* const own[] = {
		CORE_KEY("_back_up_save"), CORE_KEY("_load_save"), CORE_KEY("_load_into"), CORE_KEY("_send_save"), CORE_KEY("_receive_into"), CORE_KEY("_keep_progress"), CORE_KEY("_player1_saves"),
		CORE_KEY("_keep_saves"), CORE_KEY("_list_saves"), CORE_KEY("_safe_saves"),
	};
	for (size_t i = 0; i < sizeof(own) / sizeof(*own); ++i) {
		if (!strcmp(key, own[i])) {
			return true;
		}
	}
	return false;
}

// Player 2's game is a path on the host; here it is the game of the same name beside this device's.
static bool localSecondGame(const char* hostValue, const char** value) {
	struct Option* o = optionFind(CORE_KEY("_player2_game"));
	*value = hostValue;
	if (!o || hostValue[0] != '/') {
		return true;
	}
	for (int i = 0; i < o->valueCount; ++i) {
		if (!strcmp(baseName(o->values[i]), baseName(hostValue))) {
			*value = o->values[i];
			return true;
		}
	}
	return false;
}

// The link mode the running game started with, as Link Mode applies on Restart.
static char linkStarted[16];

void netGameStarted(void) {
	snprintf(linkStarted, sizeof(linkStarted), "%s", linkValue());
}

// The link mode a session needs; the game starts again when it started with another.
static bool linkMode(const char* mode) {
	if (!strcmp(linkValue(), mode) && !strcmp(linkStarted, mode)) {
		return false;
	}
	setOption(CORE_KEY("_link_mode"), mode);
	resetGame();
	netGameStarted();
	return true;
}

// The core's link cable (Separate).

// The core's link cable data for player to, or every player: a client's goes through the host. Each
// message carries who it's from and who it's for.
static void packetSend(int flags, const void* buf, size_t len, uint16_t to) {
	static uint8_t message[4 + 65536];
	(void) flags;
	if (len > 65536) {
		return;
	}
	put16(message, (unsigned) self);
	put16(message + 2, to);
	memcpy(message + 4, buf, len);
	if (netMode == NET_JOINED) {
		if (connections[0].ra) {
			raSendPacket(&connections[0], to, buf, len);
		} else {
			sendTo(&connections[0], MSG_PACKET, message, 4 + len);
		}
		return;
	}
	for (int i = 0; i < PEERS; ++i) {
		struct Connection* const c = &connections[i];
		if (c->fd < 0 || !c->welcomed || (to != RETRO_NETPACKET_BROADCAST && c->id != to)) {
			continue;
		}
		if (c->ra) {
			raSendPacket(c, 0, buf, len);
		} else {
			sendTo(c, MSG_PACKET, message, 4 + len);
		}
	}
}

static void pump(void);

// The core asks for what has come: everything read now.
static void packetPoll(void) {
	pump();
}

// The core's netpacket interface; a new one stops the old one's session.
bool netPacketInterface(const struct retro_netpacket_callback* callback) {
	if (packetsStarted && callback != packets) {
		packetsStarted = false;
		if (packets->stop) {
			packets->stop();
		}
	}
	packets = callback;
	return true;
}

// The ports' devices aren't this device's own settings, which are given at the session's end.
static bool portsChanged;

bool netKeepsPorts(void) {
	bool const keeps = netMode != NET_OFF && netTogether;
	portsChanged |= keeps;
	return keeps;
}

// Starts the core's link cable session as this player; false if the core has no link cable.
static bool startPackets(void) {
	if (!packets) {
		return false;
	}
	if (!packetsStarted) {
		packetsStarted = true;
		packets->start((uint16_t) self, packetSend, packetPoll);
	}
	return true;
}

// Together: buttons and states.

// Whether player is in the game at frame.
static bool present(int player, int frame) {
	return frame >= roll.joined[player] && frame < roll.left[player];
}

// A player's buttons for a frame: as known, or the last known ones as a guess, or none while the
// player isn't in the game.
static struct NetPad inputFor(int player, int frame) {
	static const struct NetPad none;
	if (!present(player, frame)) {
		return none;
	}
	if (frame <= roll.known[player]) {
		return roll.pads[player][frame % RING];
	}
	if (roll.known[player] < roll.joined[player]) {
		return none;
	}
	// What was held is taken to be held on; a move is over
	struct NetPad guess = roll.pads[player][roll.known[player] % RING];
	guess.mouse[0] = guess.mouse[1] = 0;
	return guess;
}

static bool samePad(const struct NetPad* a, const struct NetPad* b) {
	return a->buttons == b->buttons && !memcmp(a->sticks, b->sticks, sizeof(a->sticks)) && a->touching == b->touching &&
	       (!a->touching || !memcmp(a->pointer, b->pointer, sizeof(a->pointer))) && !memcmp(a->keys, b->keys, sizeof(a->keys)) &&
	       !memcmp(a->mouse, b->mouse, sizeof(a->mouse)) && a->mouseButtons == b->mouseButtons;
}

static void putPad(uint8_t* p, const struct NetPad* pad) {
	put16(p, pad->buttons);
	for (int i = 0; i < 4; ++i) {
		put16(p + 2 + i * 2, (uint16_t) pad->sticks[i]);
	}
	put16(p + 10, (uint16_t) pad->pointer[0]);
	put16(p + 12, (uint16_t) pad->pointer[1]);
	p[14] = pad->touching;
	for (int i = 0; i < 5; ++i) {
		put32(p + 15 + i * 4, pad->keys[i]);
	}
	put16(p + 35, (uint16_t) pad->mouse[0]);
	put16(p + 37, (uint16_t) pad->mouse[1]);
	put16(p + 39, pad->mouseButtons);
}

static struct NetPad getPad(const uint8_t* p) {
	struct NetPad pad;
	memset(&pad, 0, sizeof(pad));
	pad.buttons = (uint16_t) get16(p);
	for (int i = 0; i < 4; ++i) {
		pad.sticks[i] = (int16_t) get16(p + 2 + i * 2);
	}
	pad.touching = p[14] & 1;
	if (pad.touching) {
		pad.pointer[0] = (int16_t) get16(p + 10);
		pad.pointer[1] = (int16_t) get16(p + 12);
	}
	for (int i = 0; i < 5; ++i) {
		pad.keys[i] = get32(p + 15 + i * 4);
	}
	pad.mouse[0] = (int16_t) get16(p + 35);
	pad.mouse[1] = (int16_t) get16(p + 37);
	pad.mouseButtons = (uint16_t) get16(p + 39);
	return pad;
}

// The last frame every player's buttons are known for.
static int confirmedFrame(void) {
	int frame = INT_MAX;
	for (int p = 0; p < PEERS; ++p) {
		if (roll.joined[p] != INT_MAX && roll.left[p] == INT_MAX) {
			frame = SDL_min(frame, roll.known[p]);
		}
	}
	return frame;
}

// A player's buttons for the frame after the last known. If a frame already run guessed otherwise,
// the frames from it are run again.
static void takeInput(int player, int frame, const struct NetPad* pad) {
	if (player < 0 || player >= PEERS || frame < 0 || frame - 1 != roll.known[player]) {
		return;
	}
	roll.pads[player][frame % RING] = *pad;
	roll.known[player] = frame;
	if (frame < roll.frame && present(player, frame) && !samePad(&roll.used[player][frame % RING], pad)) {
		roll.redoFrom = SDL_min(roll.redoFrom, frame);
	}
}

// The states kept for going back, at the core's state size.
static bool ensureStates(void) {
	size_t const size = retro_serialize_size();
	if (size == roll.stateSize && roll.states[0]) {
		return true;
	}
	for (int i = 0; i < STATES; ++i) {
		free(roll.states[i]);
		roll.states[i] = malloc(size);
		roll.stateFrames[i] = -1;
		if (!roll.states[i]) {
			return false;
		}
	}
	roll.stateSize = size;
	return true;
}

static void freeStates(void) {
	for (int i = 0; i < STATES; ++i) {
		free(roll.states[i]);
		roll.states[i] = NULL;
	}
	roll.stateSize = 0;
}

// A player's buttons for frames from through to, 64 frames to a message, to c or every player, with the
// frame this device is at.
static void sendInputs(int player, int from, int to, struct Connection* c) {
	for (int f = from; f <= to; f += 64) {
		int const count = SDL_min(64, to - f + 1);
		uint8_t message[10 + 64 * PAD_BYTES];
		message[0] = (uint8_t) player;
		put32(message + 1, (uint32_t) f);
		message[5] = (uint8_t) count;
		put32(message + 6, (uint32_t) roll.frame);
		for (int i = 0; i < count; ++i) {
			putPad(message + 10 + i * PAD_BYTES, &roll.pads[player][(f + i) % RING]);
		}
		if (c) {
			sendTo(c, MSG_INPUT, message, 10 + count * PAD_BYTES);
		} else {
			sendOthers(-1, MSG_INPUT, message, 10 + count * PAD_BYTES);
		}
	}
}

// The state at the start of the first frame not every player's buttons are known for, with every
// player's buttons from then on. Made after any frames run again, so the state is right.
static void sendState(struct Connection* c) {
	int frame = SDL_min(confirmedFrame() + 1, roll.frame);
	void* state = roll.states[frame % STATES];
	bool made = false;
	if (frame == roll.frame || roll.stateFrames[frame % STATES] != frame) {
		frame = roll.frame;
		state = malloc(roll.stateSize);
		made = true;
		if (!state || !coreSerialize(state, roll.stateSize)) {
			free(state);
			return;
		}
	}
	size_t const header = 8 + PEERS * 12;
	uLongf packed = compressBound(roll.stateSize);
	uint8_t* message = malloc(header + packed);
	if (message && compress2(message + header, &packed, state, roll.stateSize, 1) == Z_OK) {
		put32(message, (uint32_t) frame);
		put32(message + 4, (uint32_t) roll.stateSize);
		for (int p = 0; p < PEERS; ++p) {
			put32(message + 8 + p * 12, (uint32_t) roll.joined[p]);
			put32(message + 12 + p * 12, (uint32_t) roll.left[p]);
			put32(message + 16 + p * 12, (uint32_t) roll.known[p]);
		}
		sendTo(c, MSG_STATE, message, header + packed);
		for (int p = 0; p < PEERS; ++p) {
			int const first = SDL_max(frame, roll.joined[p]);
			if (!owns(c, p) && roll.joined[p] != INT_MAX && roll.known[p] >= first) {
				sendInputs(p, first, roll.known[p], c);
			}
		}
	}
	free(message);
	if (made) {
		free(state);
	}
}

// The host's state for a frame, and each player's frames in the game: this device starts from there.
static void takeState(const uint8_t* p, size_t size) {
	size_t const header = 8 + PEERS * 12;
	if (size < header || !isFrame(p)) {
		return;
	}
	for (int q = 0; q < PEERS; ++q) {
		if (!isFrame(p + 8 + q * 12) || !isFrame(p + 12 + q * 12)) {
			return;
		}
	}
	int const frame = (int) get32(p);
	uLongf length = get32(p + 4);
	if (!ensureStates() || length != roll.stateSize) {
		osd("Netplay: the host's game differs from this one");
		netStop();
		return;
	}
	void* state = roll.states[frame % STATES];
	keepOwnSave();
	if (uncompress(state, &length, p + header, size - header) != Z_OK || !coreUnserialize(state, roll.stateSize)) {
		osd("Netplay: the host's state didn't load; its " APP_NAME " may be another build");
		netStop();
		return;
	}
	takeHostsSave();
	for (int i = 0; i < STATES; ++i) {
		roll.stateFrames[i] = -1;
	}
	roll.stateFrames[frame % STATES] = frame;
	for (int q = 0; q < PEERS; ++q) {
		roll.joined[q] = (int) get32(p + 8 + q * 12);
		roll.left[q] = (int) get32(p + 12 + q * 12);
		// Their buttons from the frame on follow this message; this device's own are kept.
		if (!isLocal(q) || !roll.synced) {
			roll.known[q] = SDL_max(frame, roll.joined[q]) - 1;
		}
	}
	roll.frame = frame;
	roll.redoFrom = INT_MAX;
	roll.nextCheck = (frame / CHECK_FRAMES + 1) * CHECK_FRAMES;
	memset(roll.hostChecks, 0xFF, sizeof(roll.hostChecks));
	memset(roll.ownChecks, 0xFF, sizeof(roll.ownChecks));
	roll.synced = true;
	setStatus();
}

// Runs the next frame with every player's buttons as known or guessed now.
static void runFrame(int avEnable) {
	int const frame = roll.frame;
	if (coreSerialize(roll.states[frame % STATES], roll.stateSize)) {
		roll.stateFrames[frame % STATES] = frame;
	}
	for (int p = 0; p < PEERS; ++p) {
		roll.used[p][frame % RING] = inputFor(p, frame);
	}
	roll.running = frame;
	int const was = app.avEnable;
	app.avEnable = avEnable;
	retro_run();
	app.avEnable = was;
	++roll.frame;
}

// This device's players' buttons for a frame the input delay ahead, each from its controller, then
// the next frame.
static void advance(int avEnable) {
	bool const toRetroArch = netMode == NET_JOINED && connections[0].ra;
	int const raFrom = selfCount ? roll.known[self] + 1 : 0;
	for (int k = 0; k < selfCount; ++k) {
		int const player = self + k, from = roll.known[player] + 1;
		while (roll.known[player] < roll.frame + roll.delay) {
			int const f = ++roll.known[player];
			memset(&roll.pads[player][f % RING], 0, sizeof(struct NetPad));
			if (f == roll.frame + roll.delay) {
				localPad((unsigned) k, &roll.pads[player][f % RING]);
				if (raSession()) {
					raCarry(&roll.pads[player][f % RING], raDevice(player));
				}
			}
		}
		if (k == selfCount - 1) {
			localPadsTaken();
		}
		if (from <= roll.known[player] && !toRetroArch) {
			sendInputs(player, from, roll.known[player], netMode == NET_JOINED ? &connections[0] : NULL);
		}
	}
	// A RetroArch host takes every player of a device in one message a frame.
	if (toRetroArch && selfCount && raFrom <= roll.known[self]) {
		raJoinSendOwn(raFrom, roll.known[self]);
	}
	runFrame(avEnable);
}

// The host's check and this device's for a frame, when both are in: if they differ, the host's state.
static void checkAgainst(int frame) {
	struct Check const* host = &roll.hostChecks[frame / CHECK_FRAMES % CHECKS];
	struct Check const* own = &roll.ownChecks[frame / CHECK_FRAMES % CHECKS];
	if (host->frame == frame && own->frame == frame && host->crc != own->crc) {
		roll.hostChecks[frame / CHECK_FRAMES % CHECKS].frame = -1;
		osdResync();
		sendTo(&connections[0], MSG_RESYNC, NULL, 0);
	}
}

// Every few seconds, the state at a frame every player's buttons before are known for.
static void checkStates(void) {
	int const frame = roll.nextCheck;
	if (netMode == NET_JOINED && connections[0].ra) {
		raJoinChecks();
		return;
	}
	if (frame >= roll.frame || confirmedFrame() < frame - 1) {
		return;
	}
	roll.nextCheck += CHECK_FRAMES;
	if (roll.stateFrames[frame % STATES] != frame) {
		return;
	}
	uint32_t const crc = (uint32_t) crc32(0, roll.states[frame % STATES], (uInt) roll.stateSize);
	if (netMode == NET_HOSTING) {
		uint8_t message[8];
		put32(message, (uint32_t) frame);
		put32(message + 4, crc);
		sendOthers(-1, MSG_CHECK, message, sizeof(message));
		raHostCheck(frame, crc);
		return;
	}
	roll.ownChecks[frame / CHECK_FRAMES % CHECKS] = (struct Check) { frame, crc };
	checkAgainst(frame);
}

// A player joining, or out of step, gets the host's state.
static void hostSendStates(void) {
	for (int i = 0; i < PEERS; ++i) {
		struct Connection* c = &connections[i];
		// A RetroArch player: its sync once it has said who it is, and the state when it asks, at the
		// frame the next buttons sent are for.
		if (c->fd >= 0 && c->ra && c->raStage == STAGE_SYNC) {
			c->wantsState = false;
			raHostSync(c);
		} else if (c->fd >= 0 && c->ra && c->wantsState && c->raStage >= STAGE_WATCHING) {
			c->wantsState = false;
			raSendState(c, raHostNext(), 0);
		}
		if (c->fd < 0 || c->ra || !c->wantsState) {
			continue;
		}
		c->wantsState = false;
		int const frame = SDL_min(confirmedFrame() + 1, roll.frame);
		for (int id = c->id; id < c->id + c->count; ++id) {
			if (roll.joined[id] == INT_MAX || roll.left[id] != INT_MAX) {
				roll.joined[id] = frame;
				roll.left[id] = INT_MAX;
				roll.known[id] = frame - 1;
				uint8_t message[9] = { (uint8_t) id };
				put32(message + 1, (uint32_t) frame);
				put32(message + 5, INT_MAX);
				sendOthers(c->id, MSG_PLAYER, message, sizeof(message));
			}
		}
		sendState(c);
	}
}

// A frame of Together. The frames run with wrong buttons are run again first, from the state before
// them; with that state gone, a client asks for the host's. Nothing runs while waiting for the host's
// state or too far ahead of every player's buttons.
static void togetherFrame(void) {
	if (!roll.synced) {
		SDL_Delay(2);
		return;
	}
	if (roll.redoFrom < roll.frame) {
		int const to = roll.frame, from = roll.redoFrom;
		roll.redoFrom = INT_MAX;
		if (to - from >= STATES || roll.stateFrames[from % STATES] != from || !coreUnserialize(roll.states[from % STATES], roll.stateSize)) {
			if (netMode == NET_JOINED && connections[0].ra) {
				raAskForState();
			} else if (netMode == NET_JOINED) {
				sendTo(&connections[0], MSG_RESYNC, NULL, 0);
			}
			return;
		}
		roll.frame = from;
		while (roll.frame < to) {
			runFrame(0);
		}
	}
	if (netMode == NET_HOSTING) {
		hostSendStates();
		raHostSend();
	}
	if (roll.frame - confirmedFrame() > AHEAD_MOST || raWaiting()) {
		SDL_Delay(2);
		return;
	}
	// A player keeps in step with the host: a frame more when behind, none every other time when ahead.
	double behind = 0;
	if (netMode == NET_JOINED && roll.hostFrameAt) {
		behind = roll.hostFrame + (SDL_GetTicks() - roll.hostFrameAt + roll.rtt / 2.0) * FRAME_RATE / 1000 - roll.frame;
	}
	if (behind <= -2 && ++roll.ticks % 2) {
		return;
	}
	advance(RETRO_AV_ENABLE_VIDEO | RETRO_AV_ENABLE_AUDIO);
	if (behind >= 2 && roll.frame - confirmedFrame() <= AHEAD_MOST) {
		advance(RETRO_AV_ENABLE_AUDIO);
	}
	checkStates();
	if (netMode == NET_HOSTING) {
		raHostSend();
	}
}

// What a frame's run reads.

static bool withRetroArch(void) {
	return raSession() || (netMode == NET_JOINED && connections[0].ra);
}

// The port a device is read from. RetroArch answers for one a port doesn't have from the first port that does, and its
// players' consoles have to be given the same.
static unsigned readPort(unsigned port, unsigned device) {
	if (!withRetroArch() || (raDevice((int) port) & RETRO_DEVICE_MASK) == device) {
		return port;
	}
	for (int p = 0; p < PEERS; ++p) {
		if ((raDevice(p) & RETRO_DEVICE_MASK) == device) {
			return (unsigned) p;
		}
	}
	return PEERS;
}

uint16_t netInput(unsigned port, unsigned id) {
	(void) id;
	if (!netTogether) {
		return localButtons(port);
	}
	if (port >= PEERS) {
		return 0;
	}
	const struct NetPad* const pad = &roll.used[port][roll.running % RING];
	// There the buttons are the first word of any device
	unsigned const kind = withRetroArch() ? raDevice((int) port) & RETRO_DEVICE_MASK : RETRO_DEVICE_JOYPAD;
	return kind == RETRO_DEVICE_MOUSE ? pad->mouseButtons : kind == RETRO_DEVICE_KEYBOARD ? (uint16_t) pad->keys[0] : pad->buttons;
}

int16_t netStick(unsigned port, unsigned index, unsigned id) {
	if (!netTogether) {
		return localStick(port, index, id);
	}
	port = readPort(port, RETRO_DEVICE_ANALOG);
	return port < PEERS && index < 2 && id < 2 ? roll.used[port][roll.running % RING].sticks[index * 2 + id] : 0;
}

bool netPointer(unsigned port, int* x, int* y) {
	if (!netTogether) {
		return touchPointer(0, x, y);
	}
	if (port >= PEERS || !roll.used[port][roll.running % RING].touching) {
		return false;
	}
	*x = roll.used[port][roll.running % RING].pointer[0];
	*y = roll.used[port][roll.running % RING].pointer[1];
	return true;
}

// Whether the key that opens the core's on-screen keyboard gets to the core from here: that keyboard is the first
// player's, and RetroArch carries keys only for a player who has a keyboard in place of a controller.
bool netCarriesKeyboard(void) {
	return !netRunning() || !netTogether || (!withRetroArch() && netPlayerHere(0));
}

// One keyboard that every player types on: most cores ask the first port for it, whoever that is.
bool netKey(unsigned id) {
	for (unsigned i = 1; i < NET_KEYS; ++i) {
		if (netKeys[i] == id) {
			bool held = false;
			unsigned const only = withRetroArch() ? readPort(0, RETRO_DEVICE_KEYBOARD) : PEERS;
			for (unsigned p = 0; p < PEERS; ++p) {
				held |= (p == only || !withRetroArch()) && roll.used[p][roll.running % RING].keys[i / 32] >> i % 32 & 1;
			}
			return held;
		}
	}
	return false;
}

int16_t netMouse(unsigned port, unsigned id) {
	port = readPort(port, RETRO_DEVICE_MOUSE);
	if (port >= PEERS) {
		return 0;
	}
	const struct NetPad* const pad = &roll.used[port][roll.running % RING];
	return id <= RETRO_DEVICE_ID_MOUSE_Y ? pad->mouse[id] : id < 16 ? pad->mouseButtons >> id & 1 : 0;
}

// The session.

// A new session: no players yet, nothing known.
static void resetSync(void) {
	freeStates();
	memset(&roll, 0, sizeof(roll));
	for (int p = 0; p < PEERS; ++p) {
		roll.joined[p] = INT_MAX;
		roll.left[p] = INT_MAX;
		roll.known[p] = -1;
	}
	roll.redoFrom = INT_MAX;
	roll.delay = settings.inputDelay;
	roll.nextCheck = CHECK_FRAMES;
	memset(roll.hostChecks, 0xFF, sizeof(roll.hostChecks));
	memset(roll.ownChecks, 0xFF, sizeof(roll.ownChecks));
}

// The CRC of a game's file that the core reads itself, as RetroArch has it; 0, unknown, for a disc's image, which would
// take long to read, for one in an archive, and for what else is big.
static uint32_t fileCrc(const char* path) {
	static char known[PATH_SIZE];
	static struct stat then;
	static uint32_t crc;
	static const char* const discs[] = { ".cue", ".ccd", ".mds", ".toc", ".m3u", ".chd", ".iso", ".img", ".pbp", ".gdi", ".cdi", ".ecm", ".cso" };
	const char* const dot = strrchr(baseName(path), '.');
	for (size_t i = 0; dot && i < sizeof(discs) / sizeof(*discs); ++i) {
		if (!strcasecmp(dot, discs[i])) {
			return 0;
		}
	}
	struct stat info;
	if (path_is_compressed_file(path) || stat(path, &info) || !S_ISREG(info.st_mode) || info.st_size > 64 << 20) {
		return 0;
	}
	if (!strcmp(known, path) && then.st_size == info.st_size && then.st_mtime == info.st_mtime) {
		return crc;
	}
	FILE* const f = fopen(path, "rb");
	if (!f) {
		return 0;
	}
	crc = 0;
	uint8_t part[16384];
	for (size_t n; (n = fread(part, 1, sizeof(part), f)) > 0;) {
		crc = (uint32_t) crc32(crc, part, (uInt) n);
	}
	fclose(f);
	snprintf(known, sizeof(known), "%s", path);
	then = info;
	return crc;
}

// The loaded game's CRC, to see that every device has the same game; 0 when it isn't known.
static uint32_t gameCrc(void) {
	return app.gameData ? (uint32_t) crc32(0, app.gameData, (uInt) app.gameSize)
	     : app.loaded && !app.noCartridge ? fileCrc(app.gamePath) : 0;
}

// Whether a host's CRC settles that the loaded game is another: not for a file the core reads itself, which it may
// write to as well (a disk), nor when the host's isn't known.
static bool anotherByCrc(uint32_t crc) {
	return app.gameData && crc && gameCrc() != crc;
}

// How long a file's name is without its extension.
static size_t stemLength(const char* name) {
	const char* const dot = strrchr(name, '.');
	return dot && dot != name ? (size_t) (dot - name) : strlen(name);
}

// Whether the loaded game is the host's: by its CRC, or, when that can't tell, by its name without the extension, since
// a .cue and a .chd may be the same disc. With neither, the player's word for it.
static bool isHostGame(const char* stem, uint32_t crc) {
	if (!app.loaded || anotherByCrc(crc)) {
		return false;
	}
	const char* const own = baseName(app.gamePath);
	uint32_t const ownCrc = gameCrc();
	if (crc && ownCrc == crc) {
		return true;
	}
	return stem[0] ? stemLength(own) == strlen(stem) && !strncmp(own, stem, strlen(stem)) : !crc || !ownCrc;
}

// Together takes up to the core's link players, Off four and Separate two.
static int playersMost(void) {
	switch (sessionLink()) {
	case LINK_TOGETHER:
		return SDL_max(2, SDL_min(PEERS, atoi(optionValue(CORE_KEY("_link_players")))));
	case LINK_OFF:
		return PEERS;
	default:
		return 2;
	}
}

// A listening socket on a port, for IPv4 and IPv6 both when family is AF_INET6.
static int listenOn(int family, int port) {
	int const fd = socket(family, SOCK_STREAM, 0);
	if (fd < 0) {
		return -1;
	}
	int const yes = 1, no = 0;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
	struct sockaddr_in6 any6 = { .sin6_family = AF_INET6, .sin6_port = htons((uint16_t) port), .sin6_addr = IN6ADDR_ANY_INIT };
	struct sockaddr_in any4 = { .sin_family = AF_INET, .sin_port = htons((uint16_t) port), .sin_addr.s_addr = htonl(INADDR_ANY) };
	if (family == AF_INET6) {
		setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &no, sizeof(no));
	}
	bool const bound = family == AF_INET6 ? !bind(fd, (struct sockaddr*) &any6, sizeof(any6)) : !bind(fd, (struct sockaddr*) &any4, sizeof(any4));
	if (!bound || listen(fd, PEERS)) {
		close(fd);
		return -1;
	}
	fcntl(fd, F_SETFL, O_NONBLOCK);
	return fd;
}

// Nonblocking, and without Nagle's delay, as messages are small and wanted at once.
static void useSocket(struct Connection* c, int fd) {
	int const yes = 1;
	setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
	// Asks a quiet connection's other side whether it's there (see wentSilent)
	setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &yes, sizeof(yes));
	int const idle = 5, between = 3, times = 3;
	setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
	setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &between, sizeof(between));
	setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &times, sizeof(times));
	fcntl(fd, F_SETFL, O_NONBLOCK);
	c->fd = fd;
	c->lookedAt = SDL_GetTicks();
}

// Whether the other side has been gone for 15 seconds: a device that lost its power or its network doesn't close its
// connection. Asked of the system about once a second. What it sent again, or asked, and got no answer to at all is what
// counts, since a player whose app is stopped takes nothing in while their system still answers. TCP_USER_TIMEOUT would
// drop that player too, once what they haven't read is as much as their system holds.
static bool wentSilent(struct Connection* c) {
	Uint32 const now = SDL_GetTicks(), since = now - c->lookedAt;
	if (since < 1000) {
		return false;
	}
	struct tcp_info info;
	socklen_t size = sizeof(info);
	memset(&info, 0, sizeof(info));
	if (getsockopt(c->fd, IPPROTO_TCP, TCP_INFO, &info, &size)) {
		return false;
	}
	bool const sentAgain = info.tcpi_total_retrans != c->sentAgain || info.tcpi_probes;
	c->lookedAt = now;
	c->sentAgain = info.tcpi_total_retrans;
	if (c->unanswered && info.tcpi_last_ack_recv < now - c->unansweredAt) {
		c->unanswered = false;
	}
	if (!c->unanswered && sentAgain && info.tcpi_last_ack_recv > since) {
		c->unanswered = true;
		c->unansweredAt = now;
	}
	return c->unanswered && now - c->unansweredAt >= 15000;
}

static int answerOn(void);
static void hearBroadcasts(bool on);

// This device's player for the core, -1 when not in a session.
static void netplayPlayer(int player) {
	if (appHooks.netplayPlayer) {
		appHooks.netplayPlayer(player);
	}
}

// The firmware every device running every console must match: a CRC, 0 for none, and its name.
static uint32_t firmwareCrc(const char** name) {
	*name = "";
	return appHooks.firmwareCrc ? appHooks.firmwareCrc(name) : 0;
}

// Hosts the loaded game, linked as Link Mode says or as given: Together, Separate, or Off for one
// console the players share. The game restarts if it started with another link mode.
bool netHost(const char* link) {
	char mode[16];
	// With no cartridge, Save Manager and single-pak games link Separate.
	snprintf(mode, sizeof(mode), "%s", app.noCartridge ? "separate" : link ? link : linkValue());
	bool const separate = !strcmp(mode, "separate"), oneConsole = !strcmp(mode, "off");
	// Every device runs every console, Together's or Off's one; Separate, each device its own.
	bool const together = !separate;
	netStop();
	if (!app.loaded) {
		return false;
	}
	if (!app.states) {
		osd("Netplay: " APP_NAME " can't save states yet, which netplay needs");
		return false;
	}
	if (!separate && !oneConsole && strcmp(mode, "together")) {
		osd("Netplay: Link Mode can be Off, Together or Separate");
		return false;
	}
	listener = listenOn(AF_INET6, settings.netPort);
	if (listener < 0) {
		listener = listenOn(AF_INET, settings.netPort);
	}
	if (listener < 0) {
		osd("Netplay: can't use port %d", settings.netPort);
		return false;
	}
	netScanStop();
	answerer = answerOn();
	hearBroadcasts(answerer >= 0);
	raListen();
	netTogether = together;
	netMode = NET_HOSTING;
	self = 0;
	netplayPlayer(self);
	resetSync();
	selfCount = together ? SDL_min(localPlayers(), playersMost()) : 1;
	// Off: one console the players share, as Shared Controls says, or everyone's buttons at once.
	if (oneConsole && !strcmp(optionValue(CORE_KEY("_shared_controls")), "off")) {
		setOption(CORE_KEY("_shared_controls"), "everyone");
	}
	if (linkMode(mode) && !app.noCartridge) {
		osd(separate ? "Restarted for the link cable" : oneConsole ? "Restarted with one console, shared" : "Restarted with every player's console");
	}
	if (together) {
		for (int p = 0; p < selfCount; ++p) {
			roll.joined[p] = 0;
		}
		raHostStart();
		if (!ensureStates()) {
			netStop();
			return false;
		}
		roll.synced = true;
	} else if (!startPackets()) {
		osd("Netplay: this game can't use the link cable");
		netStop();
		return false;
	}
	setStatus();
	if (selfCount > 1) {
		osd("Hosting on port %d, this device's controllers as %s", settings.netPort, playersText(self, selfCount));
	} else {
		osd("Hosting on port %d", settings.netPort);
	}
	return true;
}

// Connects to a host, waiting up to five seconds for each address the name has, then says hello. The
// host's welcome does the rest. With no cartridge, the core starts with no game first, for a host on
// Separate to send a single-pak game over the cable.
// A connection to a host: name, name:port, [IPv6 address]:port, or an IPv6 address alone, on port
// when it gives none. -1 when there's no answer.
static int connectTo(const char* address, int defaultPort) {
	char name[256], port[16];
	snprintf(name, sizeof(name), "%s", address);
	snprintf(port, sizeof(port), "%d", defaultPort);
	char* host = name;
	char* colon = strrchr(name, ':');
	if (name[0] == '[') {
		host = name + 1;
		char* end = strchr(name, ']');
		if (end) {
			*end = '\0';
			if (end[1] == ':') {
				snprintf(port, sizeof(port), "%s", end + 2);
			}
		}
	} else if (colon && colon == strchr(name, ':')) {
		*colon = '\0';
		snprintf(port, sizeof(port), "%s", colon + 1);
	}
	struct addrinfo hints = { .ai_socktype = SOCK_STREAM }, *found = NULL;
	if (getaddrinfo(host, port, &hints, &found)) {
		osd("Netplay: can't find %s", host);
		return -1;
	}
	int fd = -1;
	for (struct addrinfo* a = found; a && fd < 0; a = a->ai_next) {
		fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
		if (fd < 0) {
			continue;
		}
		fcntl(fd, F_SETFL, O_NONBLOCK);
		int error = 0;
		socklen_t length = sizeof(error);
		struct pollfd wait = { fd, POLLOUT, 0 };
		if ((connect(fd, a->ai_addr, a->ai_addrlen) && errno != EINPROGRESS) || poll(&wait, 1, 5000) != 1 ||
		    getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) || error) {
			close(fd);
			fd = -1;
		}
	}
	freeaddrinfo(found);
	if (fd < 0) {
		osd("Netplay: no answer from %s", address);
	}
	return fd;
}

bool netJoin(const char* address, bool noCartridge) {
	netStop();
	writeSaves();
	if (noCartridge && !app.noCartridge && !loadNoCartridge()) {
		return false;
	}
	int const fd = connectTo(address, settings.netPort);
	if (fd < 0) {
		return false;
	}
	netScanStop();
	useSocket(&connections[0], fd);
	connections[0].id = 0;
	connections[0].count = 1;
	netMode = NET_JOINED;
	resetSync();
	struct retro_system_info info;
	retro_get_system_info(&info);
	// The version, name, core version, how many players this device's controllers make, and whether
	// it has a game, its own or its cartridge removed.
	uint8_t message[1 + 32 + 64 + 2] = { VERSION };
	snprintf((char*) message + 1, 32, "%s", settings.nickname);
	snprintf((char*) message + 33, 64, "%s", info.library_version);
	message[97] = (uint8_t) localPlayers();
	message[98] = app.loaded;
	sendTo(&connections[0], MSG_HELLO, message, sizeof(message));
	setStatus();
	return true;
}

// Ends the session: the connections close and the options the session changed are put back. Not
// while a client loads the host's game.
void netStop(void) {
	if (loadingForSession || netMode == NET_OFF) {
		return;
	}
	if (packetsStarted) {
		packetsStarted = false;
		if (packets && packets->stop) {
			packets->stop();
		}
	}
	if (netMode == NET_JOINED && appHooks.sessionEnded) {
		appHooks.sessionEnded();
	}
	if (netInHostsGame() && app.loaded) {
		app.hostsGame = true;
		if (!app.closing) {
			if (appHooks.playOn) {
				appHooks.playOn();
			}
			osd("Netplay: the session ended; saves now go to " APP_ID "/Remote");
		}
	}
	for (int i = 0; i < PEERS; ++i) {
		closeConnection(&connections[i]);
	}
	if (listener >= 0) {
		close(listener);
		listener = -1;
	}
	if (answerer >= 0) {
		close(answerer);
		answerer = -1;
		hearBroadcasts(false);
	}
	freeStates();
	raStopped();
	restoreOptions();
	if (portsChanged && app.loaded) {
		portDevicesGive();
	}
	portsChanged = false;
	if (heldWelcome) {
		free(heldWelcome);
		heldWelcome = NULL;
		uiPickGame(NULL, NULL, NULL);
	}
	netMode = NET_OFF;
	netTogether = false;
	selfCount = 1;
	memset(names, 0, sizeof(names));
	netplayPlayer(-1);
	setStatus();
}

// The players in the session, this device's included.
int netPlayers(void) {
	if (netMode == NET_OFF) {
		return 0;
	}
	int count = 1;
	if (netMode == NET_JOINED && netTogether) {
		count = 0;
		for (int p = 0; p < PEERS; ++p) {
			count += roll.joined[p] != INT_MAX && roll.left[p] == INT_MAX;
		}
	} else if (netMode == NET_HOSTING) {
		count = selfCount;
		for (int i = 0; i < PEERS; ++i) {
			count += connections[i].fd >= 0 && connections[i].welcomed ? connections[i].count : 0;
		}
	}
	return count;
}

bool netRunning(void) {
	return netMode != NET_OFF;
}

bool netOwnAddress(char out[64]) {
	struct ifaddrs* interfaces;
	bool found = false;
	if (getifaddrs(&interfaces)) {
		return false;
	}
	for (struct ifaddrs* i = interfaces; i && !found; i = i->ifa_next) {
		if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_UP) && !(i->ifa_flags & IFF_LOOPBACK)) {
			char ip[INET_ADDRSTRLEN];
			inet_ntop(AF_INET, &((struct sockaddr_in*) i->ifa_addr)->sin_addr, ip, sizeof(ip));
			snprintf(out, 64, "%s:%d", ip, settings.netPort);
			found = true;
		}
	}
	freeifaddrs(interfaces);
	return found;
}

bool netInHostsGame(void) {
	return netMode == NET_JOINED && netTogether && roll.synced;
}

bool netRollingBack(void) {
	return netMode != NET_OFF && netTogether;
}

// The host.

const char* netPlayerName(int player) {
	if (netMode == NET_OFF || player < 0 || player >= PEERS) {
		return NULL;
	}
	if (netMode == NET_JOINED) {
		return names[player][0] ? names[player] : NULL;
	}
	if (isLocal(player)) {
		return settings.nickname;
	}
	for (int i = 0; i < PEERS; ++i) {
		if (connections[i].welcomed && owns(&connections[i], player)) {
			return connections[i].nickname;
		}
	}
	return NULL;
}

bool netPlayerHere(int player) {
	return netMode != NET_OFF && isLocal(player);
}

// Every device's players' names, to every device, as one joins or leaves.
static void sendNames(void) {
	uint8_t message[1 + (PEERS + 1) * 34];
	int count = 0;
	uint8_t* at = message + 1;
	for (int i = -1; i < PEERS; ++i) {
		struct Connection const* c = i < 0 ? NULL : &connections[i];
		if (c && (c->fd < 0 || !c->welcomed)) {
			continue;
		}
		at[0] = (uint8_t) (c ? c->id : self);
		at[1] = (uint8_t) (c ? c->count : selfCount);
		snprintf((char*) at + 2, 32, "%.31s", c ? c->nickname : settings.nickname);
		at += 34;
		++count;
	}
	message[0] = (uint8_t) count;
	sendOthers(-1, MSG_NAMES, message, (size_t) (at - message));
}

// An option as the session has it.
static const char* sessionValue(const char* key, const char* value) {
	return appHooks.sessionValue ? appHooks.sessionValue(key, value) : value;
}

// Tells a player why they can't join, then closes the connection.
static void refuse(struct Connection* c, const char* why) {
	sendTo(c, MSG_REFUSE, why, strlen(why) + 1);
	closeConnection(c);
}

// The lowest player number not taken, or -1 when the game is full.
static bool taken(int id) {
	for (int i = 0; i < PEERS; ++i) {
		if (owns(&connections[i], id)) {
			return true;
		}
	}
	return isLocal(id);
}

// The lowest player number not taken, and how many free ones run on from it, up to wanted; -1 when
// the game is full.
static int freePlayers(int wanted, int* count) {
	int const most = playersMost();
	for (int id = 0; id < most; ++id) {
		if (!taken(id)) {
			*count = 1;
			while (*count < wanted && id + *count < most && !taken(id + *count)) {
				++*count;
			}
			return id;
		}
	}
	return -1;
}

// A player's hello: the same arqGBA version is needed, and room in the game. The welcome carries
// everything the player needs to play the host's game as the host has it.
static void hostHello(struct Connection* c, const uint8_t* p, size_t size) {
	struct retro_system_info info;
	retro_get_system_info(&info);
	if (size < 97 || p[0] != VERSION || strncmp((const char*) p + 33, info.library_version, 63)) {
		refuse(c, "The host runs another version of " APP_NAME);
		return;
	}
	// Separate, each device plays its own game.
	if (!netTogether && size >= 99 && !p[98]) {
		osd("Netplay: %.31s can't join: on Link Mode Separate they need a game loaded", (const char*) p + 1);
		refuse(c, "The host is on Link Mode Separate: load your own game, or set Your Cartridge to Removed");
		return;
	}
	// Together, a player for each of the device's controllers, as many as there's room for.
	int const wanted = netTogether && size >= 98 ? SDL_max(1, SDL_min(PEERS, p[97])) : 1;
	int count = 0;
	int const id = freePlayers(wanted, &count);
	if (id < 0 || (!netTogether && packets && packets->connected && !packets->connected((uint16_t) id))) {
		refuse(c, "The game is full");
		return;
	}
	c->id = id;
	c->count = count;
	snprintf(c->nickname, sizeof(c->nickname), "%.31s", (const char*) p + 1);
	// Mode, first player, the number of options, the game's CRC, the firmware's CRC, how many players,
	// each port's device, and the game's name, then each option's key and value.
	size_t length = WELCOME_BYTES + strlen(baseName(app.gamePath)) + 1;
	for (int i = 0; i < optionCount; ++i) {
		length += strlen(options[i].key) + strlen(sessionValue(options[i].key, options[i].value)) + 2;
	}
	uint8_t* message = malloc(length);
	if (!message) {
		refuse(c, "The host is out of memory");
		return;
	}
	message[0] = netTogether;
	message[1] = (uint8_t) id;
	put16(message + 2, (unsigned) optionCount);
	put32(message + 4, gameCrc());
	const char* firmware;
	put32(message + 8, firmwareCrc(&firmware));
	message[12] = (uint8_t) count;
	for (int port = 0; port < PORTS; ++port) {
		put32(message + 13 + port * 4, portDeviceGiven((unsigned) port));
	}
	char* at = (char*) message + WELCOME_BYTES;
	at += sprintf(at, "%s", baseName(app.gamePath)) + 1;
	for (int i = 0; i < optionCount; ++i) {
		at += sprintf(at, "%s", options[i].key) + 1;
		at += sprintf(at, "%s", sessionValue(options[i].key, options[i].value)) + 1;
	}
	c->welcomed = true;
	sendTo(c, MSG_WELCOME, message, length);
	free(message);
	sendNames();
	// Together, a player has joined once their firmware is the host's and they're ready.
	if (!netTogether) {
		osd("%s joined", c->nickname);
	}
	setStatus();
}

// A player's connection closed: the others are told, Together from the frame after their last
// buttons.
static void playerGone(struct Connection* c) {
	int const id = c->id, count = c->count;
	bool const welcomed = c->welcomed;
	bool const turnedAway = c->turnedAway;
	char name[32];
	snprintf(name, sizeof(name), "%s", c->nickname);
	closeConnection(c);
	if (!welcomed) {
		return;
	}
	if (!turnedAway) {
		osd("%s left", name);
	}
	sendNames();
	if (netTogether) {
		for (int q = id; q < id + count; ++q) {
			if (roll.joined[q] != INT_MAX && roll.left[q] == INT_MAX) {
				roll.left[q] = roll.known[q] + 1;
				uint8_t message[9] = { (uint8_t) q };
				put32(message + 1, (uint32_t) roll.joined[q]);
				put32(message + 5, (uint32_t) roll.left[q]);
				sendOthers(id, MSG_PLAYER, message, sizeof(message));
			}
		}
	} else if (packets && packets->disconnected) {
		packets->disconnected((uint16_t) id);
		raHostMode(id, 0, false);
	}
	setStatus();
}

// A client.

// Tells the host why this device can't join, before it leaves.
static void cantJoin(int why, const char* game) {
	uint8_t message[1 + 256] = { (uint8_t) why };
	size_t const length = game ? strnlen(game, 255) : 0;
	memcpy(message + 1, game ? game : "", length);
	sendTo(&connections[0], MSG_CANT_JOIN, message, 1 + length);
}

// A file found by the host's name for its game, or chosen by the player. The host gives a file's name, never a path.
static bool tryHostGame(const char* path, uint32_t crc) {
	loadingForSession = true;
	bool const loaded = access(path, R_OK) == 0 && loadGame(path);
	loadingForSession = false;
	return loaded && !anotherByCrc(crc);
}

// The host's game by its name in a folder, or in its subfolders depth levels down.
static bool findHostGame(const char* folder, const char* name, uint32_t crc, int depth) {
	char path[FILE_SIZE];
	if (!folder[0]) {
		return false;
	}
	snprintf(path, sizeof(path), "%s/%s", folder, name);
	if (tryHostGame(path, crc)) {
		return true;
	}
	DIR* const entries = depth > 0 ? opendir(folder) : NULL;
	struct dirent* entry;
	bool found = false;
	while (entries && !found && (entry = readdir(entries))) {
		struct stat info;
		snprintf(path, sizeof(path), "%s/%s", folder, entry->d_name);
		bool const folderHere = entry->d_type == DT_DIR || (entry->d_type == DT_UNKNOWN && !stat(path, &info) && S_ISDIR(info.st_mode));
		found = entry->d_name[0] != '.' && folderHere && findHostGame(path, name, crc, depth - 1);
	}
	if (entries) {
		closedir(entries);
	}
	return found;
}

// The same by its name without the extension, as RetroArch names it.
static bool findHostStem(const char* folder, const char* stem, uint32_t crc, int depth) {
	DIR* const entries = folder[0] ? opendir(folder) : NULL;
	struct dirent* entry;
	bool found = false;
	while (entries && !found && (entry = readdir(entries))) {
		char path[FILE_SIZE];
		snprintf(path, sizeof(path), "%s/%s", folder, entry->d_name);
		const char* const dot = strrchr(entry->d_name, '.');
		size_t const length = dot ? (size_t) (dot - entry->d_name) : strlen(entry->d_name);
		struct stat info;
		bool const isFolder = entry->d_type == DT_DIR || (entry->d_type == DT_UNKNOWN && !stat(path, &info) && S_ISDIR(info.st_mode));
		if (entry->d_name[0] == '.') {
			continue;
		}
		if (isFolder) {
			found = depth > 0 && findHostStem(path, stem, crc, depth - 1);
		} else if (length == strlen(stem) && !strncmp(entry->d_name, stem, length) && uiGameFile(entry->d_name)) {
			found = tryHostGame(path, crc);
		}
	}
	if (entries) {
		closedir(entries);
	}
	return found;
}

static void clientWelcome(const uint8_t* p, size_t size);

// The player chose this device's copy of the host's game, whatever its name.
static bool pickedGame;

// A file chosen as the host's game: the welcome goes on if it is.
static bool pickedHostGame(const char* path) {
	if (!tryHostGame(path, get32(heldWelcome + 4))) {
		osd("Netplay: that isn't %s, the host's game", heldGame);
		return false;
	}
	uint8_t* const welcome = heldWelcome;
	heldWelcome = NULL;
	pickedGame = true;
	clientWelcome(welcome, heldWelcomeSize);
	pickedGame = false;
	free(welcome);
	return true;
}

// Leaving the game list without the host's game: the player can't join.
static void heldWelcomeLeft(void) {
	if (heldWelcome && !uiPickingGame()) {
		cantJoin(CANT_GAME, heldGame);
		osd("Netplay: you need %s to join", heldGame);
		netStop();
	}
}

// Looks for the host's game beside this device's game, in the game list's folder, the systems' folders, or the Games
// folder and its subfolders.
static bool searchHostGame(bool (*find)(const char*, const char*, uint32_t, int), const char* beside, const char* name, uint32_t crc) {
	bool found = find(beside, name, crc, 0) || find(settings.directory, name, crc, 0);
	for (int c = 0; c < CONSOLES && !found; ++c) {
		found = find(consoleDirectories[c], name, crc, 1);
	}
	return found || find(gamesDirectory, name, crc, 2);
}

// The host's game by its file's name, if that's known, or by its name without the extension. For a core that's given its
// game's data, the CRC has to be the host's too.
static bool loadHostGame(const char* name, const char* stem, uint32_t crc) {
	// (a host gives a name, never a path)
	if (strchr(stem, '/') || (name && strchr(name, '/'))) {
		return false;
	}
	char own[PATH_SIZE], beside[PATH_SIZE];
	snprintf(own, sizeof(own), "%s", app.loaded ? app.gamePath : "");
	snprintf(beside, sizeof(beside), "%s", app.gamePath);
	char* const slash = strrchr(beside, '/');
	*(slash ? slash : beside) = '\0';
	bool const found = (name && name[0] && searchHostGame(findHostGame, beside, name, crc)) ||
	                   (stem[0] && searchHostGame(findHostStem, beside, stem, crc));
	// None was the host's: this device's own game again, not a file of that name it tried.
	if (!found && app.loaded && strcmp(app.gamePath, own)) {
		loadingForSession = true;
		if (!*own || !loadGame(own)) {
			unloadGame();
		}
		loadingForSession = false;
	}
	return found;
}

// The text at *at, moving *at past it; NULL if it doesn't end before end.
static const char* takeText(const char** at, const char* end) {
	const char* const text = *at;
	size_t const length = strnlen(text, (size_t) (end - text));
	if (length == (size_t) (end - text)) {
		return NULL;
	}
	*at = text + length + 1;
	return text;
}

// The host's welcome. Together, the host's game is loaded if this device's isn't the same, and the
// host's options are taken; the host's state follows. Separate, the link cable starts.
static void clientWelcome(const uint8_t* p, size_t size) {
	const char* const end = (const char*) p + size;
	const char* at = (const char*) p + WELCOME_BYTES;
	const char* const game = size >= WELCOME_BYTES ? takeText(&at, end) : NULL;
	if (!game || p[1] >= PEERS) {
		return;
	}
	netTogether = p[0];
	self = p[1];
	selfCount = netTogether ? SDL_max(1, SDL_min(PEERS - self, p[12])) : 1;
	netplayPlayer(self);
	// Every device runs every console in Together and Off, so each needs the game.
	if (netTogether && app.noCartridge) {
		cantJoin(CANT_NO_CARTRIDGE, NULL);
		osd("Netplay: joining with your cartridge removed needs a host on Link Mode Separate");
		netStop();
		return;
	}
	char stem[NAME_SIZE];
	snprintf(stem, sizeof(stem), "%.*s", (int) stemLength(game), game);
	if (netTogether && !pickedGame && !isHostGame(stem, get32(p + 4)) && !loadHostGame(game, stem, get32(p + 4))) {
		// Not found by its name: the player can choose their copy, under another name.
		heldWelcome = malloc(size);
		if (heldWelcome) {
			memcpy(heldWelcome, p, size);
			heldWelcomeSize = size;
			snprintf(heldGame, sizeof(heldGame), "%s", game);
			osd("Netplay: %s isn't in your folders by that name: choose your copy", game);
			uiPickGame("Choose Your Copy", game, pickedHostGame);
			return;
		}
		cantJoin(CANT_GAME, game);
		osd("Netplay: you need %s to join", game);
		netStop();
		return;
	}
	for (unsigned i = 0; i < get16(p + 2) && netTogether; ++i) {
		const char* const key = takeText(&at, end);
		const char* value = key ? takeText(&at, end) : NULL;
		if (!value) {
			break;
		}
		if (ownOption(key)) {
			continue;
		}
		if (!strcmp(key, CORE_KEY("_player2_game")) && !localSecondGame(value, &value)) {
			osd("Netplay: you need %s beside your game", baseName(value));
			netStop();
			return;
		}
		setOption(key, value);
	}
	connections[0].welcomed = true;
	if (netTogether) {
		// The host's devices, in this device's core too
		for (unsigned port = 0; port < PORTS; ++port) {
			unsigned const device = get32(p + 13 + port * 4);
			if (device != portDeviceGiven(port)) {
				retro_set_controller_port_device(port, device);
				portsChanged = true;
			}
		}
		resetGame();
		netGameStarted();
		// Every device runs every console, so on the same firmware: the host's Nintendo BIOS or boot
		// ROM must be in this device's system folder too. It is never sent.
		const char* firmware;
		uint32_t const own = firmwareCrc(&firmware);
		if (own != get32(p + 8)) {
			bool const other = own != 0;
			cantJoin(other ? CANT_OTHER_FIRMWARE : CANT_FIRMWARE, NULL);
			if (other) {
				osd("Netplay: the host's Nintendo %s isn't the same file as yours. Both can switch to " APP_NAME "'s in Core > System",
				    firmware);
			} else {
				osd("Netplay: the host plays with Nintendo's %s, which you don't have. The host can switch to " APP_NAME "'s in Core > System",
				    firmware);
			}
			netStop();
			return;
		}
		sendTo(&connections[0], MSG_READY, NULL, 0);
		if (selfCount < localPlayers()) {
			osd("Joined as %s; the game had no room for your other controllers", playersText(self, selfCount));
		} else {
			osd("Joined as %s", playersText(self, selfCount));
		}
	} else {
		if (linkMode("separate") && !app.noCartridge) {
			osd("Restarted for the link cable");
		}
		if (!startPackets()) {
			osd("Netplay: this game can't use the link cable");
			netStop();
			return;
		}
		osd(app.noCartridge ? "Joined" : "Joined the link cable");
	}
	setStatus();
}

// Send My Save: a joining player's own save of the game, put in their console on the host, which
// restarts it; every device then takes the host's state, the states from before gone.
bool netCanSendSave(void) {
	return netMode == NET_JOINED && !connections[0].ra && sessionLink() == LINK_TOGETHER && roll.synced;
}

void netSendSave(void) {
	char file[FILE_SIZE], rtcFile[FILE_SIZE];
	size_t size, rtcSize;
	savePath(file, "srm");
	savePath(rtcFile, "rtc");
	uint8_t* save = readFile(file, &size);
	uint8_t* rtc = readFile(rtcFile, &rtcSize);
	uint8_t* message = save ? malloc(5 + size + rtcSize) : NULL;
	if (!save) {
		osd("Netplay: you have no save of this game to send");
	} else if (message && netCanSendSave()) {
		message[0] = (uint8_t) self;
		put32(message + 1, (uint32_t) size);
		memcpy(message + 5, save, size);
		if (rtc) {
			memcpy(message + 5 + size, rtc, rtcSize);
		}
		sendTo(&connections[0], MSG_SAVE, message, 5 + size + rtcSize);
		osd("Netplay: sending your save...");
	}
	free(message);
	free(rtc);
	free(save);
}

static void hostTakeSave(struct Connection* c, const uint8_t* p, size_t size) {
	int const player = p[0];
	size_t const saveSize = get32(p + 1);
	const char* why = sessionLink() != LINK_TOGETHER ? "the host isn't on Link Mode Together"
	                  : !appHooks.takeSave           ? "the host's emulator takes no saves"
	                                                 : appHooks.takeSave(player, p + 5, saveSize, p + 5 + saveSize, size - 5 - saveSize);
	uint8_t answer[128] = { why == NULL };
	snprintf((char*) answer + 1, sizeof(answer) - 1, "%s", why ? why : "");
	sendTo(c, MSG_SAVE_IN, answer, 2 + strlen((const char*) answer + 1));
	if (why) {
		osd("Netplay: player %d's save couldn't be loaded: %s", player + 1, why);
		return;
	}
	for (int i = 0; i < STATES; ++i) {
		roll.stateFrames[i] = -1;
	}
	for (int i = 0; i < PEERS; ++i) {
		struct Connection* const other = &connections[i];
		other->wantsState |= other->fd >= 0 && roll.joined[other->id] != INT_MAX && roll.left[other->id] == INT_MAX;
	}
	osd("Netplay: player %d sent their save; their console restarted with it", player + 1);
}

// RetroArch's netplay.
//
// The same sessions in RetroArch's own protocol (docs/NETPLAY-RETROARCH.md), so a RetroArch running
// this core can join this device's session, or this device a RetroArch's. Its messages are a 32-bit
// command and a 32-bit size, both big-endian, then what the command carries; a connection opens with
// six 32-bit words instead. A host tells a RetroArch player from one of this app's by those first four
// bytes, "RANP". Hosting, RetroArch's frames are the session's own; joining a RetroArch host, frame 0
// here is the frame the host sent its sync at.

#define RA_SYNC_PAUSED (1u << 31)
#define RA_MODE_YOU (1u << 31)
#define RA_MODE_PLAYING (1u << 30)
#define RA_BROADCAST 0xFFFFu

enum {
	RA_MAGIC = 0x52414E50,  // "RANP"
	RA_FULL = 0x46554C4C,   // "FULL": a host with no room
	RA_POKE = 0x504F4B45,   // "POKE": a client asking only who the host is
	RA_DENY = 0x44454E59,   // "DENY": a client the host turns away
	RA_QUERY = 0x52414E51,  // "RANQ": a probe for hosts on the local network
	RA_ANSWER = 0x52414E53, // "RANS": a host's answer to one
	RA_PORT = 55435,
	// The protocols spoken, 5 to 8: 6 added chat, pings and the host's settings; 7 states in a
	// container (taken, never sent: a state on its own is still loaded); 8 a joypad port carried as
	// analog, sticks and all, and a lockstep host's state for a frame already under way.
	RA_PROTOCOL = 8,
	RA_PROTOCOL_LOW = 5,
	RA_ANALOG_JOYPAD = 1 << 30,
	RA_DEVICES = 16,
	RA_CLIENTS = 32,
	RA_NAME = 32,
	RA_HEADER_SIZE = 24,
	// INFO: the game's CRC, the core's name and its version.
	RA_INFO_SIZE = 4 + 2 * RA_NAME,
	// SYNC up to the save: the frame, the client, each port's device, share mode and clients, the name.
	RA_SYNC_SIZE = 8 + RA_DEVICES * 4 + RA_DEVICES + RA_DEVICES * 4 + RA_NAME,
	// MODE: the frame, the mode and client, the devices, each port's share mode, the name.
	RA_MODE_SIZE = 12 + RA_DEVICES + RA_NAME,
	// A discovery answer: the tag, the game's CRC, the port, whether there's a password, then the
	// host's name, frontend, core, core version and RetroArch version, its game and subsystem.
	RA_AD_SIZE = 16 + 5 * RA_NAME + 2 * 256,
	// How often, in frames, a host may ask a player that runs ahead to wait.
	RA_STALL_EVERY = 120,
};

enum RaCommand {
	RA_NAK = 0x0001,
	RA_DISCONNECT = 0x0002,
	RA_INPUT = 0x0003,
	RA_NOINPUT = 0x0004,
	RA_NICK = 0x0020,
	RA_PASSWORD = 0x0021,
	RA_INFO = 0x0022,
	RA_SYNC = 0x0023,
	RA_SPECTATE = 0x0024,
	RA_PLAY = 0x0025,
	RA_MODE = 0x0026,
	RA_MODE_REFUSED = 0x0027,
	RA_CRC = 0x0040,
	RA_REQUEST_SAVESTATE = 0x0041,
	RA_LOAD_SAVESTATE = 0x0042,
	RA_PAUSE = 0x0043,
	RA_RESUME = 0x0044,
	RA_STALL = 0x0045,
	RA_RESET = 0x0046,
	RA_NETPACKET = 0x0048,
	RA_CHAT = 0x1000,
	RA_PING_REQUEST = 0x1100,
	RA_PING_RESPONSE = 0x1101,
	RA_ALLOW_PAUSING = 0x2000,
	RA_INPUT_LATENCY = 0x2001,
};

// Why a host turns down a request to play.
enum { RA_REFUSED_OTHER, RA_REFUSED_UNPRIVILEGED, RA_REFUSED_NO_SLOTS, RA_REFUSED_TOO_FAST, RA_REFUSED_NOT_AVAILABLE };

// How several players on one port are merged, a RetroArch host's choice.
enum { RA_SHARE_DIGITAL = 0x1C, RA_SHARE_XOR = 0x08, RA_SHARE_VOTE = 0x0C, RA_SHARE_ANALOG = 0xE0, RA_SHARE_AVERAGE = 0x40 };

// Hosting RetroArch players: each is a group of players, numbered as RetroArch numbers its clients
// by its first player, with this host 0. The frames before next have been sent to every RetroArch
// player in the session: the host's buttons and every other player's for each, which are sent only
// once every player's buttons for the frame are known.
static struct {
	int next;
	// By a group's first player: its players (0 for none), the frames its joining and leaving were
	// told at, and its name.
	int members[PEERS];
	int told[PEERS], toldLeft[PEERS];
	char nick[PEERS][32];
} raHost;

// Joining a RetroArch host: what the host said in its sync, its players' devices, and each client's
// buttons by port, which go into the session's buttons once every client on a port has sent them.
static struct {
	uint32_t base;
	int client;
	uint32_t devices[RA_DEVICES];
	uint8_t shares[RA_DEVICES];
	uint32_t deviceClients[RA_DEVICES];
	uint32_t clientDevices[RA_CLIENTS];
	int clientNext[RA_CLIENTS];
	struct NetPad raw[RA_CLIENTS][PEERS][RING];
	// The host's next frame, as its buttons (or its NOINPUT) come.
	int serverNext;
	int latencyMin, latencyMax;
	bool paused;
	int stall;
	// The host's checks still to compare, and the frame of the last state it sent.
	struct Check checks[CHECKS];
	int loadFrame;
	int loads;
	bool askedForState;
	uint32_t hostCrc;
	char hostNick[32];
	// The ports whose device the host's sync changed, put back after.
	Uint32 pingAt;
	// From the Join list: the host's game, as RetroArch names it (no extension), to find it by.
	char game[256];
	bool pickingGame;
} raJoin;

// RetroArch's listening socket (its usual port, as well as this app's), and its discovery socket.
static int raListener = -1, raAnswerer = -1;

static void putBe32(uint8_t* p, uint32_t v) {
	p[0] = (uint8_t) (v >> 24);
	p[1] = (uint8_t) (v >> 16);
	p[2] = (uint8_t) (v >> 8);
	p[3] = (uint8_t) v;
}

static uint32_t getBe32(const uint8_t* p) {
	return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3];
}

// Bytes queued for a RetroArch connection, sent as the socket takes them.
static bool raQueue(struct Connection* c, const void* data, size_t size) {
	if (c->fd < 0 || !grow(&c->out, &c->outCap, c->outSize + size)) {
		return false;
	}
	memcpy(c->out + c->outSize, data, size);
	c->outSize += size;
	return true;
}

static void raSend(struct Connection* c, uint32_t command, const void* payload, size_t size) {
	uint8_t head[8];
	putBe32(head, command);
	putBe32(head + 4, (uint32_t) size);
	if (raQueue(c, head, sizeof(head)) && (!size || raQueue(c, payload, size))) {
		flushOne(c);
	}
}

static void raSend32(struct Connection* c, uint32_t command, uint32_t value) {
	uint8_t payload[4];
	putBe32(payload, value);
	raSend(c, command, payload, sizeof(payload));
}

// The six words a connection opens with: the tag, this machine's byte order and type sizes, zlib for
// states, the host's password salt (or a client's highest protocol), the protocol, and RetroArch's
// version hash, which isn't this app's to give.
static void raSendHeader(struct Connection* c, uint32_t magic, uint32_t salt, uint32_t protocol) {
	uint8_t header[RA_HEADER_SIZE];
	putBe32(header, magic);
	putBe32(header + 4, (uint32_t) (SDL_BYTEORDER == SDL_BIG_ENDIAN) << 30 | (uint32_t) sizeof(size_t) << 15 | (uint32_t) sizeof(long));
	putBe32(header + 8, 1);
	putBe32(header + 12, salt);
	putBe32(header + 16, protocol);
	putBe32(header + 20, 0);
	if (raQueue(c, header, sizeof(header))) {
		flushOne(c);
	}
}

static bool raSynced(const struct Connection* c) {
	return c->fd >= 0 && c->ra && c->raStage >= STAGE_WATCHING;
}

// A RetroArch player is in this host's session, or this device joined a RetroArch host.
static bool raSession(void) {
	for (int i = 0; i < PEERS; ++i) {
		if (connections[i].fd >= 0 && connections[i].ra) {
			return true;
		}
	}
	return false;
}

// A host's player of this app is in the session.
static bool ownPlayersHere(void) {
	for (int i = 0; i < PEERS; ++i) {
		if (connections[i].fd >= 0 && !connections[i].ra && connections[i].welcomed) {
			return true;
		}
	}
	return false;
}

// The device in each port, as RetroArch's INPUT carries it: a port the host doesn't use has none.
static uint32_t raDevice(int port) {
	if (netMode == NET_JOINED) {
		return port >= 0 && port < RA_DEVICES ? raJoin.devices[port] : RETRO_DEVICE_NONE;
	}
	return port >= 0 && port < PORTS ? portDeviceGiven((unsigned) port) : RETRO_DEVICE_NONE;
}

// The 32-bit words a device takes in INPUT, by its class.
static int raWords(uint32_t device) {
	switch (device & RETRO_DEVICE_MASK) {
	case RETRO_DEVICE_JOYPAD:
		return 1;
	case RETRO_DEVICE_MOUSE:
	case RETRO_DEVICE_LIGHTGUN:
		return 2;
	case RETRO_DEVICE_ANALOG:
		return 3;
	case RETRO_DEVICE_KEYBOARD:
		return 5;
	default:
		return 0;
	}
}

// What RetroArch carries of a player's controls in a port: the buttons, the sticks only for an analog
// device, the keys for a keyboard, the mouse for a mouse, and no touch.
static void raCarry(struct NetPad* pad, uint32_t device) {
	unsigned const kind = device & RETRO_DEVICE_MASK;
	if (kind != RETRO_DEVICE_JOYPAD && kind != RETRO_DEVICE_ANALOG) {
		pad->buttons = 0;
	}
	if (kind != RETRO_DEVICE_ANALOG) {
		memset(pad->sticks, 0, sizeof(pad->sticks));
	}
	pad->touching = false;
	pad->pointer[0] = pad->pointer[1] = 0;
	if (kind != RETRO_DEVICE_KEYBOARD) {
		memset(pad->keys, 0, sizeof(pad->keys));
	}
	if (kind != RETRO_DEVICE_MOUSE) {
		pad->mouse[0] = pad->mouse[1] = 0;
		pad->mouseButtons = 0;
	}
}

// A pad as a device's words: the buttons first, then for an analog device each stick's x and y; a mouse's buttons, then its moves;
// a keyboard's keys.
static size_t raPutPad(uint8_t* p, uint32_t device, const struct NetPad* pad) {
	int const words = raWords(device);
	unsigned const kind = device & RETRO_DEVICE_MASK;
	memset(p, 0, (size_t) words * 4);
	if (kind == RETRO_DEVICE_JOYPAD || kind == RETRO_DEVICE_ANALOG) {
		putBe32(p, pad->buttons);
	}
	if (kind == RETRO_DEVICE_ANALOG) {
		for (int s = 0; s < 2; ++s) {
			putBe32(p + 4 + s * 4, (uint16_t) pad->sticks[s * 2] | (uint32_t) (uint16_t) pad->sticks[s * 2 + 1] << 16);
		}
	}
	if (kind == RETRO_DEVICE_MOUSE) {
		putBe32(p, pad->mouseButtons);
		putBe32(p + 4, (uint16_t) pad->mouse[0] | (uint32_t) (uint16_t) pad->mouse[1] << 16);
	}
	for (int i = 0; i < words && kind == RETRO_DEVICE_KEYBOARD; ++i) {
		putBe32(p + i * 4, pad->keys[i]);
	}
	return (size_t) words * 4;
}

static struct NetPad raGetPad(const uint8_t* p, uint32_t device) {
	struct NetPad pad;
	memset(&pad, 0, sizeof(pad));
	unsigned const kind = device & RETRO_DEVICE_MASK;
	if (kind == RETRO_DEVICE_JOYPAD || kind == RETRO_DEVICE_ANALOG) {
		pad.buttons = (uint16_t) getBe32(p);
	}
	if (kind == RETRO_DEVICE_ANALOG) {
		for (int s = 0; s < 2; ++s) {
			uint32_t const word = getBe32(p + 4 + s * 4);
			pad.sticks[s * 2] = (int16_t) (word & 0xFFFF);
			pad.sticks[s * 2 + 1] = (int16_t) (word >> 16);
		}
	}
	if (kind == RETRO_DEVICE_MOUSE) {
		uint32_t const moved = getBe32(p + 4);
		pad.mouseButtons = (uint16_t) getBe32(p);
		pad.mouse[0] = (int16_t) (moved & 0xFFFF);
		pad.mouse[1] = (int16_t) (moved >> 16);
	}
	for (int i = 0; i < 5 && kind == RETRO_DEVICE_KEYBOARD; ++i) {
		pad.keys[i] = getBe32(p + i * 4);
	}
	return pad;
}

// SHA-256 (FIPS 180-4), for RetroArch's password: the host's salt as eight hex digits, then the
// password, hashed and given as 64 lowercase hex digits.

static uint32_t rotr(uint32_t x, int n) {
	return x >> n | x << (32 - n);
}

static void sha256Block(uint32_t h[8], const uint8_t* block) {
	static const uint32_t k[64] = {
		0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
		0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
		0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
		0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
		0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
		0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
	};
	uint32_t w[64], v[8];
	for (int i = 0; i < 16; ++i) {
		w[i] = getBe32(block + i * 4);
	}
	for (int i = 16; i < 64; ++i) {
		uint32_t const s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
		uint32_t const s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}
	memcpy(v, h, sizeof(v));
	for (int i = 0; i < 64; ++i) {
		uint32_t const s1 = rotr(v[4], 6) ^ rotr(v[4], 11) ^ rotr(v[4], 25);
		uint32_t const choice = (v[4] & v[5]) ^ (~v[4] & v[6]);
		uint32_t const t1 = v[7] + s1 + choice + k[i] + w[i];
		uint32_t const s0 = rotr(v[0], 2) ^ rotr(v[0], 13) ^ rotr(v[0], 22);
		uint32_t const majority = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
		memmove(v + 1, v, 7 * sizeof(*v));
		v[4] += t1;
		v[0] = t1 + s0 + majority;
	}
	for (int i = 0; i < 8; ++i) {
		h[i] += v[i];
	}
}

static void raPasswordHash(uint32_t salt, const char* password, char out[65]) {
	char text[8 + 128 + 1];
	snprintf(text, sizeof(text), "%08lX%s", (unsigned long) salt, password);
	size_t const length = strlen(text);
	uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
	uint8_t block[64];
	size_t at = 0;
	for (; length - at >= 64; at += 64) {
		sha256Block(h, (const uint8_t*) text + at);
	}
	memset(block, 0, sizeof(block));
	memcpy(block, text + at, length - at);
	block[length - at] = 0x80;
	if (length - at >= 56) {
		sha256Block(h, block);
		memset(block, 0, sizeof(block));
	}
	putBe32(block + 56, (uint32_t) (length >> 29));
	putBe32(block + 60, (uint32_t) (length << 3));
	sha256Block(h, block);
	for (int i = 0; i < 8; ++i) {
		snprintf(out + i * 8, 9, "%08x", h[i]);
	}
}

// A 32-byte name field, always ended.
static void raName(uint8_t* out, const char* name) {
	memset(out, 0, RA_NAME);
	snprintf((char*) out, RA_NAME, "%s", name);
}

static void raTakeName(char out[32], const uint8_t* in) {
	snprintf(out, 32, "%.*s", (int) strnlen((const char*) in, RA_NAME - 1), (const char*) in);
}

// The state at the start of a frame, from those kept for going back or made now at the frame running
// next; NULL if it's gone. *made says it's to be freed.
static void* stateAt(int frame, bool* made) {
	*made = false;
	if (frame != roll.frame) {
		return frame >= 0 && roll.stateFrames[frame % STATES] == frame ? roll.states[frame % STATES] : NULL;
	}
	void* const state = malloc(roll.stateSize);
	if (!state || !coreSerialize(state, roll.stateSize)) {
		free(state);
		return NULL;
	}
	*made = true;
	return state;
}

// LOAD_SAVESTATE: the frame it's the start of, its size, then it, compressed when both sides take zlib.
static void raSendState(struct Connection* c, int frame, uint32_t base) {
	bool made;
	void* const state = stateAt(frame, &made);
	if (!state) {
		return;
	}
	uLongf packed = compressBound(roll.stateSize);
	uint8_t* const message = malloc(8 + (c->raZlib ? packed : roll.stateSize));
	if (message) {
		putBe32(message, (uint32_t) frame + base);
		putBe32(message + 4, (uint32_t) roll.stateSize);
		if (!c->raZlib) {
			memcpy(message + 8, state, roll.stateSize);
			packed = roll.stateSize;
		}
		if (c->raZlib ? compress2(message + 8, &packed, state, roll.stateSize, 1) == Z_OK : true) {
			raSend(c, RA_LOAD_SAVESTATE, message, 8 + packed);
		}
	}
	free(message);
	if (made) {
		free(state);
	}
}

// The core's state from a RetroArch peer: its own as it serialized it, or from protocol 7 on in a
// "NETPLAY1" container, blocks of four letters, a little-endian size and the data padded to 8 bytes,
// whose "MEM " block is the core's. NULL for a container without one.
static const uint8_t* raCoreState(const uint8_t* data, size_t size, size_t* coreSize) {
	*coreSize = size;
	if (size < 8 || memcmp(data, "NETPLAY", 7)) {
		return data;
	}
	for (size_t at = 8; size - at >= 8;) {
		size_t const length = get32(data + at + 4);
		size_t const padded = (length + 7) & ~(size_t) 7;
		if (!memcmp(data + at, "END ", 4) || padded < length || padded > size - at - 8) {
			return NULL;
		}
		if (!memcmp(data + at, "MEM ", 4)) {
			*coreSize = length;
			return data + at + 8;
		}
		at += 8 + padded;
	}
	return NULL;
}

// Hosting.

// Each group's players' words for a frame, to every RetroArch player but the group's own.
static void raHostInput(int frame, int first) {
	uint8_t message[8 + PEERS * 5 * 4];
	putBe32(message, (uint32_t) frame);
	putBe32(message + 4, (uint32_t) first);
	size_t size = 8;
	for (int p = first; p < first + raHost.members[first] && p < PEERS; ++p) {
		size += raPutPad(message + size, raDevice(p), &roll.pads[p][frame % RING]);
	}
	for (int i = 0; i < PEERS; ++i) {
		struct Connection* const c = &connections[i];
		if (raSynced(c) && !(c->raStage == STAGE_PLAYING && c->id == first)) {
			raSend(c, RA_INPUT, message, size);
		}
	}
}

// A group joining or leaving, at a frame, to every RetroArch player in the session.
static void raHostMode(int first, int frame, bool playing) {
	uint8_t message[RA_MODE_SIZE];
	memset(message, 0, sizeof(message));
	putBe32(message, (uint32_t) frame);
	// Separate: linked, with no ports.
	uint32_t devices = 0;
	for (int p = first; playing && netTogether && p < first + raHost.members[first] && p < PEERS; ++p) {
		devices |= 1u << p;
	}
	putBe32(message + 8, devices);
	raName(message + 12 + RA_DEVICES, raHost.nick[first]);
	for (int i = 0; i < PEERS; ++i) {
		struct Connection* const c = &connections[i];
		bool const own = c->ra && c->id == first && first != 0;
		if (!raSynced(c) || (own && !playing)) {
			continue;
		}
		putBe32(message + 4, (uint32_t) first | (playing ? RA_MODE_PLAYING : 0) | (own ? RA_MODE_YOU : 0));
		raSend(c, RA_MODE, message, sizeof(message));
	}
}

// The joining and leaving at a frame not yet told, told before the frame's buttons.
static void raHostBoundary(int frame) {
	for (int p = 0; p < PEERS; ++p) {
		if (!raHost.members[p]) {
			continue;
		}
		if (roll.joined[p] == frame && raHost.told[p] != frame) {
			raHost.told[p] = frame;
			raHostMode(p, frame, true);
		}
		if (roll.left[p] == frame && raHost.toldLeft[p] != frame) {
			raHost.toldLeft[p] = frame;
			raHostMode(p, frame, false);
			raHost.members[p] = 0;
		}
	}
}

// A check of the state at a frame, to every RetroArch player.
static void raHostCheck(int frame, uint32_t crc) {
	uint8_t message[8];
	putBe32(message, (uint32_t) frame);
	putBe32(message + 4, crc);
	for (int i = 0; i < PEERS; ++i) {
		if (raSynced(&connections[i])) {
			raSend(&connections[i], RA_CRC, message, sizeof(message));
		}
	}
}

// A new group of players, from a frame: the host's own, or a RetroArch player's.
static void raHostGroup(int first, int count, const char* nick) {
	raHost.members[first] = count;
	raHost.told[first] = raHost.toldLeft[first] = INT_MIN;
	snprintf(raHost.nick[first], sizeof(raHost.nick[first]), "%s", nick);
}

// Every frame whose buttons are all known, to the RetroArch players, and a player running too far
// ahead of this host asked to wait, as a RetroArch host asks.
static void raHostSend(void) {
	if (netMode != NET_HOSTING || !netTogether) {
		return;
	}
	int const target = SDL_min(confirmedFrame() + 1, roll.frame);
	raHostBoundary(raHost.next);
	while (raHost.next < target) {
		int const frame = raHost.next;
		for (int p = 1; p < PEERS; ++p) {
			if (raHost.members[p] && present(p, frame)) {
				raHostInput(frame, p);
			}
		}
		raHostInput(frame, 0);
		raHostBoundary(++raHost.next);
	}
	int const inputFrame = roll.frame + roll.delay;
	for (int i = 0; i < PEERS; ++i) {
		struct Connection* const c = &connections[i];
		if (raSynced(c) && c->raStage == STAGE_PLAYING && inputFrame + 3 < roll.known[c->id] + 1 && roll.frame - c->raStallAt >= RA_STALL_EVERY) {
			c->raStallAt = roll.frame;
			raSend32(c, RA_STALL, (uint32_t) (roll.known[c->id] + 1 - inputFrame + 1));
		}
	}
}

// The sync for a RetroArch player that has said who it is: the frame, its client number, each port's
// device and players, its name and the game's save; then this host's settings, and in Together the
// state, from the frame the next buttons are for.
static void raHostSync(struct Connection* c) {
	int const frame = netTogether ? raHost.next : 0;
	// This host's sticks and touch from the frame on, which RetroArch doesn't carry, are dropped, and
	// the frames run with them run again.
	for (int p = self; netTogether && p < self + selfCount; ++p) {
		for (int f = frame; f <= roll.known[p]; ++f) {
			struct NetPad pad = roll.pads[p][f % RING];
			raCarry(&roll.pads[p][f % RING], raDevice(p));
			if (f < roll.frame && !samePad(&pad, &roll.pads[p][f % RING])) {
				roll.redoFrom = SDL_min(roll.redoFrom, f);
			}
		}
	}
	size_t const sram = netTogether && retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) ? retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) : 0;
	uint8_t* const message = calloc(1, RA_SYNC_SIZE + sram);
	if (!message) {
		return;
	}
	putBe32(message, (uint32_t) frame);
	putBe32(message + 4, (uint32_t) c->id);
	for (int p = 0; p < RA_DEVICES; ++p) {
		putBe32(message + 8 + p * 4, raDevice(p));
	}
	uint8_t* const clients = message + 8 + RA_DEVICES * 4 + RA_DEVICES;
	for (int first = 0; first < PEERS && netTogether; ++first) {
		for (int p = first; raHost.members[first] && present(first, frame) && p < first + raHost.members[first] && p < PEERS; ++p) {
			putBe32(clients + p * 4, getBe32(clients + p * 4) | 1u << first);
		}
	}
	raName(clients + RA_DEVICES * 4, c->nickname);
	if (sram) {
		memcpy(message + RA_SYNC_SIZE, retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), sram);
	}
	raSend(c, RA_SYNC, message, RA_SYNC_SIZE + sram);
	free(message);
	if (c->raProtocol >= 6) {
		uint8_t latency[8];
		putBe32(latency, (uint32_t) roll.delay);
		putBe32(latency + 4, (uint32_t) roll.delay);
		raSend32(c, RA_ALLOW_PAUSING, 0);
		raSend(c, RA_INPUT_LATENCY, latency, sizeof(latency));
	}
	c->raStage = STAGE_WATCHING;
	if (netTogether) {
		raSendState(c, frame, 0);
	}
}

// The core's name and version as INFO gives them, and as this device's must match: in Separate, the
// link cable's own version when the core gives one, as RetroArch has it.
static const char* raCoreVersion(void) {
	static struct retro_system_info info;
	retro_get_system_info(&info);
	if (!netTogether && packets && packets->protocol_version) {
		return packets->protocol_version;
	}
	return info.library_version;
}

static void raSendInfo(struct Connection* c) {
	struct retro_system_info info;
	retro_get_system_info(&info);
	uint8_t message[RA_INFO_SIZE];
	putBe32(message, gameCrc());
	raName(message + 4, info.library_name);
	raName(message + 4 + RA_NAME, raCoreVersion());
	raSend(c, RA_INFO, message, sizeof(message));
}

// Whether a RetroArch peer's INFO is this core's, and why not.
static const char* raInfoDiffers(const uint8_t* p) {
	struct retro_system_info info;
	retro_get_system_info(&info);
	char name[RA_NAME], version[RA_NAME];
	raTakeName(name, p + 4);
	raTakeName(version, p + 4 + RA_NAME);
	if (SDL_strcasecmp(name, info.library_name)) {
		return "another core";
	}
	if (SDL_strcasecmp(version, raCoreVersion())) {
		return netTogether ? "another version of the core, or its Link Mode on Separate" : "another version of the core, or its Link Mode not on Separate";
	}
	return NULL;
}

// A RetroArch player's opening words: the protocol it can speak, and whether there's room.
static void raHostHeader(struct Connection* c, const uint8_t* p) {
	uint32_t const magic = getBe32(p), high = getBe32(p + 12), low = getBe32(p + 16);
	if (magic == RA_POKE) {
		raSendHeader(c, RA_MAGIC, 0, RA_PROTOCOL);
		closeConnection(c);
		return;
	}
	uint32_t const protocol = high ? SDL_min(high, (uint32_t) RA_PROTOCOL) : low;
	if (magic != RA_MAGIC || protocol < RA_PROTOCOL_LOW) {
		raSendHeader(c, RA_MAGIC, 0, 0);
		closeConnection(c);
		return;
	}
	int count = 0;
	int const id = ownPlayersHere() ? -1 : freePlayers(1, &count);
	if (id < 0) {
		raSendHeader(c, RA_FULL, 0, RA_PROTOCOL);
		closeConnection(c);
		return;
	}
	c->id = id;
	c->count = 1;
	c->raProtocol = protocol;
	c->raZlib = getBe32(p + 8) & 1;
	c->raSalt = 0;
	while (settings.netPassword[0] && !c->raSalt) {
		c->raSalt = (uint32_t) rand() ^ (uint32_t) SDL_GetPerformanceCounter();
	}
	raSendHeader(c, RA_MAGIC, c->raSalt, protocol);
	c->raStage = STAGE_NICK;
}

// A RetroArch player's name, made unlike every other player's as RetroArch makes it: "name (2)".
static void raUniqueName(struct Connection* c, const uint8_t* p) {
	char wanted[32];
	raTakeName(wanted, p);
	snprintf(c->nickname, sizeof(c->nickname), "%s", wanted[0] ? wanted : "Player");
	for (int n = 2; n < 100; ++n) {
		bool clash = !strcmp(c->nickname, settings.nickname);
		for (int i = 0; i < PEERS; ++i) {
			clash |= &connections[i] != c && connections[i].fd >= 0 && connections[i].welcomed && !strcmp(c->nickname, connections[i].nickname);
		}
		if (!clash) {
			break;
		}
		char suffix[8];
		snprintf(suffix, sizeof(suffix), " (%d)", n);
		snprintf(c->nickname, sizeof(c->nickname), "%.*s%s", (int) (sizeof(c->nickname) - 1 - strlen(suffix)), wanted, suffix);
	}
}

// A request to play: the player gets its port, the one it asked for when that's free, and is told it
// plays from the frame the next buttons are for.
static void raHostPlay(struct Connection* c, uint32_t request) {
	uint32_t const wanted = request & 0xFFFF;
	if (wanted && !(wanted & 1u << c->id)) {
		int port = -1;
		for (int p = 0; p < playersMost() && port < 0; ++p) {
			port = wanted & 1u << p && !taken(p) ? p : -1;
		}
		if (port < 0) {
			raSend32(c, RA_MODE_REFUSED, RA_REFUSED_NOT_AVAILABLE);
			return;
		}
		c->id = port;
	}
	if (!netTogether && packets && packets->connected && !packets->connected((uint16_t) c->id)) {
		raSend32(c, RA_MODE_REFUSED, RA_REFUSED_OTHER);
		playerGone(c);
		return;
	}
	c->raStage = STAGE_PLAYING;
	c->welcomed = true;
	raHostGroup(c->id, 1, c->nickname);
	if (netTogether) {
		int const frame = raHost.next;
		roll.joined[c->id] = frame;
		roll.left[c->id] = INT_MAX;
		roll.known[c->id] = frame - 1;
		raHostBoundary(frame);
	} else {
		// Separate: no frames, only who's linked.
		raHost.told[c->id] = 0;
		raHostMode(c->id, 0, true);
	}
	osd("%s joined from RetroArch as %s", c->nickname, playersText(c->id, 1));
	sendNames();
	setStatus();
}

// A RetroArch player's buttons for its next frame; one out of order ends its connection, as
// RetroArch's host ends it.
static bool raHostTakeInput(struct Connection* c, const uint8_t* p, size_t size) {
	uint32_t const device = raDevice(c->id);
	if (c->raStage != STAGE_PLAYING || size != 8 + (size_t) raWords(device) * 4) {
		return false;
	}
	int const frame = (int) getBe32(p);
	if (frame <= roll.known[c->id]) {
		return true;
	}
	if (frame != roll.known[c->id] + 1) {
		return false;
	}
	struct NetPad pad = raGetPad(p + 8, device);
	raCarry(&pad, device);
	takeInput(c->id, frame, &pad);
	return true;
}

// A chat line, shown and passed to every RetroArch player with who said it.
static void raChat(const char* nick, const uint8_t* text, size_t size) {
	char line[256];
	snprintf(line, sizeof(line), "%.*s", (int) SDL_min(size, sizeof(line) - 1), (const char*) text);
	osd("%s: %s", nick, line);
	if (netMode != NET_HOSTING) {
		return;
	}
	uint8_t message[RA_NAME + sizeof(line)];
	raName(message, nick);
	size_t const length = strlen(line);
	memcpy(message + RA_NAME, line, length);
	for (int i = 0; i < PEERS; ++i) {
		if (raSynced(&connections[i]) && connections[i].raProtocol >= 6) {
			raSend(&connections[i], RA_CHAT, message, RA_NAME + length);
		}
	}
}

// The link cable's data (Separate) from a RetroArch peer, from or for a player: 0 is the host.
static void raSendPacket(struct Connection* c, unsigned id, const void* data, size_t size) {
	uint8_t head[12];
	putBe32(head, RA_NETPACKET);
	putBe32(head + 4, (uint32_t) size);
	putBe32(head + 8, id);
	if (c->ra && c->raStage == STAGE_PLAYING && raQueue(c, head, sizeof(head)) && raQueue(c, data, size)) {
		flushOne(c);
	}
}

static void raHostPacket(struct Connection* c, const uint8_t* p, size_t size) {
	unsigned const to = getBe32(p) & 0xFFFF;
	if (c->raStage != STAGE_PLAYING || !packetsStarted) {
		return;
	}
	if (to == 0 || to == RA_BROADCAST) {
		packets->receive(p + 4, size, (uint16_t) c->id);
	}
	for (int i = 0; i < PEERS && to != 0; ++i) {
		struct Connection* const other = &connections[i];
		if (other != c && other->ra && (to == RA_BROADCAST || (other->raStage == STAGE_PLAYING && other->id == (int) to))) {
			raSendPacket(other, (unsigned) c->id, p + 4, size);
		}
	}
}

// A command from a RetroArch player. False ends its connection.
static bool raHostHandle(struct Connection* c, uint32_t command, const uint8_t* p, size_t size) {
	switch (c->raStage) {
	case STAGE_NICK:
		if (command != RA_NICK || size != RA_NAME) {
			return false;
		}
		raUniqueName(c, p);
		{
			uint8_t nick[RA_NAME];
			raName(nick, settings.nickname);
			raSend(c, RA_NICK, nick, sizeof(nick));
		}
		if (c->raSalt) {
			c->raStage = STAGE_PASSWORD;
		} else {
			raSendInfo(c);
			c->raStage = STAGE_INFO;
		}
		return true;
	case STAGE_PASSWORD: {
		char hash[65];
		raPasswordHash(c->raSalt, settings.netPassword, hash);
		if (command != RA_PASSWORD || size != 64 || memcmp(p, hash, 64)) {
			osd("Netplay: %s gave the wrong password", c->nickname);
			return false;
		}
		raSendInfo(c);
		c->raStage = STAGE_INFO;
		return true;
	}
	case STAGE_INFO: {
		if (command != RA_INFO || size != RA_INFO_SIZE) {
			return false;
		}
		const char* const why = raInfoDiffers(p);
		uint32_t const crc = getBe32(p);
		if (why || (netTogether && anotherByCrc(crc))) {
			osd("Netplay: %s can't join from RetroArch: they run %s", c->nickname, why ? why : "another game, or another copy of it");
			return false;
		}
		c->raStage = STAGE_SYNC;
		if (!netTogether) {
			raHostSync(c);
		}
		return true;
	}
	default:
		break;
	}
	switch (command) {
	case RA_PLAY:
		if (size != 4 || c->raStage == STAGE_PLAYING) {
			return false;
		}
		raHostPlay(c, getBe32(p));
		return true;
	case RA_SPECTATE:
		// Watching isn't something this app does: the player leaves the game, and the session.
		return false;
	case RA_INPUT:
		return netTogether && raHostTakeInput(c, p, size);
	case RA_REQUEST_SAVESTATE:
		c->wantsState = netTogether;
		return true;
	case RA_NETPACKET:
		raHostPacket(c, p, size);
		return true;
	case RA_PING_REQUEST:
		raSend(c, RA_PING_RESPONSE, NULL, 0);
		return true;
	case RA_CHAT:
		raChat(c->nickname, p, size);
		return true;
	case RA_NAK:
	case RA_DISCONNECT:
		return false;
	default:
		// CRC, PAUSE and RESUME, and anything newer: the host's own state and clock rule.
		return true;
	}
}

// Joining a RetroArch host.

static void raStop(const char* why) {
	osd("Netplay: %s", why);
	netStop();
}

// A port's buttons for a frame once every client on it has sent theirs, merged as the host's share
// mode says when there are several.
static struct NetPad raMerge(int port, int frame) {
	struct NetPad merged;
	memset(&merged, 0, sizeof(merged));
	uint32_t const clients = raJoin.deviceClients[port];
	int count = 0, votes[16] = { 0 }, sums[4] = { 0 };
	uint8_t const share = raJoin.shares[port];
	for (int c = 0; c < RA_CLIENTS; ++c) {
		if (!(clients & 1u << c)) {
			continue;
		}
		struct NetPad const* const pad = &raJoin.raw[c][port][frame % RING];
		if (!count) {
			merged = *pad;
		} else {
			merged.buttons = (share & RA_SHARE_DIGITAL) == RA_SHARE_XOR ? merged.buttons ^ pad->buttons : merged.buttons | pad->buttons;
			merged.mouseButtons |= pad->mouseButtons;
			for (int i = 0; i < 5; ++i) {
				merged.keys[i] |= pad->keys[i];
			}
			for (int i = 0; i < 2; ++i) {
				merged.mouse[i] = abs(pad->mouse[i]) > abs(merged.mouse[i]) ? pad->mouse[i] : merged.mouse[i];
			}
		}
		for (int b = 0; b < 16; ++b) {
			votes[b] += pad->buttons >> b & 1;
		}
		for (int s = 0; s < 4; ++s) {
			int const v = pad->sticks[s], was = merged.sticks[s];
			sums[s] += v;
			if (count && (abs(v) > abs(was) || (abs(v) == abs(was) && v > was))) {
				merged.sticks[s] = (int16_t) v;
			}
		}
		++count;
	}
	if (count > 1 && (share & RA_SHARE_DIGITAL) == RA_SHARE_VOTE) {
		merged.buttons = 0;
		for (int b = 0; b < 16; ++b) {
			merged.buttons |= (uint16_t) ((votes[b] > count / 2) << b);
		}
	}
	for (int s = 0; count > 1 && (share & RA_SHARE_ANALOG) == RA_SHARE_AVERAGE && s < 4; ++s) {
		merged.sticks[s] = (int16_t) (sums[s] / count);
	}
	return merged;
}

// The session's buttons for a port, as far as every client on it has sent theirs.
static void raJoinAdvance(uint32_t devices) {
	for (int port = 0; port < PEERS; ++port) {
		if (!(devices & 1u << port) || isLocal(port)) {
			continue;
		}
		for (;;) {
			int const frame = roll.known[port] + 1;
			uint32_t const clients = raJoin.deviceClients[port];
			bool ready = clients != 0;
			for (int c = 0; c < RA_CLIENTS && ready; ++c) {
				ready = !(clients & 1u << c) || raJoin.clientNext[c] > frame;
			}
			if (!ready) {
				break;
			}
			struct NetPad pad = raMerge(port, frame);
			raCarry(&pad, raJoin.devices[port]);
			takeInput(port, frame, &pad);
			if (roll.known[port] != frame) {
				break;
			}
		}
	}
}

// This device's players' buttons for frames from through to, a message a frame.
static void raJoinSendOwn(int from, int to) {
	struct Connection* const c = &connections[0];
	if (c->raStage != STAGE_PLAYING) {
		return;
	}
	for (int f = from; f <= to; ++f) {
		uint8_t message[8 + RA_DEVICES * 5 * 4];
		putBe32(message, (uint32_t) f + raJoin.base);
		putBe32(message + 4, (uint32_t) raJoin.client);
		size_t size = 8;
		for (int d = 0; d < RA_DEVICES; ++d) {
			if (raJoin.clientDevices[raJoin.client] & 1u << d) {
				static const struct NetPad none;
				size += raPutPad(message + size, raJoin.devices[d], d < PEERS ? &roll.pads[d][f % RING] : &none);
			}
		}
		raSend(c, RA_INPUT, message, size);
	}
}

// Asks the host for its state, once until it comes.
static void raAskForState(void) {
	if (!raJoin.askedForState) {
		raJoin.askedForState = true;
		raSend(&connections[0], RA_REQUEST_SAVESTATE, NULL, 0);
	}
}

// The host's checks against this device's state at each frame, once every button before it is known:
// one that differs asks for the host's state.
static void raJoinChecks(void) {
	for (int i = 0; i < CHECKS; ++i) {
		struct Check* const check = &raJoin.checks[i];
		int const frame = check->frame;
		if (frame < 0) {
			continue;
		}
		if (frame < raJoin.loadFrame || frame < roll.frame - STATES + 1) {
			check->frame = -1;
			continue;
		}
		if (frame >= roll.frame || confirmedFrame() < frame - 1 || roll.redoFrom < frame || roll.stateFrames[frame % STATES] != frame) {
			continue;
		}
		check->frame = -1;
		uint32_t const crc = (uint32_t) crc32(0, roll.states[frame % STATES], (uInt) roll.stateSize);
		if (crc != check->crc) {
			raAskForState();
		}
	}
}

// This device's INFO, once its game is the host's: then the host's sync comes.
static void raJoinInfoDone(void) {
	struct Connection* const c = &connections[0];
	raSendInfo(c);
	c->raStage = STAGE_SYNC;
}

static bool raPickedGame(const char* path) {
	if (!tryHostGame(path, raJoin.hostCrc)) {
		osd("Netplay: that isn't the host's game");
		return false;
	}
	raJoin.pickingGame = false;
	raJoinInfoDone();
	return true;
}

// Leaving the game list without the host's game: this device can't join.
static void raPickLeft(void) {
	if (raJoin.pickingGame && !uiPickingGame()) {
		raJoin.pickingGame = false;
		raStop("you need the RetroArch host's game to join");
	}
}

// The host's INFO: its core must be this one, and its version this one's (Together and Off) or the
// link cable's (Separate, which the core takes when the host's version is another).
static void raJoinInfo(const uint8_t* p, size_t size) {
	if (size != RA_INFO_SIZE) {
		raStop(size ? "the RetroArch host's INFO wasn't understood" : "the RetroArch host has no game loaded");
		return;
	}
	struct retro_system_info info;
	retro_get_system_info(&info);
	char name[RA_NAME], version[RA_NAME];
	raTakeName(name, p + 4);
	raTakeName(version, p + 4 + RA_NAME);
	if (SDL_strcasecmp(name, info.library_name)) {
		osd("Netplay: the RetroArch host runs the %s core, not %s", name, info.library_name);
		netStop();
		return;
	}
	bool const linkable = optionFind(CORE_KEY("_link_mode")) != NULL;
	if (!SDL_strcasecmp(version, info.library_version)) {
		netTogether = true;
		if (!strcmp(linkValue(), "separate")) {
			linkMode("together");
		}
	} else {
		netTogether = false;
		if (linkable) {
			linkMode("separate");
		}
		if (!packets || !packets->protocol_version || SDL_strcasecmp(version, packets->protocol_version)) {
			osd("Netplay: the RetroArch host runs version %s of the core; this is %s", version, info.library_version);
			netStop();
			return;
		}
	}
	raJoin.hostCrc = getBe32(p);
	if (netTogether && !isHostGame(raJoin.game, raJoin.hostCrc) && !loadHostGame(NULL, raJoin.game, raJoin.hostCrc)) {
		raJoin.pickingGame = true;
		connections[0].raStage = STAGE_GAME;
		osd("Netplay: choose your copy of the RetroArch host's game");
		uiPickGame("Choose Your Copy", raJoin.game[0] ? raJoin.game : "the host's game", raPickedGame);
		return;
	}
	raJoinInfoDone();
}

// The host's sync: the frame the session starts at here, this device's client number, each port's
// device and clients, and the host's save.
static void raJoinSync(const uint8_t* p, size_t size) {
	if (size < RA_SYNC_SIZE) {
		raStop("the RetroArch host's sync wasn't understood");
		return;
	}
	raJoin.base = getBe32(p);
	raJoin.client = (int) (getBe32(p + 4) & ~RA_SYNC_PAUSED);
	raJoin.paused = getBe32(p + 4) & RA_SYNC_PAUSED;
	if (raJoin.client <= 0 || raJoin.client >= RA_CLIENTS) {
		raStop("the RetroArch host's sync wasn't understood");
		return;
	}
	memcpy(raJoin.shares, p + 8 + RA_DEVICES * 4, RA_DEVICES);
	for (int d = 0; d < RA_DEVICES; ++d) {
		raJoin.devices[d] = getBe32(p + 8 + d * 4);
		raJoin.deviceClients[d] = getBe32(p + 8 + RA_DEVICES * 5 + d * 4);
		for (int c = 0; c < RA_CLIENTS; ++c) {
			raJoin.clientDevices[c] |= raJoin.deviceClients[d] & 1u << c ? 1u << d : 0;
		}
	}
	// The host's devices in this device's core, as RetroArch gives them to its own: a joypad carried
	// as analog is still a joypad to the core.
	for (int port = 0; port < PORTS; ++port) {
		uint32_t device = raJoin.devices[port];
		if (device & RA_ANALOG_JOYPAD) {
			device = (device & ~(uint32_t) (RA_ANALOG_JOYPAD | RETRO_DEVICE_MASK)) | RETRO_DEVICE_JOYPAD;
		}
		if (device != portDeviceGiven((unsigned) port)) {
			retro_set_controller_port_device((unsigned) port, device);
			portsChanged = true;
		}
	}
	size_t const sram = size - RA_SYNC_SIZE;
	if (netTogether && sram && retro_get_memory_data(RETRO_MEMORY_SAVE_RAM) && retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) == sram) {
		keepOwnSave();
		memcpy(retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), p + RA_SYNC_SIZE, sram);
		takeHostsSave();
	}
	for (int port = 0; port < PEERS && netTogether; ++port) {
		if (raJoin.deviceClients[port]) {
			roll.joined[port] = 0;
			roll.left[port] = INT_MAX;
			roll.known[port] = -1;
			snprintf(names[port], sizeof(names[port]), "%s", raJoin.deviceClients[port] & 1 ? raJoin.hostNick : "");
		}
	}
	struct Connection* const c = &connections[0];
	c->welcomed = true;
	c->raStage = STAGE_WATCHING;
	if (netTogether && !ensureStates()) {
		raStop("out of memory");
		return;
	}
	if (!netTogether) {
		self = raJoin.client;
		if (!startPackets()) {
			raStop("this game can't use the link cable");
			return;
		}
	}
	raSend32(c, RA_PLAY, 0);
	osd("Netplay: connected to %s's RetroArch", raJoin.hostNick);
	setStatus();
}

// A client joining or leaving at a frame, this device among them.
static void raJoinMode(const uint8_t* p) {
	int const frame = (int) (getBe32(p) - raJoin.base);
	uint32_t const mode = getBe32(p + 4), devices = getBe32(p + 8);
	int const client = (int) (mode & 0xFFFF);
	char nick[32];
	raTakeName(nick, p + 12 + RA_DEVICES);
	memcpy(raJoin.shares, p + 12, RA_DEVICES);
	bool const playing = mode & RA_MODE_PLAYING;
	if (client >= RA_CLIENTS || (netTogether && playing && frame != raJoin.serverNext)) {
		raStop("the RetroArch host's players changed out of step");
		return;
	}
	if (mode & RA_MODE_YOU) {
		int first = -1, count = 0;
		for (int d = 0; d < PEERS; ++d) {
			if (devices & 1u << d) {
				first = first < 0 ? d : first;
				count += first >= 0 && d == first + count;
			}
		}
		if (!playing || (netTogether && first < 0)) {
			raStop(playing ? "the RetroArch host gave this device a port it doesn't have" : "the RetroArch host made this device a spectator");
			return;
		}
		raJoin.clientDevices[client] = devices;
		for (int d = 0; d < RA_DEVICES; ++d) {
			raJoin.deviceClients[d] |= devices & 1u << d ? 1u << client : 0;
		}
		if (netTogether) {
			self = first;
			selfCount = count;
			for (int q = first; q < first + count; ++q) {
				roll.joined[q] = frame;
				roll.left[q] = INT_MAX;
				roll.known[q] = frame - 1;
				snprintf(names[q], sizeof(names[q]), "%s", settings.nickname);
			}
			netplayPlayer(self);
			osd("Joined as %s", playersText(self, selfCount));
		} else {
			osd("Joined the link cable");
		}
		connections[0].raStage = STAGE_PLAYING;
	} else if (playing) {
		raJoin.clientDevices[client] = devices;
		raJoin.clientNext[client] = frame;
		for (int d = 0; d < RA_DEVICES; ++d) {
			if (!(devices & 1u << d)) {
				continue;
			}
			bool const first = !raJoin.deviceClients[d];
			raJoin.deviceClients[d] |= 1u << client;
			if (d < PEERS && first && netTogether) {
				roll.joined[d] = frame;
				roll.left[d] = INT_MAX;
				roll.known[d] = frame - 1;
				snprintf(names[d], sizeof(names[d]), "%s", nick);
			}
		}
		osd("%s joined", nick);
	} else {
		for (int d = 0; d < RA_DEVICES; ++d) {
			if (!(raJoin.clientDevices[client] & 1u << d)) {
				continue;
			}
			raJoin.deviceClients[d] &= ~(1u << client);
			if (d < PEERS && !raJoin.deviceClients[d] && netTogether && roll.left[d] == INT_MAX && roll.joined[d] != INT_MAX) {
				roll.left[d] = roll.known[d] + 1;
				roll.redoFrom = SDL_min(roll.redoFrom, roll.left[d] < roll.frame ? roll.left[d] : INT_MAX);
				names[d][0] = '\0';
			}
		}
		raJoin.clientDevices[client] = 0;
		osd("%s left", nick);
	}
	setStatus();
}

// A client's buttons for its next frame: each of its ports' words.
static bool raJoinTakeInput(const uint8_t* p, size_t size) {
	if (size < 8 || !netTogether) {
		return false;
	}
	int const frame = (int) (getBe32(p) - raJoin.base);
	int const client = (int) (getBe32(p + 4) & 0xFFFF);
	if (client >= RA_CLIENTS) {
		return false;
	}
	uint32_t const devices = raJoin.clientDevices[client];
	size_t expected = 8;
	for (int d = 0; d < RA_DEVICES; ++d) {
		expected += devices & 1u << d ? (size_t) raWords(raJoin.devices[d]) * 4 : 0;
	}
	if (size != expected || frame < 0) {
		return false;
	}
	if (frame < raJoin.clientNext[client]) {
		return true;
	}
	if (frame != raJoin.clientNext[client]) {
		return false;
	}
	size_t at = 8;
	for (int d = 0; d < RA_DEVICES; ++d) {
		if (devices & 1u << d) {
			if (d < PEERS) {
				raJoin.raw[client][d][frame % RING] = raGetPad(p + at, raJoin.devices[d]);
			}
			at += (size_t) raWords(raJoin.devices[d]) * 4;
		}
	}
	raJoin.clientNext[client] = frame + 1;
	if (client == 0) {
		raJoin.serverNext = SDL_max(raJoin.serverNext, frame + 1);
		roll.hostFrame = frame - raJoin.latencyMin;
		roll.hostFrameAt = SDL_GetTicks();
	}
	raJoinAdvance(devices);
	return true;
}

// The host's state for a frame, the one its next buttons are for (or, from a lockstep host, one whose
// buttons have come): this device runs on from it.
static void raJoinState(const uint8_t* p, size_t size) {
	if (size < 8 || !netTogether) {
		return;
	}
	int const frame = (int) (getBe32(p) - raJoin.base);
	uLongf length = getBe32(p + 4);
	bool const inStep = frame == raJoin.serverNext || (connections[0].raProtocol >= 8 && frame < raJoin.serverNext && frame >= 0 &&
	                                                    raJoin.serverNext - frame < RING / 2);
	if (!inStep || length > MESSAGE_MOST) {
		raStop("the RetroArch host's state came out of step");
		return;
	}
	uint8_t* const data = malloc(length ? length : 1);
	bool const unpacked = data && (connections[0].raZlib ? uncompress(data, &length, p + 8, size - 8) == Z_OK
	                                                    : (length == size - 8 && memcpy(data, p + 8, length)));
	size_t coreSize = 0;
	const uint8_t* const state = unpacked ? raCoreState(data, length, &coreSize) : NULL;
	if (!state || !ensureStates() || coreSize != roll.stateSize) {
		free(data);
		raStop("the RetroArch host's state differs from this game's: check the core's version and options are the host's");
		return;
	}
	keepOwnSave();
	if (!coreUnserialize(state, roll.stateSize)) {
		free(data);
		raStop("the RetroArch host's state didn't load");
		return;
	}
	takeHostsSave();
	for (int i = 0; i < STATES; ++i) {
		roll.stateFrames[i] = -1;
	}
	memcpy(roll.states[frame % STATES], state, roll.stateSize);
	roll.stateFrames[frame % STATES] = frame;
	free(data);
	roll.frame = frame;
	roll.redoFrom = INT_MAX;
	// Nobody's buttons from before the state are wanted now.
	for (int c = 0; c < RA_CLIENTS; ++c) {
		raJoin.clientNext[c] = raJoin.clientDevices[c] ? SDL_max(raJoin.clientNext[c], frame) : raJoin.clientNext[c];
	}
	for (int q = 0; q < PEERS; ++q) {
		if (roll.joined[q] != INT_MAX && roll.left[q] == INT_MAX) {
			roll.known[q] = SDL_max(roll.known[q], frame - 1);
		}
	}
	raJoin.loadFrame = frame;
	raJoin.askedForState = false;
	for (int i = 0; i < CHECKS; ++i) {
		raJoin.checks[i].frame = raJoin.checks[i].frame < frame ? -1 : raJoin.checks[i].frame;
	}
	if (raJoin.loads++) {
		osdResync();
	}
	roll.synced = true;
	setStatus();
}

static void raJoinCheck(const uint8_t* p) {
	int const frame = (int) (getBe32(p) - raJoin.base);
	if (frame < raJoin.loadFrame) {
		return;
	}
	int slot = 0;
	for (int i = 1; i < CHECKS; ++i) {
		slot = raJoin.checks[i].frame < raJoin.checks[slot].frame ? i : slot;
	}
	raJoin.checks[slot] = (struct Check) { frame, getBe32(p + 4) };
}

// The host's opening words: whether it's a RetroArch with room, its protocol and its password salt.
static void raJoinHeader(const uint8_t* p) {
	struct Connection* const c = &connections[0];
	uint32_t const magic = getBe32(p), protocol = getBe32(p + 16);
	if (magic != RA_MAGIC) {
		raStop(magic == RA_FULL ? "the RetroArch host is full" : magic == RA_DENY ? "the RetroArch host turned this device away" : "that host isn't RetroArch netplay");
		return;
	}
	if (protocol < RA_PROTOCOL_LOW || protocol > RA_PROTOCOL) {
		raStop(protocol ? "the RetroArch host's netplay is newer than this app's" : "the RetroArch host's netplay is too old or too new for this app");
		return;
	}
	c->raProtocol = protocol;
	c->raZlib = getBe32(p + 8) & 1;
	c->raSalt = getBe32(p + 12);
	uint8_t nick[RA_NAME];
	raName(nick, settings.nickname);
	raSend(c, RA_NICK, nick, sizeof(nick));
	if (c->raSalt) {
		if (!settings.netPassword[0]) {
			raStop("the RetroArch host wants a password: set RetroArch Password in Netplay");
			return;
		}
		char hash[65];
		raPasswordHash(c->raSalt, settings.netPassword, hash);
		raSend(c, RA_PASSWORD, hash, 64);
	}
	c->raStage = STAGE_NICK;
}

// A command from the RetroArch host. False ends the session.
static bool raJoinHandle(uint32_t command, const uint8_t* p, size_t size) {
	struct Connection* const c = &connections[0];
	switch (c->raStage) {
	case STAGE_NICK:
		if (command != RA_NICK || size != RA_NAME) {
			raStop(command == RA_INFO || !c->raSalt ? "the RetroArch host's answer wasn't understood" : "the RetroArch host's password is another");
			return true;
		}
		raTakeName(raJoin.hostNick, p);
		c->raStage = STAGE_INFO;
		return true;
	case STAGE_INFO:
		if (command != RA_INFO) {
			raStop(c->raSalt ? "the RetroArch host's password is another" : "the RetroArch host's answer wasn't understood");
			return true;
		}
		raJoinInfo(p, size);
		return true;
	case STAGE_GAME:
		return true;
	case STAGE_SYNC:
		if (command == RA_SYNC) {
			raJoinSync(p, size);
		} else if (command != RA_ALLOW_PAUSING && command != RA_INPUT_LATENCY) {
			raStop("the RetroArch host's answer wasn't understood");
		}
		return true;
	default:
		break;
	}
	switch (command) {
	case RA_INPUT:
		return raJoinTakeInput(p, size);
	case RA_NOINPUT:
		if (size == 4 && (int) (getBe32(p) - raJoin.base) == raJoin.serverNext) {
			++raJoin.serverNext;
			roll.hostFrame = raJoin.serverNext - 1 - raJoin.latencyMin;
			roll.hostFrameAt = SDL_GetTicks();
		}
		return true;
	case RA_MODE:
		if (size == RA_MODE_SIZE) {
			raJoinMode(p);
		}
		return true;
	case RA_MODE_REFUSED: {
		uint32_t const why = size == 4 ? getBe32(p) : RA_REFUSED_OTHER;
		raStop(why == RA_REFUSED_NO_SLOTS        ? "the RetroArch host has no free port"
		       : why == RA_REFUSED_NOT_AVAILABLE ? "the RetroArch host's port isn't free"
		       : why == RA_REFUSED_UNPRIVILEGED  ? "the RetroArch host lets this device only watch, which this app doesn't do"
		                                         : "the RetroArch host won't let this device play");
		return true;
	}
	case RA_CRC:
		if (size == 8 && netTogether) {
			raJoinCheck(p);
		}
		return true;
	case RA_LOAD_SAVESTATE:
		raJoinState(p, size);
		return true;
	case RA_RESET:
		if (netTogether) {
			raAskForState();
		}
		return true;
	case RA_PAUSE: {
		char nick[32];
		raTakeName(nick, p);
		raJoin.paused = true;
		osd("%s paused", size >= RA_NAME ? nick : raJoin.hostNick);
		return true;
	}
	case RA_RESUME:
		raJoin.paused = false;
		return true;
	case RA_STALL:
		raJoin.stall = size == 4 ? (int) SDL_min(getBe32(p), 60) : 0;
		return true;
	case RA_NETPACKET:
		if (packetsStarted && c->raStage == STAGE_PLAYING) {
			packets->receive(p + 4, size, (uint16_t) getBe32(p));
		}
		return true;
	case RA_CHAT:
		if (size > RA_NAME) {
			char nick[32];
			raTakeName(nick, p);
			raChat(nick, p + RA_NAME, size - RA_NAME);
		}
		return true;
	case RA_PING_REQUEST:
		raSend(c, RA_PING_RESPONSE, NULL, 0);
		return true;
	case RA_PING_RESPONSE:
		if (raJoin.pingAt) {
			roll.rtt = SDL_GetTicks() - raJoin.pingAt;
			raJoin.pingAt = 0;
			setStatus();
		}
		return true;
	case RA_ALLOW_PAUSING:
		return true;
	case RA_INPUT_LATENCY:
		if (size == 8) {
			raJoin.latencyMin = SDL_max(0, (int) getBe32(p));
			raJoin.latencyMax = SDL_max(raJoin.latencyMin, (int) getBe32(p + 4));
			roll.delay = SDL_max(raJoin.latencyMin, SDL_min(raJoin.latencyMax, settings.inputDelay));
		}
		return true;
	case RA_NAK:
		raStop("the RetroArch host ended the connection");
		return true;
	case RA_DISCONNECT:
		raStop("the RetroArch host left");
		return true;
	default:
		return true;
	}
}

// What's come on a RetroArch connection: its opening words, then whole commands. NETPACKET's size
// counts its data, not the client number before it. False when the connection is to close.
static bool raRead(struct Connection* c) {
	size_t at = 0;
	bool keep = true;
	while (keep && c->fd >= 0 && netMode != NET_OFF) {
		if (c->raStage == STAGE_HEADER) {
			if (c->inSize - at < RA_HEADER_SIZE) {
				break;
			}
			if (netMode == NET_HOSTING) {
				raHostHeader(c, c->in + at);
			} else {
				raJoinHeader(c->in + at);
			}
			at += RA_HEADER_SIZE;
			continue;
		}
		if (c->inSize - at < 8) {
			break;
		}
		uint32_t const command = getBe32(c->in + at), size = getBe32(c->in + at + 4);
		size_t const whole = 8 + (size_t) size + (command == RA_NETPACKET ? 4 : 0);
		if (size > MESSAGE_MOST) {
			return false;
		}
		if (c->inSize - at < whole) {
			break;
		}
		keep = netMode == NET_HOSTING ? raHostHandle(c, command, c->in + at + 8, size) : raJoinHandle(command, c->in + at + 8, size);
		at += whole;
	}
	if (!keep) {
		if (netMode == NET_HOSTING) {
			raSend(c, RA_NAK, NULL, 0);
		} else if (netMode == NET_JOINED) {
			raStop("the RetroArch host sent what this app doesn't understand");
		}
		return false;
	}
	if (c->fd >= 0 && netMode != NET_OFF) {
		memmove(c->in, c->in + at, c->inSize - at);
		c->inSize -= at;
	}
	return true;
}

// The frame the next buttons sent to RetroArch players are for.
static int raHostNext(void) {
	return raHost.next;
}

// A RetroArch host's session is paused, or the host asked this device to wait a few frames.
static bool raWaiting(void) {
	if (netMode != NET_JOINED || !connections[0].ra) {
		return false;
	}
	if (raJoin.stall > 0) {
		--raJoin.stall;
		return true;
	}
	return raJoin.paused;
}

// Pings a RetroArch host every three seconds for the round trip, as RetroArch has none before 6.
static void raJoinPing(void) {
	struct Connection* const c = &connections[0];
	if (c->raStage < STAGE_WATCHING || c->raProtocol < 6 || ++pings % 180) {
		return;
	}
	raJoin.pingAt = SDL_GetTicks();
	raSend(c, RA_PING_REQUEST, NULL, 0);
}

// Hosting: RetroArch's usual port as well as this app's, when it's another and free, and RetroArch's
// probes for hosts on the local network answered.
static void raListen(void) {
	if (settings.netPort != RA_PORT) {
		raListener = listenOn(AF_INET6, RA_PORT);
		if (raListener < 0) {
			raListener = listenOn(AF_INET, RA_PORT);
		}
	}
	int const yes = 1;
	struct sockaddr_in any = { .sin_family = AF_INET, .sin_port = htons(RA_PORT), .sin_addr.s_addr = htonl(INADDR_ANY) };
	raAnswerer = socket(AF_INET, SOCK_DGRAM, 0);
	if (raAnswerer >= 0 && (fcntl(raAnswerer, F_SETFL, O_NONBLOCK) || setsockopt(raAnswerer, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) ||
	                        bind(raAnswerer, (struct sockaddr*) &any, sizeof(any)))) {
		close(raAnswerer);
		raAnswerer = -1;
	}
}

// Together: this host's players are RetroArch's client 0, from frame 0.
static void raHostStart(void) {
	memset(&raHost, 0, sizeof(raHost));
	raHostGroup(0, selfCount, settings.nickname);
}

// An answer to RetroArch's probe: who hosts what, as RetroArch's lobby on the local network lists it.
static void raAnswer(void) {
	uint8_t probe[16];
	struct sockaddr_storage from;
	socklen_t length = sizeof(from);
	ssize_t n;
	while (raAnswerer >= 0 && (n = recvfrom(raAnswerer, probe, sizeof(probe), 0, (struct sockaddr*) &from, &length)) >= 0) {
		if (n == 4 && getBe32(probe) == RA_QUERY && netMode == NET_HOSTING && !ownPlayersHere()) {
			struct retro_system_info info;
			retro_get_system_info(&info);
			uint8_t answer[RA_AD_SIZE];
			memset(answer, 0, sizeof(answer));
			putBe32(answer, RA_ANSWER);
			putBe32(answer + 4, gameCrc());
			putBe32(answer + 8, (uint32_t) (raListener >= 0 ? RA_PORT : settings.netPort));
			putBe32(answer + 12, settings.netPassword[0] != 0);
			raName(answer + 16, settings.nickname);
			raName(answer + 16 + RA_NAME, CORE_NAME);
			raName(answer + 16 + 2 * RA_NAME, info.library_name);
			raName(answer + 16 + 3 * RA_NAME, raCoreVersion());
			raName(answer + 16 + 4 * RA_NAME, CORE_NAME);
			char game[256];
			snprintf(game, sizeof(game), "%.255s", baseName(app.gamePath));
			char* const dot = strrchr(game, '.');
			if (dot) {
				*dot = '\0';
			}
			memcpy(answer + 16 + 5 * RA_NAME, game, strlen(game));
			memcpy(answer + 16 + 5 * RA_NAME + 256, "N/A", 3);
			sendto(raAnswerer, answer, sizeof(answer), 0, (struct sockaddr*) &from, length);
		}
		length = sizeof(from);
	}
}

// The session's end: RetroArch's sockets closed.
static void raStopped(void) {
	if (raJoin.pickingGame) {
		uiPickGame(NULL, NULL, NULL);
	}
	memset(&raJoin, 0, sizeof(raJoin));
	memset(&raHost, 0, sizeof(raHost));
	if (raListener >= 0) {
		close(raListener);
		raListener = -1;
	}
	if (raAnswerer >= 0) {
		close(raAnswerer);
		raAnswerer = -1;
	}
}

// Joins a RetroArch host running this core, by address (its port 55435 when none's given): game, if
// known, is the host's game as RetroArch names it, to look for when this device's isn't the host's.
bool netJoinRetroArch(const char* address, const char* game) {
	netStop();
	writeSaves();
	int const fd = connectTo(address, RA_PORT);
	if (fd < 0) {
		return false;
	}
	netScanStop();
	useSocket(&connections[0], fd);
	connections[0].ra = true;
	connections[0].id = 0;
	connections[0].count = 1;
	netMode = NET_JOINED;
	resetSync();
	memset(&raJoin, 0, sizeof(raJoin));
	snprintf(raJoin.game, sizeof(raJoin.game), "%s", game ? game : "");
	raJoin.loadFrame = INT_MIN;
	for (int i = 0; i < CHECKS; ++i) {
		raJoin.checks[i].frame = -1;
	}
	// No players here until the host says which port this device plays.
	self = PEERS;
	selfCount = 0;
	// The highest protocol where a host looks for it, the lowest where an old one looks.
	raSendHeader(&connections[0], RA_MAGIC, RA_PROTOCOL, RA_PROTOCOL_LOW);
	setStatus();
	return true;
}

// Messages as they come.

// One message. Everything from the network is checked before it is used. The host takes nothing but
// a hello from a player before welcoming them.
static void handle(struct Connection* c, int type, const uint8_t* p, size_t size) {
	bool const host = netMode == NET_HOSTING;
	if (host && !c->welcomed && type != MSG_HELLO) {
		return;
	}
	switch (type) {
	case MSG_HELLO:
		if (host && !c->welcomed && raSession()) {
			refuse(c, "The host is playing with RetroArch players, which can't share a session with " APP_NAME "'s");
		} else if (host && !c->welcomed) {
			hostHello(c, p, size);
		}
		break;
	case MSG_WELCOME:
		if (!host && !c->welcomed) {
			clientWelcome(p, size);
		}
		break;
	case MSG_CANT_JOIN:
		if (host && size >= 1) {
			const char* firmware;
			firmwareCrc(&firmware);
			c->turnedAway = true;
			if (p[0] == CANT_OTHER_FIRMWARE) {
				osd("Netplay: %s can't join: their Nintendo %s isn't the same as yours. Both can switch to " APP_NAME "'s in Core > System",
				    c->nickname, firmware);
			} else if (p[0] == CANT_FIRMWARE) {
				osd("Netplay: %s can't join without your Nintendo %s. To play together, switch to " APP_NAME "'s in Core > System", c->nickname,
				    firmware);
			} else if (p[0] == CANT_NO_CARTRIDGE) {
				osd("Netplay: %s can't join with their cartridge removed: Together and Off need the game on every device", c->nickname);
			} else {
				osd("Netplay: %s can't join: they don't have %.*s", c->nickname, (int) SDL_min(size - 1, 100), (const char*) p + 1);
			}
		}
		break;
	case MSG_REFUSE:
		if (!host) {
			osd("Netplay: %.*s", (int) strnlen((const char*) p, size), (const char*) p);
			netStop();
		}
		break;
	case MSG_READY:
	case MSG_RESYNC:
		if (host && netTogether) {
			c->wantsState = true;
			if (type == MSG_READY) {
				osd("%s joined as %s", c->nickname, playersText(c->id, c->count));
			}
		}
		break;
	case MSG_STATE:
		if (!host && netTogether) {
			takeState(p, size);
		}
		break;
	case MSG_PLAYER:
		if (!host && size >= 9 && p[0] < PEERS && !isLocal(p[0]) && isFrame(p + 1) && isFrame(p + 5)) {
			int const q = p[0];
			roll.joined[q] = (int) get32(p + 1);
			roll.left[q] = (int) get32(p + 5);
			if (roll.left[q] == INT_MAX) {
				roll.known[q] = roll.joined[q] - 1;
			}
			setStatus();
		}
		break;
	case MSG_INPUT: {
		if (size < 10 || !isFrame(p + 1) || get32(p + 1) > INT_MAX - 255u) {
			break;
		}
		int const player = p[0], first = (int) get32(p + 1), count = SDL_min(p[5], (int) (size - 10) / PAD_BYTES);
		if (host ? !owns(c, player) : isLocal(player)) {
			break;
		}
		for (int i = 0; i < count; ++i) {
			struct NetPad const pad = getPad(p + 10 + i * PAD_BYTES);
			takeInput(player, first + i, &pad);
		}
		if (host) {
			sendOthers(c->id, MSG_INPUT, p, size);
		} else if (player == 0) {
			roll.hostFrame = (int) get32(p + 6);
			roll.hostFrameAt = SDL_GetTicks();
		}
		break;
	}
	case MSG_CHECK:
		if (!host && size >= 8 && isFrame(p)) {
			int const frame = (int) get32(p);
			roll.hostChecks[frame / CHECK_FRAMES % CHECKS] = (struct Check) { frame, get32(p + 4) };
			checkAgainst(frame);
		}
		break;
	// The host passes link data for another player on, and keeps its own and a broadcast's.
	case MSG_PACKET: {
		if (size < 4 || !packetsStarted) {
			break;
		}
		int const from = host ? c->id : (int) get16(p);
		unsigned const to = get16(p + 2);
		if (host && to != 0) {
			uint8_t* relay = (uint8_t*) p;
			put16(relay, (unsigned) from);
			if (to == RETRO_NETPACKET_BROADCAST) {
				sendOthers(from, MSG_PACKET, relay, size);
			} else {
				sendTo(connectionFor((int) to), MSG_PACKET, relay, size);
			}
		}
		if (!host || to == 0 || to == RETRO_NETPACKET_BROADCAST) {
			packets->receive(p + 4, size - 4, (uint16_t) from);
		}
		break;
	}
	case MSG_SAVE:
		if (host && netTogether && size >= 5 && owns(c, p[0]) && get32(p + 1) <= size - 5) {
			hostTakeSave(c, p, size);
		}
		break;
	case MSG_SAVE_IN:
		if (!host && size >= 2) {
			if (p[0]) {
				osd("Netplay: your save is loaded; your console restarted with it");
			} else {
				osd("Netplay: your save couldn't be loaded: %.*s", (int) strnlen((const char*) p + 1, size - 1), (const char*) p + 1);
			}
		}
		break;
	case MSG_NAMES:
		if (!host && size >= 1) {
			memset(names, 0, sizeof(names));
			for (int i = 0; i < p[0] && 1 + (size_t) (i + 1) * 34 <= size; ++i) {
				const uint8_t* const entry = p + 1 + i * 34;
				for (int q = entry[0]; q < entry[0] + entry[1] && q < PEERS; ++q) {
					snprintf(names[q], sizeof(names[q]), "%.*s", (int) strnlen((const char*) entry + 2, 31), (const char*) entry + 2);
				}
			}
		}
		break;
	case MSG_PING:
		sendTo(c, MSG_PONG, p, size);
		break;
	case MSG_PONG:
		if (size >= 4) {
			roll.rtt = SDL_GetTicks() - get32(p);
			setStatus();
		}
		break;
	}
}

// Reads what has come, and handles each whole message; false when the connection is gone.
static bool readFrom(struct Connection* c) {
	// No more than the longest message at once, so a sender can't keep this reading. Messages that came
	// before the connection closed are still handled, as a refusal's reason.
	bool open = true;
	while (c->inSize < 4 + MESSAGE_MOST) {
		if (!grow(&c->in, &c->inCap, c->inSize + 65536)) {
			return false;
		}
		ssize_t const n = recv(c->fd, c->in + c->inSize, 65536, 0);
		if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
			open = false;
			break;
		}
		if (n < 0) {
			break;
		}
		c->inSize += n;
	}
	// A host's new player is a RetroArch one when it opens with RetroArch's words.
	if (netMode == NET_HOSTING && !c->ra && !c->welcomed && c->id < 0 && c->inSize >= 4 &&
	    (getBe32(c->in) == RA_MAGIC || getBe32(c->in) == RA_POKE)) {
		c->ra = true;
	}
	if (c->ra) {
		return raRead(c) && open;
	}
	size_t at = 0;
	while (c->inSize - at >= 5) {
		uint32_t const length = get32(c->in + at);
		if (!length || length > MESSAGE_MOST) {
			return false;
		}
		if (c->inSize - at < 4 + length) {
			break;
		}
		handle(c, c->in[at + 4], c->in + at + 5, length - 1);
		if (netMode == NET_OFF || c->fd < 0) {
			return true;
		}
		at += 4 + length;
	}
	memmove(c->in, c->in + at, c->inSize - at);
	c->inSize -= at;
	return open;
}

// Takes new players, sends what's queued and reads what's come. A client whose host left stops.
static void answerProbes(void);

static void pump(void) {
	heldWelcomeLeft();
	raPickLeft();
	if (netMode == NET_OFF) {
		return;
	}
	answerProbes();
	int fd;
	while ((listener >= 0 && (fd = accept(listener, NULL, NULL)) >= 0) || (raListener >= 0 && (fd = accept(raListener, NULL, NULL)) >= 0)) {
		struct Connection* c = NULL;
		for (int i = 0; i < PEERS && !c; ++i) {
			c = connections[i].fd < 0 ? &connections[i] : NULL;
		}
		if (c) {
			useSocket(c, fd);
			c->id = -1;
		} else {
			close(fd);
		}
	}
	for (int i = 0; i < PEERS && netMode != NET_OFF; ++i) {
		struct Connection* c = &connections[i];
		if (c->fd < 0) {
			continue;
		}
		flushOne(c);
		if (c->fd >= 0 && (!readFrom(c) || wentSilent(c)) && netMode != NET_OFF) {
			if (netMode == NET_JOINED) {
				osd("Netplay: the host left");
				netStop();
				return;
			}
			playerGone(c);
		}
	}
}

// Runs a frame, as the session has it: a client pings the host every second for the round trip.
void netFrame(void) {
	pump();
	if (netMode == NET_OFF) {
		retro_run();
		return;
	}
	if (netMode == NET_JOINED && connections[0].ra) {
		raJoinPing();
	} else if (netMode == NET_JOINED && ++pings % 60 == 0) {
		uint8_t message[4];
		put32(message, SDL_GetTicks());
		sendTo(&connections[0], MSG_PING, message, sizeof(message));
	}
	if (netTogether) {
		togetherFrame();
		return;
	}
	if (packetsStarted && packets->poll) {
		packets->poll();
	}
	retro_run();
	for (int i = 0; i < PEERS; ++i) {
		flushOne(&connections[i]);
	}
}

// Finding hosts on the local network: a device looking broadcasts a probe to the netplay port each
// second, and hosts answer with who they are and what they're hosting.

#ifndef APP_UNIFIED
static const char probeTag[8] = APP_NAME "?", answerTag[8] = APP_NAME "!";
#else
// Its own until its netplay is the separate emulators' (unified/cores.c)
static const char probeTag[8] = "arqUni?", answerTag[8] = "arqUni!";
#endif

enum {
	// The tag, version, how, players, most players, port, nickname, game and Shared Controls.
	ANSWER_SIZE = 8 + 4 + 2 + 32 + 128 + 1,
	FOUND_FOR = 3000,
};

static int scanner = -1;
static struct NetHost found[NET_HOSTS_MOST];
static int foundCount;
static Uint32 probedAt, scannedAt;

// Android drops broadcasts unless the app asks for them (Arq_gba.java), which a host does.
static void hearBroadcasts(bool on) {
#ifdef __ANDROID__
	JNIEnv* const env = SDL_AndroidGetJNIEnv();
	jclass const activity = env ? (*env)->FindClass(env, APP_JAVA_PATH "/" APP_JAVA_CLASS) : NULL;
	jmethodID const hear = activity ? (*env)->GetStaticMethodID(env, activity, "hearBroadcasts", "(Z)V") : NULL;
	if (hear) {
		(*env)->CallStaticVoidMethod(env, activity, hear, (jboolean) on);
	}
	if (env && (*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env);
	}
	if (activity) {
		(*env)->DeleteLocalRef(env, activity);
	}
#else
	(void) on;
#endif
}

static int udpSocket(void) {
	int const fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd >= 0) {
		fcntl(fd, F_SETFL, O_NONBLOCK);
	}
	return fd;
}

// A host's socket for probes, on the netplay port.
static int answerOn(void) {
	int const fd = udpSocket();
	int const yes = 1;
	struct sockaddr_in any = { .sin_family = AF_INET, .sin_port = htons((uint16_t) settings.netPort), .sin_addr.s_addr = htonl(INADDR_ANY) };
	if (fd >= 0 && (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) || bind(fd, (struct sockaddr*) &any, sizeof(any)))) {
		close(fd);
		return -1;
	}
	return fd;
}

static void answerProbes(void) {
	raAnswer();
	uint8_t probe[16];
	struct sockaddr_storage from;
	socklen_t length = sizeof(from);
	ssize_t n;
	while (answerer >= 0 && (n = recvfrom(answerer, probe, sizeof(probe), 0, (struct sockaddr*) &from, &length)) >= 0) {
		if (n == 9 && !memcmp(probe, probeTag, 8) && probe[8] == VERSION) {
			uint8_t answer[ANSWER_SIZE] = { 0 };
			memcpy(answer, answerTag, 8);
			answer[8] = VERSION;
			answer[9] = (uint8_t) sessionLink();
			answer[10] = (uint8_t) netPlayers();
			answer[11] = (uint8_t) playersMost();
			put16(answer + 12, (unsigned) settings.netPort);
			snprintf((char*) answer + 14, 32, "%.31s", settings.nickname);
			snprintf((char*) answer + 46, 128, "%.127s", app.gameName);
			const char* const shared = optionValue(CORE_KEY("_shared_controls"));
			answer[174] = !strcmp(shared, "everyone") ? 1 : !strcmp(shared, "pass around") ? 2 : 0;
			sendto(answerer, answer, sizeof(answer), 0, (struct sockaddr*) &from, length);
		}
		length = sizeof(from);
	}
}

// To every network's broadcast address, as 255.255.255.255 leaves by only one.
static void probe(void) {
	uint8_t message[9];
	memcpy(message, probeTag, 8);
	message[8] = VERSION;
	struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons((uint16_t) settings.netPort), .sin_addr.s_addr = htonl(INADDR_BROADCAST) };
	// RetroArch's probe too, to its port.
	uint8_t query[4];
	putBe32(query, RA_QUERY);
	struct sockaddr_in raTo = to;
	raTo.sin_port = htons(RA_PORT);
	sendto(scanner, message, sizeof(message), 0, (struct sockaddr*) &to, sizeof(to));
	sendto(scanner, query, sizeof(query), 0, (struct sockaddr*) &raTo, sizeof(raTo));
	struct ifaddrs* interfaces;
	if (getifaddrs(&interfaces)) {
		return;
	}
	for (struct ifaddrs* i = interfaces; i; i = i->ifa_next) {
		if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && i->ifa_broadaddr && (i->ifa_flags & IFF_BROADCAST) && (i->ifa_flags & IFF_UP)) {
			to.sin_addr = raTo.sin_addr = ((struct sockaddr_in*) i->ifa_broadaddr)->sin_addr;
			sendto(scanner, message, sizeof(message), 0, (struct sockaddr*) &to, sizeof(to));
			sendto(scanner, query, sizeof(query), 0, (struct sockaddr*) &raTo, sizeof(raTo));
		}
	}
	freeifaddrs(interfaces);
}

// A RetroArch host's answer: listed when it runs this core, and isn't this app answering both ways.
static bool raTakeAnswer(const uint8_t* answer, size_t size, const struct sockaddr_in* from, Uint32 now) {
	if (size != RA_AD_SIZE || getBe32(answer) != RA_ANSWER) {
		return false;
	}
	struct retro_system_info info;
	retro_get_system_info(&info);
	char frontend[RA_NAME], core[RA_NAME], nick[RA_NAME], game[256];
	raTakeName(nick, answer + 16);
	raTakeName(frontend, answer + 16 + RA_NAME);
	raTakeName(core, answer + 16 + 2 * RA_NAME);
	snprintf(game, sizeof(game), "%.*s", (int) strnlen((const char*) answer + 16 + 5 * RA_NAME, 255), (const char*) answer + 16 + 5 * RA_NAME);
	if (!strcmp(frontend, CORE_NAME) || SDL_strcasecmp(core, info.library_name)) {
		return true;
	}
	char ip[INET_ADDRSTRLEN], address[sizeof(found[0].address)];
	inet_ntop(AF_INET, &from->sin_addr, ip, sizeof(ip));
	snprintf(address, sizeof(address), "%s:%u", ip, (unsigned) (getBe32(answer + 8) & 0xFFFF));
	int i = 0;
	while (i < foundCount && strcmp(found[i].address, address)) {
		++i;
	}
	if (i == NET_HOSTS_MOST) {
		return true;
	}
	foundCount += i == foundCount;
	struct NetHost* const h = &found[i];
	memset(h, 0, sizeof(*h));
	snprintf(h->address, sizeof(h->address), "%s", address);
	snprintf(h->nickname, sizeof(h->nickname), "%s", nick);
	snprintf(h->game, sizeof(h->game), "%s", game);
	h->retroarch = true;
	h->how = LINK_TOGETHER;
	h->seen = now;
	return true;
}

static void takeAnswers(Uint32 now) {
	uint8_t answer[RA_AD_SIZE + 1];
	struct sockaddr_in from;
	socklen_t length = sizeof(from);
	ssize_t n;
	while ((n = recvfrom(scanner, answer, sizeof(answer), 0, (struct sockaddr*) &from, &length)) >= 0) {
		length = sizeof(from);
		if (from.sin_family == AF_INET && raTakeAnswer(answer, (size_t) n, &from, now)) {
			continue;
		}
		if (n != ANSWER_SIZE || memcmp(answer, answerTag, 8) || answer[8] != VERSION || answer[9] > LINK_OFF || from.sin_family != AF_INET) {
			continue;
		}
		char ip[INET_ADDRSTRLEN], address[sizeof(found[0].address)];
		inet_ntop(AF_INET, &from.sin_addr, ip, sizeof(ip));
		snprintf(address, sizeof(address), "%s:%u", ip, get16(answer + 12));
		int i = 0;
		while (i < foundCount && strcmp(found[i].address, address)) {
			++i;
		}
		if (i == NET_HOSTS_MOST) {
			continue;
		}
		foundCount += i == foundCount;
		struct NetHost* h = &found[i];
		snprintf(h->address, sizeof(h->address), "%s", address);
		h->retroarch = false;
		h->how = answer[9];
		h->players = answer[10];
		h->most = answer[11];
		snprintf(h->nickname, sizeof(h->nickname), "%.31s", (const char*) answer + 14);
		snprintf(h->game, sizeof(h->game), "%.127s", (const char*) answer + 46);
		h->shared = answer[174] % 3;
		h->seen = now;
	}
}

// Looks for hosts while it's called, as each frame the Join list is shown: a probe each second, and a
// host not heard from in three dropped.
int netScan(const struct NetHost** hosts) {
	Uint32 const now = SDL_GetTicks();
	scannedAt = now;
	if (scanner < 0) {
		int const yes = 1;
		scanner = udpSocket();
		if (scanner < 0) {
			return 0;
		}
		setsockopt(scanner, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
		probedAt = now - 1000;
	}
	if (now - probedAt >= 1000) {
		probedAt = now;
		probe();
	}
	takeAnswers(now);
	int kept = 0;
	for (int i = 0; i < foundCount; ++i) {
		if (now - found[i].seen < FOUND_FOR) {
			found[kept++] = found[i];
		}
	}
	foundCount = kept;
	*hosts = found;
	return foundCount;
}

// Stops looking once the Join list hasn't been shown for two seconds.
void netScanIdle(void) {
	if (scanner >= 0 && SDL_GetTicks() - scannedAt > 2000) {
		netScanStop();
	}
}

void netScanStop(void) {
	if (scanner >= 0) {
		close(scanner);
		scanner = -1;
	}
	foundCount = 0;
}

// With no game loaded, netplay's messages are still read, as a device that joined without one waits
// for the host's welcome to load its game.
void netIdle(void) {
	pump();
}

// No connections yet.
void netInit(void) {
	for (int i = 0; i < PEERS; ++i) {
		connections[i].fd = -1;
	}
}
