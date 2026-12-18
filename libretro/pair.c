/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#include "pair.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
	struct ArqPairCore core;
	struct ArqPairSetup setup;
	char saveDir[1024];
	pthread_t thread;
	pthread_mutex_t lock;
	pthread_cond_t wake;
	bool go, done, quit, running, updated;
	uint32_t* frame;
	unsigned w, h;
	int16_t* sound;
	size_t soundFrames;
	int16_t buttons[16]; // player 2's, as read for this frame
	struct ArqCableShared* cable;
} pair = { .lock = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER };

static bool pairEnvironment(unsigned cmd, void* data) {
	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
	case RETRO_ENVIRONMENT_SET_MESSAGE:
	case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
		return pair.setup.environment(cmd, data);
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char**) data = pair.saveDir;
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable* const v = data;
		const char* const value = pair.setup.option ? pair.setup.option(v->key) : NULL;
		if (value) {
			v->value = value;
			return true;
		}
		return pair.setup.environment(cmd, data);
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool*) data = pair.updated;
		pair.updated = false;
		return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return *(const enum retro_pixel_format*) data == RETRO_PIXEL_FORMAT_XRGB8888;
	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		*(bool*) data = false;
		return true;
	case RETRO_ENVIRONMENT_SET_GEOMETRY:
	case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
	case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
	case RETRO_ENVIRONMENT_SET_VARIABLES:
	case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
	case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
	case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
	case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
	case RETRO_ENVIRONMENT_SET_ROTATION:
		return true;
	}
	return false;
}

static void pairVideo(const void* data, unsigned w, unsigned h, size_t pitch) {
	if (!data || data == RETRO_HW_FRAME_BUFFER_VALID || w == 0 || h == 0) {
		return;
	}
	if (w != pair.w || h != pair.h) {
		free(pair.frame);
		pair.frame = malloc((size_t) w * h * sizeof(uint32_t));
		pair.w = pair.frame ? w : 0;
		pair.h = pair.frame ? h : 0;
	}
	for (unsigned y = 0; pair.frame && y < h; ++y) {
		memcpy(pair.frame + (size_t) y * w, (const uint8_t*) data + (size_t) y * pitch, w * sizeof(uint32_t));
	}
}

static void pairAudio(int16_t left, int16_t right) {
	if (pair.sound && pair.soundFrames < pair.setup.soundFrames) {
		pair.sound[2 * pair.soundFrames] = left;
		pair.sound[2 * pair.soundFrames + 1] = right;
		pair.soundFrames++;
	}
}

static size_t pairAudioBatch(const int16_t* data, size_t frames) {
	size_t const room = pair.setup.soundFrames - pair.soundFrames;
	size_t const n = frames < room ? frames : room;
	if (pair.sound && n) {
		memcpy(pair.sound + 2 * pair.soundFrames, data, n * 2 * sizeof(int16_t));
		pair.soundFrames += n;
	}
	return frames;
}

static void pairPoll(void) {
}

// Player 2's controller, as read for the frame before it began
static int16_t pairInput(unsigned port, unsigned device, unsigned index, unsigned id) {
	return port == 0 && device == RETRO_DEVICE_JOYPAD && index == 0 && id < 16 ? pair.buttons[id] : 0;
}

static void* pairThread(void* unused) {
	(void) unused;
	pthread_mutex_lock(&pair.lock);
	for (;;) {
		while (!pair.go && !pair.quit) {
			pthread_cond_wait(&pair.wake, &pair.lock);
		}
		if (pair.quit) {
			break;
		}
		pair.go = false;
		pthread_mutex_unlock(&pair.lock);
		pair.soundFrames = 0;
		pair.core.run();
		pthread_mutex_lock(&pair.lock);
		pair.done = true;
		pthread_cond_broadcast(&pair.wake);
	}
	pthread_mutex_unlock(&pair.lock);
	return NULL;
}

void arqPairStop(void) {
	if (pair.running) {
		pthread_mutex_lock(&pair.lock);
		pair.quit = true;
		pthread_cond_broadcast(&pair.wake);
		pthread_mutex_unlock(&pair.lock);
		pthread_join(pair.thread, NULL);
		pair.core.unload();
		pair.core.deinit();
		pair.running = false;
	}
	free(pair.frame);
	pair.frame = NULL;
	pair.w = pair.h = 0;
	free(pair.sound);
	pair.sound = NULL;
	pair.soundFrames = 0;
	if (pair.cable) {
		arqCableSharedFree(pair.cable);
		pair.cable = NULL;
	}
}

bool arqPairStart(const struct ArqPairCore* core, const struct ArqPairSetup* setup, const struct retro_game_info* game,
	char* error, size_t errorSize) {
	arqPairStop();
	pair.core = *core;
	pair.setup = *setup;
	snprintf(pair.saveDir, sizeof pair.saveDir, "%s", setup->saveDir ? setup->saveDir : "");
	pair.sound = setup->soundFrames ? malloc(setup->soundFrames * 2 * sizeof(int16_t)) : NULL;
	pair.cable = arqCableSharedNew(setup->lookahead);
	if (!pair.cable || (setup->soundFrames && !pair.sound)) {
		arqPairStop();
		snprintf(error, errorSize, "not enough memory for the second console");
		return false;
	}
	pair.updated = false;
	pair.core.setEnvironment(pairEnvironment);
	pair.core.setVideo(pairVideo);
	pair.core.setAudio(pairAudio);
	pair.core.setAudioBatch(pairAudioBatch);
	pair.core.setPoll(pairPoll);
	pair.core.setInput(setup->input ? setup->input : pairInput);
	pair.core.init();
	pair.core.attach(pair.cable, 1);
	if (!pair.core.load(game)) {
		pair.core.deinit();
		arqPairStop();
		snprintf(error, errorSize, "the second console couldn't start the game");
		return false;
	}
	pair.go = pair.done = pair.quit = false;
	if (pthread_create(&pair.thread, NULL, pairThread, NULL) != 0) {
		pair.core.unload();
		pair.core.deinit();
		arqPairStop();
		snprintf(error, errorSize, "can't start the second console's thread");
		return false;
	}
	pair.running = true;
	return true;
}

bool arqPairRunning(void) {
	return pair.running;
}

struct ArqCableShared* arqPairCable(void) {
	return pair.cable;
}

void arqPairFrameStart(const int16_t buttons[16]) {
	if (!pair.running) {
		return;
	}
	if (buttons) {
		memcpy(pair.buttons, buttons, sizeof pair.buttons);
	}
	pthread_mutex_lock(&pair.lock);
	pair.go = true;
	pair.done = false;
	pthread_cond_broadcast(&pair.wake);
	pthread_mutex_unlock(&pair.lock);
}

void arqPairFrameEnd(void) {
	if (!pair.running) {
		return;
	}
	pthread_mutex_lock(&pair.lock);
	while (!pair.done) {
		pthread_cond_wait(&pair.wake, &pair.lock);
	}
	pthread_mutex_unlock(&pair.lock);
}

const uint32_t* arqPairPicture(unsigned* w, unsigned* h) {
	*w = pair.w;
	*h = pair.h;
	return pair.frame;
}

const int16_t* arqPairSound(size_t* frames) {
	*frames = pair.soundFrames;
	return pair.sound;
}

void arqPairReset(void) {
	if (pair.running) {
		pair.core.reset();
		arqCableSharedReset(pair.cable);
	}
}

void arqPairOptionsChanged(void) {
	pair.updated = true;
}

size_t arqPairStateSize(void) {
	return pair.running ? 4 + pair.core.stateSize() + arqCableSharedStateSize() : 0;
}

bool arqPairSave(uint8_t* data) {
	uint32_t const size = (uint32_t) pair.core.stateSize();
	memcpy(data, &size, 4);
	if (!pair.core.save(data + 4, size)) {
		return false;
	}
	arqCableSharedSave(pair.cable, data + 4 + size);
	return true;
}

bool arqPairLoad(const uint8_t* data, size_t size) {
	uint32_t pairSize;
	if (!pair.running || size < arqPairStateSize()) {
		return false;
	}
	memcpy(&pairSize, data, 4);
	if (pairSize != pair.core.stateSize() || !pair.core.restore(data + 4, pairSize)) {
		return false;
	}
	arqCableSharedLoad(pair.cable, data + 4 + pairSize);
	return true;
}
