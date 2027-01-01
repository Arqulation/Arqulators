/* Copyright (c) 2026 Magnominus
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The device's microphone (SDL's recording) and camera (Video4Linux, or Android's own) for the core (frontend.h). Each is
// opened when the core asks and closed when it's done. Android asks the player first, and only in an app whose app.cmake
// has APP_MICROPHONE or APP_CAMERA.

#include "frontend.h"

// --- Microphone

#if !defined(__ANDROID__) || defined(APP_MICROPHONE)
struct retro_microphone {
	SDL_AudioDeviceID device;
	unsigned rate;
	bool on;
};
static struct retro_microphone microphone;   // (one is all that any core opens)

static void RETRO_CALLCONV microphoneClose(retro_microphone_t* m) {
	if (m && m->device) {
		SDL_CloseAudioDevice(m->device);
		memset(m, 0, sizeof(*m));
	}
}
static retro_microphone_t* RETRO_CALLCONV microphoneOpen(const retro_microphone_params_t* wanted) {
	if (microphone.device) {
		return NULL;
	}
#ifdef __ANDROID__
	if (!SDL_AndroidRequestPermission("android.permission.RECORD_AUDIO")) {
		return NULL;
	}
#endif
	SDL_AudioSpec const spec = { .freq = wanted && wanted->rate ? (int) wanted->rate : 44100, .format = AUDIO_S16SYS, .channels = 1, .samples = 512 };
	SDL_AudioSpec given;
	if (!SDL_WasInit(SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
		return NULL;
	}
	microphone.device = SDL_OpenAudioDevice(NULL, 1, &spec, &given, 0);   // (converted to just that)
	microphone.rate = (unsigned) spec.freq;
	return microphone.device ? &microphone : NULL;
}
static bool RETRO_CALLCONV microphoneParameters(const retro_microphone_t* m, retro_microphone_params_t* to) {
	if (!m || !m->device || !to) {
		return false;
	}
	to->rate = m->rate;
	return true;
}
static bool RETRO_CALLCONV microphoneSet(retro_microphone_t* m, bool on) {
	if (!m || !m->device) {
		return false;
	}
	SDL_PauseAudioDevice(m->device, !on);
	if (!on) {
		SDL_ClearQueuedAudio(m->device);
	}
	m->on = on;
	return true;
}
static bool RETRO_CALLCONV microphoneIsOn(const retro_microphone_t* m) { return m && m->on; }
static int RETRO_CALLCONV microphoneRead(retro_microphone_t* m, int16_t* to, size_t count) {
	if (!m || !m->on || !to) {
		return -1;
	}
	Uint32 const most = m->rate / 4 * sizeof(*to);   // (what piled up while the game stood still is dropped)
	while (SDL_GetQueuedAudioSize(m->device) > most) {
		uint8_t some[4096];
		if (!SDL_DequeueAudio(m->device, some, sizeof(some))) {
			break;
		}
	}
	return (int) (SDL_DequeueAudio(m->device, to, (Uint32) (count * sizeof(*to))) / sizeof(*to));
}
bool microphoneInterface(struct retro_microphone_interface* to) {
	if (to->interface_version != RETRO_MICROPHONE_INTERFACE_VERSION) {
		return false;
	}
	to->open_mic = microphoneOpen;
	to->close_mic = microphoneClose;
	to->get_params = microphoneParameters;
	to->set_mic_state = microphoneSet;
	to->get_mic_state = microphoneIsOn;
	to->read_mic = microphoneRead;
	return true;
}
static void microphoneEnd(void) { microphoneClose(&microphone); }
#else
bool microphoneInterface(struct retro_microphone_interface* to) { (void) to; return false; }
static void microphoneEnd(void) { }
#endif

// --- Camera

static retro_camera_frame_raw_framebuffer_t onPicture;
static unsigned wantedWidth, wantedHeight;
#if (defined(__ANDROID__) && defined(APP_CAMERA)) || (defined(__linux__) && !defined(__ANDROID__))
static uint32_t* picture;

static uint32_t colour(int y, int u, int v) {   // (BT.601, 16 to 235)
	int const c = (y - 16) * 298, d = u - 128, e = v - 128;
	int const r = (c + 409 * e + 128) >> 8, g = (c - 100 * d - 208 * e + 128) >> 8, b = (c + 516 * d + 128) >> 8;
	return (uint32_t) SDL_clamp(r, 0, 255) << 16 | (uint32_t) SDL_clamp(g, 0, 255) << 8 | (uint32_t) SDL_clamp(b, 0, 255);
}
#endif

#if defined(__linux__) && !defined(__ANDROID__)
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

enum { BUFFERS = 4 };
static struct { int file; unsigned width, height, line, count; struct { void* at; size_t size; } buffers[BUFFERS]; } camera = { .file = -1 };

static int control(int file, unsigned long what, void* with) {
	int result;
	do {
		result = ioctl(file, what, with);
	} while (result < 0 && errno == EINTR);
	return result;
}
static void RETRO_CALLCONV cameraStop(void) {
	if (camera.file >= 0) {
		enum v4l2_buf_type kind = V4L2_BUF_TYPE_VIDEO_CAPTURE;
		control(camera.file, VIDIOC_STREAMOFF, &kind);
		for (unsigned i = 0; i < camera.count; ++i) {
			munmap(camera.buffers[i].at, camera.buffers[i].size);
		}
		close(camera.file);
	}
	camera.file = -1;
	camera.count = 0;
	free(picture);
	picture = NULL;
}
// Opens one that gives pictures two bytes a pixel, which nearly all can at this size
static bool cameraTry(const char* name) {
	camera.file = open(name, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (camera.file < 0) {
		return false;
	}
	struct v4l2_capability is = { 0 };
	struct v4l2_format format = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE };
	format.fmt.pix.width = wantedWidth ? wantedWidth : 640;
	format.fmt.pix.height = wantedHeight ? wantedHeight : 480;
	format.fmt.pix.pixelformat = V4L2_PIX_FMT_YUYV;
	format.fmt.pix.field = V4L2_FIELD_ANY;
	struct v4l2_requestbuffers wanted = { .count = BUFFERS, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
	bool good = control(camera.file, VIDIOC_QUERYCAP, &is) == 0;
	uint32_t const can = is.capabilities & V4L2_CAP_DEVICE_CAPS ? is.device_caps : is.capabilities;
	good = good && (can & V4L2_CAP_VIDEO_CAPTURE) && (can & V4L2_CAP_STREAMING) && control(camera.file, VIDIOC_S_FMT, &format) == 0 &&
		format.fmt.pix.pixelformat == V4L2_PIX_FMT_YUYV && control(camera.file, VIDIOC_REQBUFS, &wanted) == 0 && wanted.count >= 2;
	camera.width = format.fmt.pix.width & ~1u;
	camera.height = format.fmt.pix.height;
	camera.line = format.fmt.pix.bytesperline > camera.width * 2 ? format.fmt.pix.bytesperline : camera.width * 2;
	for (unsigned i = 0; good && i < wanted.count && i < BUFFERS; ++i) {
		struct v4l2_buffer one = { .index = i, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
		good = control(camera.file, VIDIOC_QUERYBUF, &one) == 0;
		void* const at = good ? mmap(NULL, one.length, PROT_READ | PROT_WRITE, MAP_SHARED, camera.file, one.m.offset) : MAP_FAILED;
		good = at != MAP_FAILED;
		if (good) {
			camera.buffers[i].at = at;
			camera.buffers[i].size = one.length;
			camera.count = i + 1;
			good = control(camera.file, VIDIOC_QBUF, &one) == 0;
		}
	}
	enum v4l2_buf_type kind = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	picture = good && camera.width && camera.height ? malloc((size_t) camera.width * camera.height * 4) : NULL;
	if (!picture || control(camera.file, VIDIOC_STREAMON, &kind) != 0) {
		cameraStop();
		return false;
	}
	return true;
}
static bool RETRO_CALLCONV cameraStart(void) {
	for (int i = 0; i < 64 && camera.file < 0; ++i) {
		char name[32];
		snprintf(name, sizeof(name), "/dev/video%d", i);
		cameraTry(name);
	}
	return camera.file >= 0;
}
void cameraRun(void) {
	struct v4l2_buffer one = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
	struct v4l2_buffer last = { 0 };
	bool any = false;
	while (camera.file >= 0 && control(camera.file, VIDIOC_DQBUF, &one) == 0) {   // (only the newest is looked at)
		if (any) {
			control(camera.file, VIDIOC_QBUF, &last);
		}
		last = one;
		any = true;
	}
	if (!any) {
		return;
	}
	if (last.index < camera.count && onPicture && !(last.flags & V4L2_BUF_FLAG_ERROR) && (size_t) camera.line * camera.height <= camera.buffers[last.index].size) {
		for (unsigned y = 0; y < camera.height; ++y) {
			const uint8_t* const from = (const uint8_t*) camera.buffers[last.index].at + (size_t) y * camera.line;
			uint32_t* const to = picture + (size_t) y * camera.width;
			for (unsigned x = 0; x < camera.width; x += 2) {
				const uint8_t* const two = from + x * 2;
				to[x] = colour(two[0], two[1], two[3]);
				to[x + 1] = colour(two[2], two[1], two[3]);
			}
		}
		onPicture(picture, camera.width, camera.height, (size_t) camera.width * 4);
	}
	control(camera.file, VIDIOC_QBUF, &last);
}
#elif defined(__ANDROID__) && defined(APP_CAMERA)
#include <camera/NdkCameraManager.h>
#include <media/NdkImageReader.h>

enum { WIDTH = 640, HEIGHT = 480 };   // (every camera has this size)
static struct {
	ACameraManager* manager;
	ACameraDevice* device;
	AImageReader* reader;
	ACaptureSessionOutputContainer* outputs;
	ACaptureSessionOutput* output;
	ACameraOutputTarget* target;
	ACaptureRequest* request;
	ACameraCaptureSession* session;
	int turned;
} camera;

static void gone(void* user, ACameraDevice* device) { (void) user; (void) device; }
static void failed(void* user, ACameraDevice* device, int error) { (void) user; (void) device; (void) error; }
static void session(void* user, ACameraCaptureSession* which) { (void) user; (void) which; }
static ACameraDevice_StateCallbacks deviceTold = { NULL, gone, failed };
static ACameraCaptureSession_stateCallbacks const sessionTold = { NULL, session, session, session };

static void RETRO_CALLCONV cameraStop(void) {
	if (camera.session) {
		ACameraCaptureSession_stopRepeating(camera.session);
		ACameraCaptureSession_close(camera.session);
	}
	if (camera.device) {
		ACameraDevice_close(camera.device);
	}
	if (camera.request) {
		ACaptureRequest_free(camera.request);
	}
	if (camera.target) {
		ACameraOutputTarget_free(camera.target);
	}
	if (camera.output) {
		ACaptureSessionOutput_free(camera.output);
	}
	if (camera.outputs) {
		ACaptureSessionOutputContainer_free(camera.outputs);
	}
	if (camera.reader) {
		AImageReader_delete(camera.reader);
	}
	if (camera.manager) {
		ACameraManager_delete(camera.manager);
	}
	memset(&camera, 0, sizeof(camera));
	free(picture);
	picture = NULL;
}
// The one on the back, as the console's points away from the player, or whichever there is
static bool cameraChoose(char* name, size_t size) {
	ACameraIdList* list = NULL;
	if (ACameraManager_getCameraIdList(camera.manager, &list) != ACAMERA_OK || !list) {
		return false;
	}
	bool found = false, back = false;
	for (int i = 0; i < list->numCameras && !back; ++i) {
		ACameraMetadata* is = NULL;
		ACameraMetadata_const_entry entry;
		if (ACameraManager_getCameraCharacteristics(camera.manager, list->cameraIds[i], &is) != ACAMERA_OK) {
			continue;
		}
		back = ACameraMetadata_getConstEntry(is, ACAMERA_LENS_FACING, &entry) == ACAMERA_OK && entry.data.u8[0] == ACAMERA_LENS_FACING_BACK;
		if (!found || back) {
			found = true;
			snprintf(name, size, "%s", list->cameraIds[i]);
			camera.turned = ACameraMetadata_getConstEntry(is, ACAMERA_SENSOR_ORIENTATION, &entry) == ACAMERA_OK ? entry.data.i32[0] : 0;
		}
		ACameraMetadata_free(is);
	}
	ACameraManager_deleteCameraIdList(list);
	return found;
}
static bool RETRO_CALLCONV cameraStart(void) {
	char name[64];
	ANativeWindow* window = NULL;
	if (camera.manager || !SDL_AndroidRequestPermission("android.permission.CAMERA")) {
		return camera.manager != NULL;
	}
	camera.manager = ACameraManager_create();
	bool const good = camera.manager && cameraChoose(name, sizeof(name)) &&
		ACameraManager_openCamera(camera.manager, name, &deviceTold, &camera.device) == ACAMERA_OK &&
		AImageReader_new(WIDTH, HEIGHT, AIMAGE_FORMAT_YUV_420_888, 3, &camera.reader) == AMEDIA_OK &&
		AImageReader_getWindow(camera.reader, &window) == AMEDIA_OK &&
		ACaptureSessionOutputContainer_create(&camera.outputs) == ACAMERA_OK &&
		ACaptureSessionOutput_create(window, &camera.output) == ACAMERA_OK &&
		ACaptureSessionOutputContainer_add(camera.outputs, camera.output) == ACAMERA_OK &&
		ACameraOutputTarget_create(window, &camera.target) == ACAMERA_OK &&
		ACameraDevice_createCaptureRequest(camera.device, TEMPLATE_PREVIEW, &camera.request) == ACAMERA_OK &&
		ACaptureRequest_addTarget(camera.request, camera.target) == ACAMERA_OK &&
		ACameraDevice_createCaptureSession(camera.device, camera.outputs, &sessionTold, &camera.session) == ACAMERA_OK &&
		ACameraCaptureSession_setRepeatingRequest(camera.session, NULL, 1, &camera.request, NULL) == ACAMERA_OK &&
		(picture = malloc(WIDTH * HEIGHT * 4));
	if (!good) {
		cameraStop();
	}
	return good;
}
void cameraRun(void) {
	AImage* image = NULL;
	if (!camera.reader || AImageReader_acquireLatestImage(camera.reader, &image) != AMEDIA_OK || !image) {
		return;
	}
	uint8_t* plane[3];
	int size[3], line[3], step[3];
	int32_t width = 0, height = 0;
	bool good = AImage_getWidth(image, &width) == AMEDIA_OK && AImage_getHeight(image, &height) == AMEDIA_OK && width <= WIDTH && height <= HEIGHT;
	for (int i = 0; i < 3 && good; ++i) {
		good = AImage_getPlaneData(image, i, &plane[i], &size[i]) == AMEDIA_OK && AImage_getPlaneRowStride(image, i, &line[i]) == AMEDIA_OK &&
			AImage_getPlanePixelStride(image, i, &step[i]) == AMEDIA_OK;
	}
	if (good && onPicture) {
		// (A phone's sensor lies across it: upright, its picture has to be turned as the device isn't)
		int across = 1;
		SDL_DisplayMode mode;
		if (SDL_GetCurrentDisplayMode(0, &mode) == 0 && mode.h > mode.w) {
			across = 0;
		}
		int const quarters = across ? 0 : camera.turned / 90 & 3;
		int const w = quarters & 1 ? height : width, h = quarters & 1 ? width : height;
		for (int y = 0; y < h; ++y) {
			for (int x = 0; x < w; ++x) {
				int const fx = quarters == 0 ? x : quarters == 1 ? y : quarters == 2 ? width - 1 - x : width - 1 - y;
				int const fy = quarters == 0 ? y : quarters == 1 ? height - 1 - x : quarters == 2 ? height - 1 - y : x;
				picture[y * w + x] = colour(plane[0][fy * line[0] + fx * step[0]], plane[1][fy / 2 * line[1] + fx / 2 * step[1]],
					plane[2][fy / 2 * line[2] + fx / 2 * step[2]]);
			}
		}
		onPicture(picture, (unsigned) w, (unsigned) h, (size_t) w * 4);
	}
	AImage_delete(image);
}
#else
void cameraRun(void) { }
#endif

#if (defined(__ANDROID__) && defined(APP_CAMERA)) || (defined(__linux__) && !defined(__ANDROID__))
bool cameraInterface(struct retro_camera_callback* to) {
	if (!(to->caps & 1 << RETRO_CAMERA_BUFFER_RAW_FRAMEBUFFER) || !to->frame_raw_framebuffer) {
		return false;
	}
	onPicture = to->frame_raw_framebuffer;
	wantedWidth = to->width;
	wantedHeight = to->height;
	to->start = cameraStart;
	to->stop = cameraStop;
	return true;
}
static void cameraEnd(void) { cameraStop(); }
#else
bool cameraInterface(struct retro_camera_callback* to) { (void) to; return false; }
static void cameraEnd(void) { }
#endif

void sensesEnd(void) {
	microphoneEnd();
	cameraEnd();
	onPicture = NULL;
}
