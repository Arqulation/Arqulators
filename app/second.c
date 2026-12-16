/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// A second screen: on a device with two displays, a core whose picture holds two screens (its
// secondScreen hook says where each is) shows one in the main window and the other full screen in
// a window of its own on the other display. The window's title ends in "Bottom Screen", which is
// what ROCKNIX's compositor script looks for to put a window on the lower panel; elsewhere it opens
// on the display the main window isn't on.
//
// The second window draws with an SDL renderer of its own, from the picture as the CPU has it (read
// back from the GPU when the core drew it there). Its OpenGL context, where SDL's renderer has one,
// is current only while it draws: whatever was current before is made current again. Touches and
// the mouse on it point into the second screen's part of the picture.

#include "frontend.h"

#include "app-hooks.h"
#include "draw.h"

static SDL_Window* window;
static SDL_Renderer* renderer;
static SDL_Texture* texture;
static int textureW, textureH;
static Uint32 textureFormat;
// Where each screen is in the picture, in fractions of its width and height: x, y, w, h.
static float mainPart[4], secondPart[4];
// The main window's size, as it last drew, in its pixels.
static int mainW, mainH;
// The pointer on the second window, as a fraction across its screen.
static struct {
	bool down;
	bool mouse;
	SDL_FingerID id;
	float x, y;
} touch;

bool secondWanted(void) {
	return settings.secondScreen && appHooks.secondScreen && SDL_GetNumVideoDisplays() >= 2;
}

bool secondActive(void) {
	return window != NULL;
}

static void closeWindow(void) {
	if (texture) {
		SDL_DestroyTexture(texture);
		texture = NULL;
	}
	if (renderer) {
		SDL_DestroyRenderer(renderer);
		renderer = NULL;
	}
	if (window) {
		SDL_DestroyWindow(window);
		window = NULL;
	}
	touch.down = false;
}

void secondStop(void) {
#ifdef APP_GFX
	SDL_GLContext const context = SDL_GL_GetCurrentContext();
	SDL_Window* const current = SDL_GL_GetCurrentWindow();
	closeWindow();
	if (context) {
		SDL_GL_MakeCurrent(current, context);
	}
#else
	closeWindow();
#endif
}

static bool openWindow(void) {
	int const displays = SDL_GetNumVideoDisplays();
	int const mainDisplay = SDL_GetWindowDisplayIndex(app.window);
	int const display = mainDisplay == 0 ? 1 : 0;
	if (display >= displays) {
		return false;
	}
	// Full-screen windows mustn't minimize when the other one takes the focus (a touch on it).
	SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
	window = SDL_CreateWindow(APP_NAME " - Bottom Screen", SDL_WINDOWPOS_CENTERED_DISPLAY(display), SDL_WINDOWPOS_CENTERED_DISPLAY(display),
	                          640, 480, SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_ALLOW_HIGHDPI);
	if (!window) {
		return false;
	}
	renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);
	if (!renderer) {
		renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
	}
	if (!renderer) {
		closeWindow();
		return false;
	}
	// The main window keeps the keyboard and controllers' focus.
	SDL_RaiseWindow(app.window);
	return true;
}

static Uint32 sdlFormat(void) {
	switch (app.format) {
	case RETRO_PIXEL_FORMAT_RGB565:
		return SDL_PIXELFORMAT_RGB565;
	case RETRO_PIXEL_FORMAT_0RGB1555:
		return SDL_PIXELFORMAT_RGB555;
	default:
		return SDL_PIXELFORMAT_ARGB8888;
	}
}

// A display's pixels per millimetre, 0 when it doesn't say or says something unlikely.
static float pixelsPerMm(SDL_Window* on) {
	float dpi = 0;
	int const display = on ? SDL_GetWindowDisplayIndex(on) : -1;
	if (display < 0 || SDL_GetDisplayDPI(display, &dpi, NULL, NULL) != 0 || dpi < 50 || dpi > 2000) {
		return 0;
	}
	return dpi / 25.4f;
}

// A screen's part of the picture, in the picture's pixels, its width as the console's shape has it.
static void partSize(const float part[4], float* w, float* h) {
	float const aspect = app.geometry.aspect_ratio > 0 ? app.geometry.aspect_ratio : (float) app.gameWidth / app.gameHeight;
	*w = part[2] * app.gameHeight * aspect;
	*h = part[3] * app.gameHeight;
}

// How many of each window's pixels a picture pixel is: with Screen Sizes' Each Fills Its Display, each
// as large as its window allows; else both screens the same size to the eye, as large as the smaller
// fit allows. With each display's size known, the same millimetres; otherwise
// the same pixels, in whole numbers with Integer Scaling.
static void scales(float* mainScale, float* secondScale) {
	int sw = 0, sh = 0;
	if (renderer) {
		SDL_GetRendererOutputSize(renderer, &sw, &sh);
	}
	float mw, mh, pw, ph;
	partSize(mainPart, &mw, &mh);
	partSize(secondPart, &pw, &ph);
	float const fitSecond = SDL_min(sw / pw, sh / ph);
	// Before the main window has drawn with it open, the second window's own fit.
	float const fitMain = mainW > 0 && mainH > 0 ? SDL_min(mainW / mw, mainH / mh) : fitSecond * 100;
	float const mainMm = pixelsPerMm(app.window), secondMm = pixelsPerMm(window);
	if (settings.secondFill) {
		*mainScale = fitMain < fitSecond * 100 ? fitMain : fitSecond;
		*secondScale = fitSecond;
		if (settings.integerScale) {
			*mainScale = *mainScale >= 1 ? SDL_floorf(*mainScale) : *mainScale;
			*secondScale = *secondScale >= 1 ? SDL_floorf(*secondScale) : *secondScale;
		}
		return;
	}
	if (mainMm > 0 && secondMm > 0 && !settings.integerScale) {
		float const mm = SDL_min(fitMain / mainMm, fitSecond / secondMm);
		*mainScale = mm * mainMm;
		*secondScale = mm * secondMm;
		return;
	}
	float common = SDL_min(fitMain, fitSecond);
	if (settings.integerScale && common >= 1) {
		common = SDL_floorf(common);
	}
	*mainScale = *secondScale = common;
}

// Where the second screen's part of the picture goes in its window, width by height: the shared
// scale, or the whole window with Fill the Window.
static SDL_Rect placement(int width, int height) {
	SDL_Rect to = { 0, 0, width, height };
	if (!settings.stretch) {
		float mainScale, secondScale, pw, ph;
		scales(&mainScale, &secondScale);
		partSize(secondPart, &pw, &ph);
		to.w = (int) (pw * secondScale + 0.5f);
		to.h = (int) (ph * secondScale + 0.5f);
	}
	to.x = (width - to.w) / 2;
	to.y = (height - to.h) / 2;
	return to;
}

void secondUpdate(void) {
	bool const want = secondWanted() && app.loaded && app.gameWidth > 0 && appHooks.secondScreen(mainPart, secondPart);
	if (!want) {
		if (window) {
			secondStop();
		}
		return;
	}
#ifdef APP_GFX
	SDL_GLContext const context = SDL_GL_GetCurrentContext();
	SDL_Window* const current = SDL_GL_GetCurrentWindow();
#endif
	if (!window && !openWindow()) {
		return;
	}
	// The picture as the CPU has it.
	if ((app.hardwareTexture || app.pictureStale) && !pictureRead()) {
		goto done;
	}
	if (!app.picture) {
		goto done;
	}
	int const sx = (int) (secondPart[0] * app.gameWidth), sy = (int) (secondPart[1] * app.gameHeight);
	int const sw = (int) (secondPart[2] * app.gameWidth), sh = (int) (secondPart[3] * app.gameHeight);
	Uint32 const format = sdlFormat();
	if (sw <= 0 || sh <= 0) {
		goto done;
	}
	if (!texture || textureW != sw || textureH != sh || textureFormat != format) {
		if (texture) {
			SDL_DestroyTexture(texture);
		}
		bool const smooth = settings.filter != FILTER_SHARP;
		SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, smooth ? "linear" : "nearest");
		texture = SDL_CreateTexture(renderer, format, SDL_TEXTUREACCESS_STREAMING, sw, sh);
		SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
		textureW = sw;
		textureH = sh;
		textureFormat = format;
		if (!texture) {
			goto done;
		}
	}
	int const bytes = SDL_BYTESPERPIXEL(format);
	SDL_UpdateTexture(texture, NULL, app.picture + (size_t) sy * app.picturePitch + (size_t) sx * bytes, (int) app.picturePitch);
	int width, height;
	SDL_GetRendererOutputSize(renderer, &width, &height);
	SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
	SDL_RenderClear(renderer);
	SDL_Rect const to = placement(width, height);
	SDL_RenderCopy(renderer, texture, NULL, &to);
	SDL_RenderPresent(renderer);
done:
#ifdef APP_GFX
	if (context) {
		SDL_GL_MakeCurrent(current, context);
	}
#endif
	return;
}

// Where the main window shows the picture, width by height: the main screen's part at the shared
// scale (or filling the window with Fill the Window) in the middle, the rest past the window's edges.
bool secondMainRect(int width, int height, SDL_Rect* to) {
	if (!window) {
		return false;
	}
	mainW = width;
	mainH = height;
	float pw = (float) width, ph = (float) height;
	if (!settings.stretch) {
		float mainScale, secondScale;
		scales(&mainScale, &secondScale);
		partSize(mainPart, &pw, &ph);
		pw *= mainScale;
		ph *= mainScale;
	}
	to->w = (int) (pw / mainPart[2] + 0.5f);
	to->h = (int) (ph / mainPart[3] + 0.5f);
	to->x = (int) ((width - pw) / 2 - mainPart[0] * to->w);
	to->y = (int) ((height - ph) / 2 - mainPart[1] * to->h);
	return true;
}

// A touch or the mouse's left button on the second window: true when it was the second window's.
bool secondEvent(const SDL_Event* event) {
	if (!window) {
		return false;
	}
	Uint32 const id = SDL_GetWindowID(window);
	// The placement is in the renderer's pixels; the mouse comes in the window's.
	int width, height, ww, wh;
	SDL_GetRendererOutputSize(renderer, &width, &height);
	SDL_GetWindowSize(window, &ww, &wh);
	float const mx = ww > 0 ? (float) width / ww : 1, my = wh > 0 ? (float) height / wh : 1;
	SDL_Rect const to = placement(width, height);
	switch (event->type) {
	case SDL_FINGERDOWN:
	case SDL_FINGERMOTION:
	case SDL_FINGERUP: {
		if (event->tfinger.windowID != id) {
			return false;
		}
		float const x = event->tfinger.x * width, y = event->tfinger.y * height;
		if (event->type == SDL_FINGERDOWN && !touch.down) {
			touch.down = true;
			touch.mouse = false;
			touch.id = event->tfinger.fingerId;
		}
		if (touch.down && !touch.mouse && touch.id == event->tfinger.fingerId) {
			touch.x = to.w > 0 ? (x - to.x) / to.w : 0;
			touch.y = to.h > 0 ? (y - to.y) / to.h : 0;
			if (event->type == SDL_FINGERUP) {
				touch.down = false;
			}
		}
		return true;
	}
	case SDL_MOUSEBUTTONDOWN:
	case SDL_MOUSEBUTTONUP:
		if (event->button.windowID != id) {
			return false;
		}
		if (event->button.which != SDL_TOUCH_MOUSEID && event->button.button == SDL_BUTTON_LEFT) {
			touch.down = event->type == SDL_MOUSEBUTTONDOWN;
			touch.mouse = true;
			touch.x = to.w > 0 ? (event->button.x * mx - to.x) / to.w : 0;
			touch.y = to.h > 0 ? (event->button.y * my - to.y) / to.h : 0;
		}
		return true;
	case SDL_MOUSEMOTION:
		if (event->motion.windowID != id) {
			return false;
		}
		if (touch.down && touch.mouse) {
			touch.x = to.w > 0 ? (event->motion.x * mx - to.x) / to.w : 0;
			touch.y = to.h > 0 ? (event->motion.y * my - to.y) / to.h : 0;
		}
		return true;
	case SDL_WINDOWEVENT:
		// Closing it closes it alone; the setting brings it back on the next game.
		if (event->window.windowID == id && event->window.event == SDL_WINDOWEVENT_CLOSE) {
			secondStop();
			return true;
		}
		return event->window.windowID == id;
	default:
		return false;
	}
}

// The core's pointer from the second window: -0x7FFF to 0x7FFF across the whole picture.
bool secondPointer(int* x, int* y) {
	if (!window || !touch.down) {
		return false;
	}
	float const u = SDL_max(0.0f, SDL_min(1.0f, touch.x)), v = SDL_max(0.0f, SDL_min(1.0f, touch.y));
	float const px = (secondPart[0] + u * secondPart[2]) * 2 - 1, py = (secondPart[1] + v * secondPart[3]) * 2 - 1;
	*x = (int) (SDL_max(-1.0f, SDL_min(1.0f, px)) * 0x7FFF);
	*y = (int) (SDL_max(-1.0f, SDL_min(1.0f, py)) * 0x7FFF);
	return true;
}
