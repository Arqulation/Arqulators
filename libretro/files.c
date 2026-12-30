/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */
#define _GNU_SOURCE
#include "files.h"

#include <stdarg.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "../common/funopen64.h"

static struct retro_vfs_interface* vfs;

bool arqVfsSetup(retro_environment_t environment) {
	struct retro_vfs_interface_info info = { 1, NULL };
	vfs = environment(RETRO_ENVIRONMENT_GET_VFS_INTERFACE, &info) ? info.iface : NULL;
	return vfs != NULL;
}

static ssize_t vfsRead(void* cookie, char* buf, size_t n) {
	int64_t got = vfs->read(cookie, buf, n);
	return got < 0 ? -1 : (ssize_t) got;
}

static int vfsSeek(void* cookie, off64_t* offset, int whence) {
	int from = whence == SEEK_SET ? RETRO_VFS_SEEK_POSITION_START : whence == SEEK_CUR ? RETRO_VFS_SEEK_POSITION_CURRENT : RETRO_VFS_SEEK_POSITION_END;
	int64_t at = vfs->seek(cookie, *offset, from);
	if (at < 0) return -1;
	*offset = at;
	return 0;
}

static int vfsClose(void* cookie) {
	return vfs->close(cookie) ? -1 : 0;
}

#if defined(__ANDROID__) || defined(__APPLE__)
// (Android has fopencookie only from API 32, funopen64 from 24; macOS and iOS have only funopen)
static int vfsRead64(void* cookie, char* buf, int n) {
	return (int) vfsRead(cookie, buf, (size_t) n);
}

static fpos64_t vfsSeek64(void* cookie, fpos64_t offset, int whence) {
	off64_t at = offset;
	return vfsSeek(cookie, &at, whence) ? -1 : at;
}
#endif

FILE* arqVfsOpen(const char* path) {
	struct retro_vfs_file_handle* h = vfs ? vfs->open(path, RETRO_VFS_FILE_ACCESS_READ, RETRO_VFS_FILE_ACCESS_HINT_NONE) : NULL;
	if (!h) return NULL;
#if defined(__ANDROID__) || defined(__APPLE__)
	FILE* f = funopen64(h, vfsRead64, NULL, vfsSeek64, vfsClose);
#else
	cookie_io_functions_t io = { vfsRead, NULL, vfsSeek, vfsClose };
	FILE* f = fopencookie(h, "r", io);
#endif
	if (!f) vfs->close(h);
	return f;
}

uint8_t* arqReadFile(const char* path, size_t* size) {
	FILE* f = fopen(path, "rb");
	if (!f) f = arqVfsOpen(path);
	if (!f) {
		return NULL;
	}
	uint8_t* data = NULL;
	long length = fseek(f, 0, SEEK_END) ? -1 : ftell(f);
	if (length > 0 && !fseek(f, 0, SEEK_SET) && (data = malloc((size_t) length + 1))) {
		if (fread(data, 1, (size_t) length, f) == (size_t) length) {
			data[length] = 0;
			*size = (size_t) length;
		} else {
			free(data);
			data = NULL;
		}
	}
	fclose(f);
	return data;
}

uint8_t* arqSystemFile(retro_environment_t environment, const char* name, size_t* size) {
	const char* folder = NULL;
	if (!environment(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &folder) || !folder) {
		return NULL;
	}
	char path[4096];
	snprintf(path, sizeof(path), "%s/%s", folder, name);
	return arqReadFile(path, size);
}

// Each folder in path, made where it isn't there.
static void makeFolders(const char* path) {
	char partial[4096];
	snprintf(partial, sizeof(partial), "%s", path);
	for (char* p = partial + 1; *p; ++p) {
		if (*p == '/') {
			*p = '\0';
			mkdir(partial, 0755);
			*p = '/';
		}
	}
	mkdir(partial, 0755);
}

const char* arqCacheDirectory(retro_environment_t environment, const char* core) {
	static char cache[4096];
	const char* folder = NULL;
	if (environment(ARQ_ENVIRONMENT_GET_CACHE_DIRECTORY, &folder) && folder && *folder) {
		snprintf(cache, sizeof(cache), "%s", folder);
	} else if (environment(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &folder) && folder && *folder) {
		snprintf(cache, sizeof(cache), "%s/%s/cache", folder, core);
	} else {
		return NULL;
	}
	makeFolders(cache);
	return cache;
}

bool arqHasExtension(const char* path, const char* extension) {
	size_t length = strlen(path), wanted = strlen(extension);
	return length > wanted && path[length - wanted - 1] == '.' && !strcasecmp(path + length - wanted, extension);
}

void arqLoadError(retro_environment_t environment, retro_log_printf_t log, const char* core, const char* format, ...) {
	char text[512];
	va_list list;
	va_start(list, format);
	vsnprintf(text, sizeof(text), format, list);
	va_end(list);
	if (log) {
		log(RETRO_LOG_ERROR, "%s: %s\n", core, text);
	}
	struct retro_message message = { text, 360 };
	environment(RETRO_ENVIRONMENT_SET_MESSAGE, &message);
}
