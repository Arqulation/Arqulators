/* Copyright (c) 2026 Magnominus
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef APP_MIDI_H
#define APP_MIDI_H

// What a core sends out by MIDI, played by a device or a program of the system's: Linux's sequencer (ALSA's), spoken to
// directly. Elsewhere there are no outputs. The one in use is known by its name, since its number changes as devices come
// and go; it's looked for every two seconds while the core has something to send, so one that goes and comes back plays on.

#include <stdbool.h>
#include <stddef.h>

struct retro_midi_interface;

enum { MIDI_NAME = 132 };

// For the core. (There is no input: its reads find nothing.)
void midiInterface(struct retro_midi_interface* out);
// Whether a core has asked for that since midiForget, and forgetting it, as a core is closed.
bool midiAsked(void);
void midiForget(void);
// How many outputs there are now, and the name of one, "program: port". They're looked for by midiOutputs.
unsigned midiOutputs(void);
const char* midiOutput(unsigned which);
// Sends to this one from now on, "" for none.
void midiUse(const char* name);
// Held while the machine doesn't run: the notes that sound are ended, and nothing is sent.
void midiHold(bool held);
void midiClose(void);

#endif
