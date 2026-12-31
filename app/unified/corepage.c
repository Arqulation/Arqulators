/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// Emulators, on the General tab: each core's page downloads its newest release or nightly build from its
// emulator's GitHub, checks it against the SHA-256 GitHub lists for it, and keeps it in the cores
// folder (coreFolder), with what it is in a file beside it. GitHub answers 60 questions an hour
// without a login, one a core each time.

#include "app-hooks.h"
#include "ui.h"

#include "sha256.h"

#include <file/archive_file.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define RELEASES "https://api.github.com/repos/Arqulation/%s/releases/%s"

#if defined(__ANDROID__) && defined(__aarch64__)
#define CORE_ARCH "android-arm64-v8a"
#elif defined(__ANDROID__) && defined(__arm__)
#define CORE_ARCH "android-armeabi-v7a"
#elif defined(__ANDROID__)
#define CORE_ARCH "android-x86_64"
#elif defined(__aarch64__)
#define CORE_ARCH "aarch64"
#elif defined(__arm__)
#define CORE_ARCH "armv7"
#else
#define CORE_ARCH "x86_64"
#endif

enum { STABLE, NIGHTLY };

// A core's file as GitHub has it, or as it was downloaded.
struct Build {
	int channel;
	char version[32];
	char digest[65];
	char date[16];
};
static struct Build have[CORES_MAX];

// What an update check found, for the cores whose digest is another, and where each file is.
enum { URL_SIZE = 512 };
static struct Build newer[CORES_MAX];
static char newerUrl[CORES_MAX][URL_SIZE];

// The work: none, running, or done.
enum { IDLE, RUNNING, DONE };
static SDL_atomic_t state;
struct Job {
	int core;
	int channel;
};
static struct Job jobs[CORES_MAX];
static int jobCount;
static bool checking;
// The job at hand, and, once done, how many went well and why the last that didn't didn't.
static SDL_atomic_t jobAt;
static int jobsDone;
static char problem[160];

// The cores GitHub said have no release yet, whose pages offer the nightly alone.
static SDL_atomic_t unreleased[CORES_MAX];

// The core whose page is shown, and the game waiting for it.
static int shown;
static char waiting[PATH_SIZE];
// Its core came: it loads once the menu is drawn (coreIdle).
static bool ready;

static int indexOf(const struct Core* core) {
	return (int) (core - cores);
}

static void readHave(void) {

	for (int i = 0; i < coreCount; ++i) {
		memset(&have[i], 0, sizeof(have[i]));
		char path[FILE_SIZE];
		corePath(path, sizeof(path), &cores[i], ".txt");
		FILE* const f = coreInstalled(&cores[i]) ? fopen(path, "r") : NULL;
		if (f) {
			char channel[16];
			if (fscanf(f, "%15s %31s %64s %15s", channel, have[i].version, have[i].digest, have[i].date) == 4) {
				have[i].channel = strcmp(channel, "nightly") ? STABLE : NIGHTLY;
			}
			fclose(f);
		}
	}
}

// The string a JSON key has after from and before end.
static bool jsonText(const char* from, const char* end, const char* key, char* out, size_t size) {
	char quoted[48];
	int const length = snprintf(quoted, sizeof(quoted), "\"%s\"", key);
	const char* at = strstr(from, quoted);
	if (!at || at >= end) {
		return false;
	}
	at += length;
	at += strspn(at, " \t\r\n:");
	if (*at != '"') {
		return false;
	}
	size_t const n = strcspn(++at, "\"");
	if (n >= size || at + n > end) {
		return false;
	}
	memcpy(out, at, n);
	out[n] = '\0';
	return true;
}

// The release's file for this device: <core>_libretro-<version>-<arch>.zip.
static bool findBuild(const char* json, const struct Core* core, struct Build* build, char* url, size_t urlSize) {
	const char* const assets = strstr(json, "\"assets\"");
	char start[64];
	snprintf(start, sizeof(start), "%s_libretro-", core->id);
	static const char end[] = "-" CORE_ARCH ".zip";
	const char* at = assets;
	while (at && (at = strstr(at, "\"browser_download_url\""))) {
		// The file's other keys are before its address, after the one before's.
		const char* const stop = at + strcspn(at, "}");
		if (!jsonText(at, stop, "browser_download_url", url, urlSize)) {
			return false;
		}
		const char* const name = strrchr(url, '/') ? strrchr(url, '/') + 1 : url;
		size_t const length = strlen(name), before = strlen(start), after = sizeof(end) - 1;
		at = stop;
		if (length <= before + after || strncmp(name, start, before) || strcmp(name + length - after, end)) {
			continue;
		}
		size_t const middle = length - before - after;
		// x86_64 also ends another system's file: a version has no dash.
		if (middle >= sizeof(build->version) || memchr(name + before, '-', middle)) {
			continue;
		}
		memcpy(build->version, name + before, middle);
		build->version[middle] = '\0';
		char quoted[FILE_SIZE], digest[80], date[32];
		snprintf(quoted, sizeof(quoted), "\"%s\"", name);
		const char* const own = strstr(assets, quoted);
		if (!own || !jsonText(own, stop, "digest", digest, sizeof(digest)) || strncmp(digest, "sha256:", 7) || strlen(digest) != 71 ||
		    !jsonText(own, stop, "updated_at", date, sizeof(date))) {
			return false;
		}
		memcpy(build->digest, digest + 7, 65);
		snprintf(build->date, sizeof(build->date), "%.10s", date);
		return true;
	}
	return false;
}

static bool fail(const char* why, const struct Core* core) {
	snprintf(problem, sizeof(problem), "%s: %s", core->name, why);
	return false;
}

static char* readText(const char* path) {
	size_t size = 0;
	char* const data = readFile(path, &size);
	char* const text = data ? realloc(data, size + 1) : NULL;
	if (!text) {
		free(data);
		return NULL;
	}
	text[size] = '\0';
	return text;
}

static bool ask(const struct Core* core, int channel, struct Build* build, char* url, size_t urlSize) {
	char address[256], path[FILE_SIZE];
	snprintf(address, sizeof(address), RELEASES, core->name, channel == NIGHTLY ? "tags/nightly" : "latest");
	corePath(path, sizeof(path), core, ".json");
	int const code = httpDownload(address, path);
	char* const json = code == 200 ? readText(path) : NULL;
	unlink(path);
	if (code == 403 || code == 429) {
		return fail("GitHub has been asked too often. Try again in an hour", core);
	}
	if (code == 404) {
		if (channel == STABLE) {
			SDL_AtomicSet(&unreleased[indexOf(core)], 1);
		}
		return fail(channel == NIGHTLY ? "it has no nightly build" : "it has no release yet, but a nightly", core);
	}
	if (!json) {
		return fail("can't reach GitHub", core);
	}
	memset(build, 0, sizeof(*build));
	build->channel = channel;
	bool const found = findBuild(json, core, build, url, urlSize);
	free(json);
	return found || fail(channel == NIGHTLY ? "its nightly has no build for this device" : "its release has no build for this device", core);
}

// Downloads a build's file, and checks it's the one GitHub lists.
static bool download(const struct Core* core, const struct Build* build, const char* url, const char* zip) {
	if (httpDownload(url, zip) != 200) {
		unlink(zip);
		return fail("the download failed", core);
	}
	size_t size = 0;
	void* const packed = readFile(zip, &size);
	char digest[65] = "";
	if (packed) {
		arqSha256Hex(packed, size, digest);
	}
	free(packed);
	if (strcmp(digest, build->digest)) {
		unlink(zip);
		return fail("the download is damaged", core);
	}
	return true;
}

static bool hasNewer(int i) {
	return newer[i].digest[0] && have[i].digest[0] && newer[i].channel == have[i].channel && strcmp(newer[i].digest, have[i].digest);
}

static bool fetch(const struct Core* core, int channel) {
	struct Build build;
	char url[URL_SIZE], zip[FILE_SIZE], fresh[FILE_SIZE], path[FILE_SIZE], inside[FILE_SIZE + 80];
	corePath(zip, sizeof(zip), core, ".zip");
	corePath(fresh, sizeof(fresh), core, ".new");
	// GitHub answers 60 questions an hour, two for each emulator if an update asked again what the check
	// just did. Only when that file has since been replaced is it asked.
	int const i = indexOf(core);
	bool got = false;
	if (hasNewer(i) && newer[i].channel == channel) {
		build = newer[i];
		got = download(core, &build, newerUrl[i], zip);
	}
	if (!got) {
		char before[sizeof(problem)];
		memcpy(before, problem, sizeof(before));
		if (!ask(core, channel, &build, url, sizeof(url)) || !download(core, &build, url, zip)) {
			return false;
		}
		memcpy(problem, before, sizeof(before));
	}
	void* data = NULL;
	int64_t length = 0;
	snprintf(inside, sizeof(inside), "%s#%s_libretro.so", zip, core->id);
	bool const read = file_archive_compressed_read(inside, &data, NULL, &length) && data && length > 4 && !memcmp(data, "\177ELF", 4);
	unlink(zip);
	if (!read) {
		free(data);
		return fail("the download has no core in it", core);
	}
	// Whole before it takes the old one's place, which stays loaded until the app starts again.
	corePath(path, sizeof(path), core, ".so");
	FILE* f = fopen(fresh, "wb");
	bool written = f && fwrite(data, 1, (size_t) length, f) == (size_t) length;
	written = f && !fclose(f) && written;
	free(data);
	if (!written || chmod(fresh, 0755) || rename(fresh, path)) {
		unlink(fresh);
		return fail("no room to save it", core);
	}
	corePath(path, sizeof(path), core, ".txt");
	f = fopen(path, "w");
	if (f) {
		fprintf(f, "%s %s %s %s\n", channel == NIGHTLY ? "nightly" : "stable", build.version, build.digest, build.date);
		fclose(f);
	}
	return true;
}

// On a worker thread. It writes jobsDone, problem and (checking) newer, which the menu reads once done.
static int work(void* unused) {
	(void) unused;
	for (int i = 0; i < jobCount; ++i) {
		SDL_AtomicSet(&jobAt, i);
		const struct Core* const core = &cores[jobs[i].core];
		if (checking) {
			struct Build build;
			char url[URL_SIZE];
			if (ask(core, jobs[i].channel, &build, url, sizeof(url))) {
				newer[jobs[i].core] = build;
				memcpy(newerUrl[jobs[i].core], url, sizeof(url));
				++jobsDone;
			}
		} else {
			jobsDone += fetch(core, jobs[i].channel);
		}
	}
	SDL_AtomicSet(&state, DONE);
	return 0;
}

static void start(bool check) {
	char folder[PATH_SIZE];
	coreFolder(folder, sizeof(folder));
	// Its parents are the app's, made as it started, except the data folder itself.
	char* const slash = strrchr(folder, '/');
	*slash = '\0';
	mkdir(folder, 0755);
	*slash = '/';
	mkdir(folder, 0755);
	checking = check;
	jobsDone = 0;
	problem[0] = '\0';
	SDL_AtomicSet(&jobAt, 0);
	if (!httpPrepare()) {
		osd("Can't download: libcurl isn't there");
		return;
	}
	SDL_AtomicSet(&state, RUNNING);
	SDL_Thread* const thread = SDL_CreateThread(work, "cores", NULL);
	if (!thread) {
		SDL_AtomicSet(&state, IDLE);
		osd("Can't start the download");
		return;
	}
	SDL_DetachThread(thread);
}

// "2.7", or a nightly's day.
static void buildName(char* out, size_t size, const struct Build* build) {
	if (!build->version[0]) {
		snprintf(out, size, "Downloaded");
	} else if (build->channel == NIGHTLY) {
		snprintf(out, size, "Nightly, %s", build->date);
	} else {
		snprintf(out, size, "%s", build->version);
	}
}

// The end of a download, or its progress. True while one runs.
static bool showWork(void) {
	int const now = SDL_AtomicGet(&state);
	if (now == DONE) {
		SDL_AtomicSet(&state, IDLE);
		readHave();
		if (checking) {
			int updates = 0;
			for (int i = 0; i < coreCount; ++i) {
				updates += hasNewer(i);
			}
			if (problem[0]) {
				osd("%s", problem);
			} else if (updates) {
				osd(updates == 1 ? "1 update" : "%d updates", updates);
			} else {
				osd("Everything is up to date");
			}
		} else if (problem[0]) {
			osd("%s", problem);
		} else if (jobCount == 1) {
			osd("%s downloaded", cores[jobs[0].core].name);
		} else {
			osd("%d emulators updated", jobsDone);
		}
		// The game that waited for it
		if (!checking && !problem[0] && waiting[0] && jobCount == 1 && jobs[0].core == shown) {
			ready = true;
		}
	}
	if (now != RUNNING) {
		return false;
	}
	const char* const name = cores[jobs[SDL_AtomicGet(&jobAt)].core].name;
	if (checking) {
		addInfo("Checking for updates...", name);
		return true;
	}
	int done, all;
	httpProgress(&done, &all);
	char text[100];
	snprintf(text, sizeof(text), "Downloading %s: %.1f MB", name, done / 1024.0);
	osdProgress(text, all > 0 ? (int) ((long long) done * 100 / all) : 0);
	addInfo("Downloading...", name);
	return true;
}

void coreIdle(void) {
	if (ready) {
		ready = false;
		char game[PATH_SIZE];
		memcpy(game, waiting, sizeof(game));
		waiting[0] = '\0';
		loadGame(game);
	}
}

static void get(int channel, int delta) {
	if (!delta && SDL_AtomicGet(&state) == IDLE) {
		jobs[0] = (struct Job) { shown, channel };
		jobCount = 1;
		start(false);
	}
}

static void takeOff(int argument, int delta) {
	(void) argument;
	if (delta || SDL_AtomicGet(&state) != IDLE) {
		return;
	}
	char path[FILE_SIZE];
	corePath(path, sizeof(path), &cores[shown], ".so");
	unlink(path);
	corePath(path, sizeof(path), &cores[shown], ".txt");
	unlink(path);
	readHave();
	osd("%s removed; its saves and settings stay", cores[shown].name);
}

static void corePage(void) {
	const struct Core* const core = &cores[shown];
	bool const busy = showWork();
	bool const there = coreInstalled(core);
	char text[64] = "Not Downloaded";
	if (there) {
		buildName(text, sizeof(text), &have[shown]);
	}
	addInfo(core->about, text);
	if (waiting[0]) {
		addInfo("For", strrchr(waiting, '/') ? strrchr(waiting, '/') + 1 : waiting);
	}
	if (busy) {
		return;
	}
	bool const stable = there && have[shown].channel == STABLE, nightly = there && have[shown].channel == NIGHTLY;
	if (!SDL_AtomicGet(&unreleased[shown])) {
		addItem(stable ? "Update to the Newest Release" : "Download the Newest Release", get, STABLE);
		helpFor("The finished version, tested on real devices. This is the one to have.");
	}
	addItem(nightly ? "Update to the Newest Nightly" : "Download the Newest Nightly", get, NIGHTLY);
	helpFor("The newest work, built each day it changes. It may have faults the release doesn't.");
	if (there) {
		addItem("Remove", takeOff, 0);
		items[itemCount - 1].confirm = true;
		helpFor("Deletes the emulator from this device. Its games' saves and its settings stay.");
	}
}

static void openCore(int index, int delta) {
	if (!delta) {
		shown = index;
		waiting[0] = '\0';
		pushMenu(corePage, cores[index].name);
	}
}

// Check for Updates (0) and Update All (1).
static void all(int update, int delta) {
	if (delta || SDL_AtomicGet(&state) != IDLE) {
		return;
	}
	waiting[0] = '\0';
	jobCount = 0;
	for (int i = 0; i < coreCount && i < CORES_MAX; ++i) {
		if (coreInstalled(&cores[i]) && (!update || hasNewer(i))) {
			jobs[jobCount++] = (struct Job) { i, have[i].channel };
		}
	}
	if (jobCount) {
		start(!update);
	}
}

static void forget(int argument, int delta) {
	(void) argument;
	if (!delta) {
		coreForget();
		osd("Such games are asked about again");
	}
}

static void coresPage(void) {
	bool const busy = showWork();
	int updates = 0, there = 0;
	for (int i = 0; i < coreCount; ++i) {
		there += coreInstalled(&cores[i]);
		updates += hasNewer(i);
	}
	if (updates && !busy) {
		addItem("Update All", all, 1);
		helpFor("Downloads the newest of each emulator that has an update.");
	}
	if (there && !busy) {
		addItem("Check for Updates", all, 0);
		helpFor("Asks GitHub whether the emulators you have are the newest.");
	}
	addHeader("Emulators");
	for (int i = 0; i < coreCount; ++i) {
		char text[64] = "Not Downloaded";
		if (coreInstalled(&cores[i])) {
			buildName(text, sizeof(text), &have[i]);
			if (hasNewer(i)) {
				strncat(text, " \xC2\xB7 Update", sizeof(text) - strlen(text) - 1);
			}
		}
		addChoice(cores[i].name, text, openCore, i);
		helpFor(cores[i].about);
	}
	if (coreRemembers()) {
		addHeader("Games in No System's Folder");
		addItem("Forget Their Emulators", forget, 0);
		helpFor("A game that several emulators open is asked about once. This asks again.");
	}
}

static void openCores(int argument, int delta) {
	(void) argument;
	if (!delta) {
		readHave();
		pushMenu(coresPage, "Emulators");
	}
}

void addCores(void) {
	addItem("Emulators...", openCores, 0);
	helpFor("The emulators on this device: download, update or remove them.");
}

// The page that asks whose a game is.
static const struct Core* choices[CORES_MAX];
static int choiceCount;
static char choiceFor[PATH_SIZE];

static void choose(int index, int delta) {
	if (delta) {
		return;
	}
	coreRemember(choices[index], choiceFor);
	popMenu();
	// It loads between frames, as one whose core has come does.
	snprintf(waiting, sizeof(waiting), "%s", choiceFor);
	ready = true;
}

static void choicePage(void) {
	addInfo(strrchr(choiceFor, '/') ? strrchr(choiceFor, '/') + 1 : choiceFor, "");
	addHeader("Which Emulator Is It For?");
	for (int i = 0; i < choiceCount; ++i) {
		addChoice(choices[i]->name, coreInstalled(choices[i]) ? "" : "Not Downloaded", choose, i);
		helpFor(choices[i]->about);
	}
}

void coreChoose(const struct Core* const* which, int count, const char* game) {
	memcpy(choices, which, (size_t) count * sizeof(*choices));
	choiceCount = count;
	snprintf(choiceFor, sizeof(choiceFor), "%s", game);
	uiOpenMenu();
	pushMenu(choicePage, "Load Game");
}

void coreOffer(const struct Core* core, const char* game) {
	readHave();
	shown = indexOf(core);
	snprintf(waiting, sizeof(waiting), "%s", game);
	uiOpenMenu();
	if (!depth || strcmp(stack[depth - 1].title, core->name)) {
		pushMenu(corePage, core->name);
	}
	osd("This game needs %s", core->name);
}
