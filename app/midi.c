/* Copyright (c) 2026 Magnominus
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "midi.h"

#include "libretro.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(__linux__) && !defined(__ANDROID__)
#include <errno.h>
#include <fcntl.h>
#include <sound/asequencer.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#define SEQUENCER 1
#endif

static bool asked, holding;
static char wanted[MIDI_NAME];

#ifdef SEQUENCER

enum { OUTPUTS_MOST = 64, LONG_MOST = 256 };
static const int64_t SECOND = 1000000000, LEAD_MOST = 100000000, LOOK_AGAIN = 2000000000;

static struct { struct snd_seq_addr at; char name[MIDI_NAME]; } outputs[OUTPUTS_MOST];
static unsigned outputCount;

static int sequencer = -1;
static struct snd_seq_addr own, to;
static int queue;
static bool ready;           // to is the wanted output
static int64_t looked;      // when it was last looked for
static int64_t began;       // when the queue's time was 0
static int64_t due;         // when the last byte sent is to be heard, in the queue's time
static uint16_t sounding;   // the channels something has been sent on

// The message being put together
static uint8_t status, have[LONG_MOST];
static unsigned haveCount;
static bool inLong;

static int64_t timeNow(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * SECOND + t.tv_nsec;
}

static void stop(void) {
	if (sequencer >= 0) {
		close(sequencer);  // (which ends its port and queue too)
	}
	sequencer = -1;
	ready = false;
}

static bool put(struct snd_seq_event* e, const void* more, size_t size) {
	e->source = own;
	uint8_t all[sizeof(*e) + LONG_MOST];
	memcpy(all, e, sizeof(*e));
	if (size) {
		memcpy(all + sizeof(*e), more, size);
	}
	return write(sequencer, all, sizeof(*e) + size) >= 0;
}

static bool start(void) {
	if (sequencer >= 0) {
		return true;
	}
	sequencer = open("/dev/snd/seq", O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (sequencer < 0) {
		return false;
	}
	int client = 0;
	struct snd_seq_client_info info;
	memset(&info, 0, sizeof(info));
	bool good = ioctl(sequencer, SNDRV_SEQ_IOCTL_CLIENT_ID, &client) >= 0;
	info.client = client;
	good = good && ioctl(sequencer, SNDRV_SEQ_IOCTL_GET_CLIENT_INFO, &info) >= 0;
	snprintf(info.name, sizeof(info.name), "Emulator");
	good = good && ioctl(sequencer, SNDRV_SEQ_IOCTL_SET_CLIENT_INFO, &info) >= 0;
	struct snd_seq_port_info port;
	memset(&port, 0, sizeof(port));
	port.addr.client = (unsigned char) client;
	snprintf(port.name, sizeof(port.name), "MIDI Out");
	port.capability = SNDRV_SEQ_PORT_CAP_READ | SNDRV_SEQ_PORT_CAP_SUBS_READ;
	port.type = SNDRV_SEQ_PORT_TYPE_MIDI_GENERIC | SNDRV_SEQ_PORT_TYPE_APPLICATION;
	port.midi_channels = 16;
	good = good && ioctl(sequencer, SNDRV_SEQ_IOCTL_CREATE_PORT, &port) >= 0;
	own = port.addr;
	struct snd_seq_queue_info q;
	memset(&q, 0, sizeof(q));
	q.owner = client;
	q.locked = 1;
	good = good && ioctl(sequencer, SNDRV_SEQ_IOCTL_CREATE_QUEUE, &q) >= 0;
	queue = q.queue;
	if (good) {
		struct snd_seq_event e;
		memset(&e, 0, sizeof(e));
		e.type = SNDRV_SEQ_EVENT_START;
		e.queue = SNDRV_SEQ_QUEUE_DIRECT;
		e.dest.client = SNDRV_SEQ_CLIENT_SYSTEM;
		e.dest.port = SNDRV_SEQ_PORT_SYSTEM_TIMER;
		e.data.queue.queue = (unsigned char) queue;
		began = timeNow();
		good = put(&e, NULL, 0);
	}
	due = 0;
	if (!good) {
		stop();
	}
	return good;
}

// A name without the " (1234)" or " (1234:0)" that some programs put in theirs: which process they are, another each time
static void plainName(char* name) {
	for (char* c = name; (c = strstr(c, " ("));) {
		size_t const n = strspn(c + 2, "0123456789:");
		if (n && c[2 + n] == ')') {
			memmove(c, c + n + 3, strlen(c + n + 3) + 1);
		} else {
			c += 2;
		}
	}
}

unsigned midiOutputs(void) {
	outputCount = 0;
	if (!start()) {
		return 0;
	}
	struct snd_seq_client_info client;
	memset(&client, 0, sizeof(client));
	client.client = -1;
	while (ioctl(sequencer, SNDRV_SEQ_IOCTL_QUERY_NEXT_CLIENT, &client) >= 0) {
		if (client.client == SNDRV_SEQ_CLIENT_SYSTEM || client.client == own.client) {
			continue;
		}
		struct snd_seq_port_info port;
		memset(&port, 0, sizeof(port));
		port.addr.client = (unsigned char) client.client;
		port.addr.port = 255;  // (the one after it is 0)
		while (outputCount < OUTPUTS_MOST && ioctl(sequencer, SNDRV_SEQ_IOCTL_QUERY_NEXT_PORT, &port) >= 0) {
			unsigned const needs = SNDRV_SEQ_PORT_CAP_WRITE | SNDRV_SEQ_PORT_CAP_SUBS_WRITE;
			if ((port.capability & needs) == needs && !(port.capability & SNDRV_SEQ_PORT_CAP_NO_EXPORT)) {
				outputs[outputCount].at = port.addr;
				snprintf(outputs[outputCount].name, MIDI_NAME, "%.63s: %.63s", client.name, port.name);
				plainName(outputs[outputCount].name);
				// (they go in the settings' file, between quotes)
				for (char* c = outputs[outputCount].name; *c; c++) {
					*c = *c == '"' || (unsigned char) *c < ' ' ? '\'' : *c;
				}
				outputCount++;
			}
		}
	}
	return outputCount;
}

const char* midiOutput(unsigned which) {
	return which < outputCount ? outputs[which].name : "";
}

// Finds the wanted output, or that it's gone: what's sent to one that is goes nowhere without a word.
static void look(void) {
	bool const had = ready;
	struct snd_seq_addr const was = to;
	ready = false;
	looked = timeNow();
	unsigned const count = midiOutputs();
	for (unsigned i = 0; i < count && !ready; i++) {
		if (!strcmp(outputs[i].name, wanted)) {
			to = outputs[i].at;
			ready = true;
		}
	}
	if (!ready || !had || to.client != was.client || to.port != was.port) {
		status = 0;
		haveCount = 0;
		inLong = false;
		sounding = 0;
	}
}

// An event, to be heard when its last byte would have gone
static void send(struct snd_seq_event* e, const void* more, size_t size) {
	e->dest = to;
	e->queue = (unsigned char) queue;
	e->flags |= SNDRV_SEQ_TIME_STAMP_REAL | SNDRV_SEQ_TIME_MODE_ABS;
	e->time.time.tv_sec = (unsigned) (due / SECOND);
	e->time.time.tv_nsec = (unsigned) (due % SECOND);
	if (!put(e, more, size) && errno != EAGAIN && errno != ENOMEM) {
		ready = false;  // (it's gone: looked for again)
		looked = timeNow();
	}
}

static void sendLong(void) {
	struct snd_seq_event e;
	memset(&e, 0, sizeof(e));
	e.type = SNDRV_SEQ_EVENT_SYSEX;
	e.flags = SNDRV_SEQ_EVENT_LENGTH_VARIABLE;
	e.data.ext.len = haveCount;
	send(&e, have, haveCount);
	haveCount = 0;
}

static void message(void) {
	struct snd_seq_event e;
	memset(&e, 0, sizeof(e));
	unsigned char const channel = status & 15;
	switch (status >> 4) {
	case 0x8:
	case 0x9:
	case 0xA:
		e.type = status >> 4 == 0x8 ? SNDRV_SEQ_EVENT_NOTEOFF : status >> 4 == 0x9 ? SNDRV_SEQ_EVENT_NOTEON : SNDRV_SEQ_EVENT_KEYPRESS;
		e.data.note.channel = channel;
		e.data.note.note = have[0];
		e.data.note.velocity = have[1];
		break;
	case 0xB:
		e.type = SNDRV_SEQ_EVENT_CONTROLLER;
		e.data.control.channel = channel;
		e.data.control.param = have[0];
		e.data.control.value = have[1];
		break;
	case 0xC:
	case 0xD:
		e.type = status >> 4 == 0xC ? SNDRV_SEQ_EVENT_PGMCHANGE : SNDRV_SEQ_EVENT_CHANPRESS;
		e.data.control.channel = channel;
		e.data.control.value = have[0];
		break;
	case 0xE:
		e.type = SNDRV_SEQ_EVENT_PITCHBEND;
		e.data.control.channel = channel;
		e.data.control.value = (have[1] << 7 | have[0]) - 8192;
		break;
	default:
		e.type = status == 0xF1 ? SNDRV_SEQ_EVENT_QFRAME : status == 0xF2 ? SNDRV_SEQ_EVENT_SONGPOS : SNDRV_SEQ_EVENT_SONGSEL;
		e.data.control.value = status == 0xF2 ? have[1] << 7 | have[0] : have[0];
		break;
	}
	if (status < 0xF0) {
		sounding |= (uint16_t) (1u << channel);
	}
	send(&e, NULL, 0);
}

static void sendAlone(uint8_t byte) {
	static const uint8_t types[9] = { [0] = SNDRV_SEQ_EVENT_CLOCK, [2] = SNDRV_SEQ_EVENT_START, [3] = SNDRV_SEQ_EVENT_CONTINUE,
		[4] = SNDRV_SEQ_EVENT_STOP, [6] = SNDRV_SEQ_EVENT_SENSING, [7] = SNDRV_SEQ_EVENT_RESET, [8] = SNDRV_SEQ_EVENT_TUNE_REQUEST };
	struct snd_seq_event e;
	memset(&e, 0, sizeof(e));
	e.type = types[byte == 0xF6 ? 8 : byte - 0xF8];
	if (e.type) {
		send(&e, NULL, 0);
	}
}

static void take(uint8_t byte) {
	if (byte >= 0xF8) {  // (these come anywhere, inside other messages too)
		sendAlone(byte);
		return;
	}
	if (inLong) {
		have[haveCount++] = byte < 0x80 ? byte : 0xF7;  // (any other status ends it as well)
		inLong = byte < 0x80;
		if (!inLong || haveCount == LONG_MOST) {
			sendLong();
		}
		if (byte < 0x80 || byte == 0xF7) {
			return;
		}
	}
	if (byte >= 0x80) {
		status = byte;
		haveCount = 0;
		if (byte == 0xF0) {
			inLong = true;
			have[haveCount++] = byte;
			status = 0;
		} else if (byte == 0xF6) {
			sendAlone(byte);
			status = 0;
		} else if (byte == 0xF4 || byte == 0xF5 || byte == 0xF7) {
			status = 0;
		}
		return;
	}
	if (!status) {
		return;
	}
	have[haveCount++] = byte;
	bool const two = status < 0xC0 || (status >= 0xE0 && status < 0xF0) || status == 0xF2;
	if (haveCount == (two ? 2 : 1)) {
		message();
		haveCount = 0;
		status = status < 0xF0 ? status : 0;  // (a channel's next message may leave its status out)
	}
}

static void quiet(void) {
	if (!ready) {
		return;
	}
	inLong = false;
	int64_t const now = timeNow() - began;
	due = due > now ? due : now;
	for (unsigned n = 0; n < 16; n++) {
		if (sounding >> n & 1) {
			// The pedal up, then all notes off
			take((uint8_t) (0xB0 | n)), take(64), take(0), take(123), take(0);
		}
	}
	sounding = 0;
	status = 0;
}

// Until what was sent has been heard: the rest would go with the queue
static void finish(void) {
	quiet();
	int64_t const left = due - (timeNow() - began) + SECOND / 200;
	if (sequencer >= 0 && left > 0) {
		nanosleep(&(struct timespec) { 0, (long) left }, NULL);
	}
}

static bool outputEnabled(void) {
	if (holding || !wanted[0]) {
		return false;
	}
	if (timeNow() - looked >= LOOK_AGAIN) {
		look();
	}
	return ready;
}

// since: microseconds from the byte before. A frame's bytes come all at once, as it ends
static bool writeByte(uint8_t byte, uint32_t since) {
	if (holding || !ready) {
		return false;
	}
	int64_t const now = timeNow() - began;
	due += (int64_t) since * 1000;
	if (due < now || due > now + LEAD_MOST) {
		due = now;
	}
	take(byte);
	return true;
}

void midiUse(const char* name) {
	if (!strcmp(name, wanted) && (ready || !name[0])) {
		return;
	}
	finish();
	snprintf(wanted, sizeof(wanted), "%s", name);
	ready = false;
	if (wanted[0]) {
		look();
	} else {
		stop();
	}
}

void midiClose(void) {
	finish();
	wanted[0] = 0;
	stop();
}

#else

unsigned midiOutputs(void) { return 0; }
const char* midiOutput(unsigned which) { (void) which; return ""; }
void midiUse(const char* name) { snprintf(wanted, sizeof(wanted), "%s", name); }
void midiClose(void) { }
static void quiet(void) { }
static bool outputEnabled(void) { return false; }
static bool writeByte(uint8_t byte, uint32_t since) { (void) byte; (void) since; return false; }

#endif

static bool inputEnabled(void) { return false; }
static bool readByte(uint8_t* byte) { (void) byte; return false; }
static bool flush(void) { return true; }  // (each goes as it's written, with its time)

void midiInterface(struct retro_midi_interface* out) {
	asked = true;
	out->input_enabled = inputEnabled;
	out->output_enabled = outputEnabled;
	out->read = readByte;
	out->write = writeByte;
	out->flush = flush;
}

bool midiAsked(void) { return asked; }

void midiForget(void) {
	quiet();
	asked = false;
}

void midiHold(bool held) {
	if (held && !holding) {
		quiet();
	}
	holding = held;
}
