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
//
// On Android, where the app has one window, the second screen is a Presentation on the other display
// (Second.java) holding a surface: the second screen's part of the picture is copied into it at its own
// size, the surface sized and placed on the display as the window's picture would be, and the display's
// compositor scales it. Touches on it come from Java.

#include "frontend.h"

#include "app-hooks.h"
#include "draw.h"

#ifdef __ANDROID__
#include <android/native_window_jni.h>
#include <jni.h>
#endif

#ifdef __ANDROID__
// From Java's UI thread: the other display (count 0 or 1), its size in pixels, each display's dots per
// inch, the surface (under surfaceLock, which drawing holds), and the touch.
static volatile int otherDisplays, otherW, otherH;
static volatile float mainDpi, otherDpi;
static SDL_mutex* surfaceLock;
static ANativeWindow* surface;
static volatile bool surfaceReady;
// The surface's buffer as last set, reset with each new surface.
static int bufferW, bufferH, bufferFormat;
// Whether Java was asked to show it, and where it was last placed.
static bool shown, begun;
static SDL_Rect placed;
#else
static SDL_Window* window;
static SDL_Renderer* renderer;
static SDL_Texture* texture;
static int textureW, textureH;
static Uint32 textureFormat;
#endif
// Where each screen is in the picture, in fractions of its width and height: x, y, w, h.
static float mainPart[4], secondPart[4];
// The main window's size, as it last drew, in its pixels.
static int mainW, mainH;
// The pointer on the second window, as a fraction across its screen. A touch counts as held until
// heldUntil, so the core sees it however quickly it lifts (as touch.c does with the main window's).
enum { TAP_MS = 50 };
static struct {
	volatile bool down;
	bool mouse;
	SDL_FingerID id;
	volatile float x, y;
	volatile Uint32 heldUntil;
} touch;

#ifdef __ANDROID__
static jclass secondClass(JNIEnv* env) {
	static jclass found;
	if (!found && env) {
		jclass const local = (*env)->FindClass(env, APP_JAVA_PATH "/Second");
		if (!local) {
			if ((*env)->ExceptionCheck(env)) {
				(*env)->ExceptionClear(env);
			}
			return NULL;
		}
		found = (*env)->NewGlobalRef(env, local);
		(*env)->DeleteLocalRef(env, local);
	}
	return found;
}

// Calls Second's static method name, of signature sig, from the app's thread.
static void callSecond(const char* name, const char* sig, ...) {
	JNIEnv* const env = SDL_AndroidGetJNIEnv();
	jclass const second = secondClass(env);
	jmethodID const method = second ? (*env)->GetStaticMethodID(env, second, name, sig) : NULL;
	if (!method) {
		if (env && (*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
		}
		return;
	}
	va_list args;
	va_start(args, sig);
	(*env)->CallStaticVoidMethodV(env, second, method, args);
	va_end(args);
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env);
	}
}

static void JNICALL nativeDisplays(JNIEnv* env, jclass cls, jint count, jint width, jint height, jfloat main, jfloat other) {
	(void) env;
	(void) cls;
	otherW = width;
	otherH = height;
	mainDpi = main;
	otherDpi = other;
	otherDisplays = count;
}

static void JNICALL nativeSurface(JNIEnv* env, jclass cls, jobject to) {
	(void) cls;
	ANativeWindow* const next = to ? ANativeWindow_fromSurface(env, to) : NULL;
	SDL_LockMutex(surfaceLock);
	if (surface) {
		ANativeWindow_release(surface);
	}
	surface = next;
	bufferW = bufferH = bufferFormat = 0;
	surfaceReady = next != NULL;
	if (!next) {
		touch.down = false;
	}
	SDL_UnlockMutex(surfaceLock);
}

static void JNICALL nativeTouch(JNIEnv* env, jclass cls, jboolean down, jfloat x, jfloat y) {
	(void) env;
	(void) cls;
	touch.x = x;
	touch.y = y;
	if (down && !touch.down) {
		touch.heldUntil = SDL_GetTicks() + TAP_MS;
	}
	touch.down = down;
}

// Once: Second's natives, then it starts watching the displays.
static void beginJava(void) {
	if (begun) {
		return;
	}
	begun = true;
	surfaceLock = SDL_CreateMutex();
	JNIEnv* const env = SDL_AndroidGetJNIEnv();
	jclass const second = secondClass(env);
	if (!second || !surfaceLock) {
		return;
	}
	JNINativeMethod const natives[] = {
		{ "nativeDisplays", "(IIIFF)V", (void*) nativeDisplays },
		{ "nativeSurface", "(Landroid/view/Surface;)V", (void*) nativeSurface },
		{ "nativeTouch", "(ZFF)V", (void*) nativeTouch },
	};
	if ((*env)->RegisterNatives(env, second, natives, SDL_arraysize(natives)) != 0) {
		(*env)->ExceptionClear(env);
		return;
	}
	callSecond("begin", "()V");
}

bool secondWanted(void) {
	if (!settings.secondScreen || !appHooks.secondScreen) {
		return false;
	}
	beginJava();
	return otherDisplays > 0;
}

bool secondActive(void) {
	return shown && surfaceReady;
}

void secondStop(void) {
	if (shown) {
		callSecond("show", "(Z)V", (jboolean) false);
		shown = false;
	}
	placed = (SDL_Rect) { 0 };
	touch.down = false;
}

static void outputSize(int* w, int* h) {
	*w = otherW;
	*h = otherH;
}

static float reportedDpi(bool main) {
	float const dpi = main ? mainDpi : otherDpi;
	return dpi < 50 || dpi > 2000 ? 0 : dpi;
}
#else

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

static void outputSize(int* w, int* h) {
	*w = *h = 0;
	if (renderer) {
		SDL_GetRendererOutputSize(renderer, w, h);
	}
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

// The dots per inch the main window's display reports, or the second window's (where it would open,
// before it has), 0 when it doesn't say or says something unlikely.
static float reportedDpi(bool main) {
	float dpi = 0;
	int display = app.window ? SDL_GetWindowDisplayIndex(app.window) : -1;
	if (!main) {
		display = window ? SDL_GetWindowDisplayIndex(window) : display == 0 ? 1 : 0;
	}
	if (display < 0 || display >= SDL_GetNumVideoDisplays() || SDL_GetDisplayDPI(display, &dpi, NULL, NULL) != 0 || dpi < 50 ||
	    dpi > 2000) {
		return 0;
	}
	return dpi;
}
#endif

int secondReportedDpi(bool main) {
	return (int) (reportedDpi(main) + 0.5f);
}

// A display's pixels per millimetre: as Main Display DPI or Second Display DPI sets it, else as it
// reports; 0 when neither says.
static float mainPixelsPerMm(void) {
	return (settings.mainDpi ? settings.mainDpi : reportedDpi(true)) / 25.4f;
}

static float secondPixelsPerMm(void) {
	return (settings.secondDpi ? settings.secondDpi : reportedDpi(false)) / 25.4f;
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
	int sw, sh;
	outputSize(&sw, &sh);
	float mw, mh, pw, ph;
	partSize(mainPart, &mw, &mh);
	partSize(secondPart, &pw, &ph);
	float const fitSecond = SDL_min(sw / pw, sh / ph);
	// Before the main window has drawn with it open, the second window's own fit.
	float const fitMain = mainW > 0 && mainH > 0 ? SDL_min(mainW / mw, mainH / mh) : fitSecond * 100;
	float const mainMm = mainPixelsPerMm(), secondMm = secondPixelsPerMm();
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

#ifdef __ANDROID__
// The second screen's part of the picture, copied into the surface's buffer: RGB565 as it is, 0RGB1555
// widened to it, XRGB8888 with red and blue swapped for the buffer's RGBX.
static void copyPart(const ANativeWindow_Buffer* to, const uint8_t* from, int w, int h) {
	for (int y = 0; y < h; y++) {
		const uint8_t* const row = from + (size_t) y * app.picturePitch;
		if (app.format == RETRO_PIXEL_FORMAT_XRGB8888) {
			uint32_t* const out = (uint32_t*) to->bits + (size_t) y * to->stride;
			const uint32_t* const in = (const uint32_t*) row;
			for (int x = 0; x < w; x++) {
				uint32_t const p = in[x];
				out[x] = 0xFF000000u | (p & 0x0000FF00u) | ((p >> 16) & 0xFFu) | ((p & 0xFFu) << 16);
			}
		} else {
			uint16_t* const out = (uint16_t*) to->bits + (size_t) y * to->stride;
			const uint16_t* const in = (const uint16_t*) row;
			if (app.format == RETRO_PIXEL_FORMAT_RGB565) {
				memcpy(out, in, (size_t) w * 2);
			} else {
				for (int x = 0; x < w; x++) {
					uint16_t const p = in[x];
					out[x] = (uint16_t) (((p & 0x7FE0u) << 1) | ((p >> 4) & 0x20u) | (p & 0x1Fu));
				}
			}
		}
	}
}

void secondUpdate(void) {
	bool const want = secondWanted() && app.loaded && app.gameWidth > 0 && appHooks.secondScreen(mainPart, secondPart);
	if (!want) {
		secondStop();
		return;
	}
	if (!shown) {
		callSecond("show", "(Z)V", (jboolean) true);
		shown = true;
	}
	// The surface's place on the display, as the window's picture would be.
	int width, height;
	outputSize(&width, &height);
	if (width > 0 && height > 0) {
		SDL_Rect const to = placement(width, height);
		if (to.x != placed.x || to.y != placed.y || to.w != placed.w || to.h != placed.h) {
			placed = to;
			callSecond("place", "(IIII)V", to.x, to.y, to.w, to.h);
		}
	}
	if (!surfaceReady) {
		return;
	}
	if ((app.hardwareTexture || app.pictureStale) && !pictureRead()) {
		return;
	}
	if (!app.picture) {
		return;
	}
	int const sx = (int) (secondPart[0] * app.gameWidth), sy = (int) (secondPart[1] * app.gameHeight);
	int const sw = (int) (secondPart[2] * app.gameWidth), sh = (int) (secondPart[3] * app.gameHeight);
	if (sw <= 0 || sh <= 0) {
		return;
	}
	bool const wide = app.format == RETRO_PIXEL_FORMAT_XRGB8888;
	int const format = wide ? WINDOW_FORMAT_RGBX_8888 : WINDOW_FORMAT_RGB_565;
	SDL_LockMutex(surfaceLock);
	if (surface) {
		if (bufferW != sw || bufferH != sh || bufferFormat != format) {
			ANativeWindow_setBuffersGeometry(surface, sw, sh, format);
			bufferW = sw;
			bufferH = sh;
			bufferFormat = format;
		}
		ANativeWindow_Buffer buffer;
		if (ANativeWindow_lock(surface, &buffer, NULL) == 0) {
			if (buffer.width >= sw && buffer.height >= sh) {
				copyPart(&buffer, app.picture + (size_t) sy * app.picturePitch + (size_t) sx * (wide ? 4 : 2), sw, sh);
			}
			ANativeWindow_unlockAndPost(surface);
		}
	}
	SDL_UnlockMutex(surfaceLock);
}

bool secondEvent(const SDL_Event* event) {
	(void) event;
	return false;
}
#else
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
#endif

// Where the main window shows the picture, width by height: the main screen's part at the shared
// scale (or filling the window with Fill the Window) in the middle, the rest past the window's edges.
bool secondMainRect(int width, int height, SDL_Rect* to) {
	if (!secondActive()) {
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

// With the second screen open, black over the main window wherever the picture drawn at to shows
// more than the main screen's part: the second screen's part would show there when the main one
// doesn't fill the window.
void secondMainCover(int width, int height, SDL_Rect to) {
	if (!secondActive()) {
		return;
	}
	float const x0 = to.x + mainPart[0] * to.w, y0 = to.y + mainPart[1] * to.h;
	float const x1 = x0 + mainPart[2] * to.w, y1 = y0 + mainPart[3] * to.h;
	SDL_Color const black = { 0, 0, 0, 255 };
	if (y0 > 0) {
		drawFill((SDL_FRect) { 0, 0, (float) width, y0 }, black);
	}
	if (y1 < height) {
		drawFill((SDL_FRect) { 0, y1, (float) width, height - y1 }, black);
	}
	if (x0 > 0) {
		drawFill((SDL_FRect) { 0, y0, x0, y1 - y0 }, black);
	}
	if (x1 < width) {
		drawFill((SDL_FRect) { x1, y0, width - x1, y1 - y0 }, black);
	}
}

#ifndef __ANDROID__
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
			touch.heldUntil = SDL_GetTicks() + TAP_MS;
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

#endif

// The core's pointer from the second window: -0x7FFF to 0x7FFF across the whole picture.
bool secondPointer(int* x, int* y) {
	if (!secondActive() || (!touch.down && SDL_TICKS_PASSED(SDL_GetTicks(), touch.heldUntil))) {
		return false;
	}
	float const u = SDL_max(0.0f, SDL_min(1.0f, touch.x)), v = SDL_max(0.0f, SDL_min(1.0f, touch.y));
	float const px = (secondPart[0] + u * secondPart[2]) * 2 - 1, py = (secondPart[1] + v * secondPart[3]) * 2 - 1;
	*x = (int) (SDL_max(-1.0f, SDL_min(1.0f, px)) * 0x7FFF);
	*y = (int) (SDL_max(-1.0f, SDL_min(1.0f, py)) * 0x7FFF);
	return true;
}
