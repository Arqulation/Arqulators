/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#ifndef ARQULATORS_LIBRETRO_PAIR_H
#define ARQULATORS_LIBRETRO_PAIR_H

#include "libretro.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "linkmode.h"

// Link Mode Together's second console: a second copy of the whole core linked into the same library
// (cmake/pair.cmake: every name in it its own but its libretro functions, renamed arqpair_retro_*), so
// it has all of its own state, in the libretro core and the app alike, on every system. It runs each
// frame on a thread of its own while the first runs, with the cable between them (libretro/linkmode.h).
// docs/LINK.md has how a core takes it up.

// The second copy's libretro functions, and the core's own that gives a copy its end of the cable
struct ArqPairCore {
	void (*setEnvironment)(retro_environment_t);
	void (*setVideo)(retro_video_refresh_t);
	void (*setAudio)(retro_audio_sample_t);
	void (*setAudioBatch)(retro_audio_sample_batch_t);
	void (*setPoll)(retro_input_poll_t);
	void (*setInput)(retro_input_state_t);
	void (*init)(void);
	void (*deinit)(void);
	bool (*load)(const struct retro_game_info*);
	void (*unload)(void);
	void (*run)(void);
	void (*reset)(void);
	size_t (*stateSize)(void);
	bool (*save)(void*, size_t);
	bool (*restore)(const void*, size_t);
	void (*attach)(struct ArqCableShared* shared, unsigned side);
};

// Declares the second copy's functions and defines `arqPairCore` from them, with the core's attach
// function, exported as retro_<attach> so the second copy keeps it as arqpair_retro_<attach>: it
// takes (struct ArqCableShared*, unsigned side). Only where the build links the second copy in.
#define ARQ_PAIR_CORE(attach) \
	void arqpair_retro_set_environment(retro_environment_t); \
	void arqpair_retro_set_video_refresh(retro_video_refresh_t); \
	void arqpair_retro_set_audio_sample(retro_audio_sample_t); \
	void arqpair_retro_set_audio_sample_batch(retro_audio_sample_batch_t); \
	void arqpair_retro_set_input_poll(retro_input_poll_t); \
	void arqpair_retro_set_input_state(retro_input_state_t); \
	void arqpair_retro_init(void); \
	void arqpair_retro_deinit(void); \
	bool arqpair_retro_load_game(const struct retro_game_info*); \
	void arqpair_retro_unload_game(void); \
	void arqpair_retro_run(void); \
	void arqpair_retro_reset(void); \
	size_t arqpair_retro_serialize_size(void); \
	bool arqpair_retro_serialize(void*, size_t); \
	bool arqpair_retro_unserialize(const void*, size_t); \
	void arqpair_retro_##attach(struct ArqCableShared*, unsigned); \
	static const struct ArqPairCore arqPairCore = { arqpair_retro_set_environment, arqpair_retro_set_video_refresh, \
		arqpair_retro_set_audio_sample, arqpair_retro_set_audio_sample_batch, arqpair_retro_set_input_poll, \
		arqpair_retro_set_input_state, arqpair_retro_init, arqpair_retro_deinit, arqpair_retro_load_game, \
		arqpair_retro_unload_game, arqpair_retro_run, arqpair_retro_reset, arqpair_retro_serialize_size, \
		arqpair_retro_serialize, arqpair_retro_unserialize, arqpair_retro_##attach }

struct ArqPairSetup {
	retro_environment_t environment; // the frontend's
	const char* saveDir;             // the second console's save folder
	uint64_t lookahead;              // the cable's (common/cable.h)
	size_t soundFrames;              // the most sound frames it gives in a frame that are kept
	// The value the second console sees for an option, or NULL for the frontend's
	const char* (*option)(const char* key);
	// Its controls, or NULL for player 2's joypad as given each frame (arqPairFrameStart)
	retro_input_state_t input;
};

// Starts the second console on the game, with the cable given to it (side 1); the caller gives its own
// copy side 0 (arqCableTogether(arqPairCable(), 0)) and lets go of it once stopped.
bool arqPairStart(const struct ArqPairCore* core, const struct ArqPairSetup* setup, const struct retro_game_info* game,
	char* error, size_t errorSize);
void arqPairStop(void);
bool arqPairRunning(void);
struct ArqCableShared* arqPairCable(void);
// The second console's frame runs between these, at the same time as the first's (buttons: player 2's,
// RetroArch's joypad ids, or NULL)
void arqPairFrameStart(const int16_t buttons[16]);
void arqPairFrameEnd(void);
// Its last picture (XRGB8888) and sound
const uint32_t* arqPairPicture(unsigned* w, unsigned* h);
const int16_t* arqPairSound(size_t* frames);
void arqPairReset(void);
// Its next look at whether options changed says they did
void arqPairOptionsChanged(void);
// A state: the second console's, then what's on the cable
size_t arqPairStateSize(void);
bool arqPairSave(uint8_t* data);
bool arqPairLoad(const uint8_t* data, size_t size);

#endif
