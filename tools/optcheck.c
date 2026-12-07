/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "libretro.h"

#include <dlfcn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// optcheck <core.so> [--dump | --same-as before.tsv]
// Loads a core, takes the options it gives the frontend, and checks them against docs/OPTIONS.md: every
// option in a section, the sections and groups in the standard order, the definitions in the order of
// their categories, the standard names, Off and On for disabled and enabled. --dump writes every category
// and option as a line of tab-separated fields instead; --same-as checks that every key, value and default
// is the same as in such a dump, so that a change which only moves and relabels options shows as that.
// Exits 0 when all is well, 1 with what is wrong, 2 when the core can't be loaded.

#define MAX_CATEGORIES 64
#define MAX_OPTIONS 1024
#define MAX_VALUES 128

static const struct {
	const char* key;
	const char* name;
} sections[] = {
	{ "system", "System" },
	{ "video", "Video" },
	{ "audio", "Audio" },
	{ "input", "Input" },
	{ "link", "Link" },
	{ "media", "Media and Saves" },
	{ "advanced", "Advanced" },
};
#define SECTION_COUNT ((int) (sizeof(sections) / sizeof(sections[0])))

struct Category {
	const char* key;
	const char* desc;
	const char* info;
};

struct Option {
	const char* key;
	const char* category;
	const char* desc;
	const char* descCategorized;
	const char* info;
	const char* defaultValue;
	const char* values[MAX_VALUES];
	const char* labels[MAX_VALUES];
	int valueCount;
};

static struct Category categories[MAX_CATEGORIES];
static int categoryCount;
static struct Option options[MAX_OPTIONS];
static int optionCount;
static bool given;
static int problems;

static void takeV2(const struct retro_core_options_v2* o) {
	if (!o || given) {
		return;
	}
	given = true;
	for (const struct retro_core_option_v2_category* c = o->categories; c && c->key && categoryCount < MAX_CATEGORIES; ++c) {
		categories[categoryCount++] = (struct Category) { c->key, c->desc, c->info };
	}
	for (const struct retro_core_option_v2_definition* d = o->definitions; d && d->key && optionCount < MAX_OPTIONS; ++d) {
		struct Option* opt = &options[optionCount++];
		*opt = (struct Option) { .key = d->key, .category = d->category_key, .desc = d->desc, .descCategorized = d->desc_categorized,
			.info = d->info, .defaultValue = d->default_value };
		for (const struct retro_core_option_value* v = d->values; v->value && opt->valueCount < MAX_VALUES; ++v) {
			opt->values[opt->valueCount] = v->value;
			opt->labels[opt->valueCount++] = v->label;
		}
	}
}

static void takeV1(const struct retro_core_option_definition* d) {
	if (!d || given) {
		return;
	}
	given = true;
	for (; d->key && optionCount < MAX_OPTIONS; ++d) {
		struct Option* opt = &options[optionCount++];
		*opt = (struct Option) { .key = d->key, .desc = d->desc, .info = d->info, .defaultValue = d->default_value };
		for (const struct retro_core_option_value* v = d->values; v->value && opt->valueCount < MAX_VALUES; ++v) {
			opt->values[opt->valueCount] = v->value;
			opt->labels[opt->valueCount++] = v->label;
		}
	}
}

static bool environment(unsigned cmd, void* data) {
	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
		*(unsigned*) data = 2;
		return true;
	case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
		takeV2(data);
		return true;
	case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL:
		takeV2(((const struct retro_core_options_v2_intl*) data)->us);
		return true;
	case RETRO_ENVIRONMENT_SET_CORE_OPTIONS:
		takeV1(data);
		return true;
	case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL:
		takeV1(((const struct retro_core_options_intl*) data)->us);
		return true;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char**) data = "/nonexistent-optcheck";
		return true;
	default:
		return false;
	}
}

// Text on one line, for the dump.
static void field(const char* s) {
	putchar('\t');
	for (; s && *s; ++s) {
		putchar(*s == '\t' || *s == '\n' ? ' ' : *s);
	}
}

static void dump(void) {
	for (int i = 0; i < categoryCount; ++i) {
		printf("category");
		field(categories[i].key);
		field(categories[i].desc);
		field(categories[i].info);
		putchar('\n');
	}
	for (int i = 0; i < optionCount; ++i) {
		const struct Option* o = &options[i];
		printf("option");
		field(o->key);
		field(o->category);
		field(o->desc);
		field(o->descCategorized);
		field(o->defaultValue);
		putchar('\t');
		for (int v = 0; v < o->valueCount; ++v) {
			printf("%s%s=%s", v ? "|" : "", o->values[v], o->labels[v] ? o->labels[v] : "");
		}
		field(o->info);
		putchar('\n');
	}
}

static void problem(const char* format, const char* a, const char* b) {
	printf("  ");
	printf(format, a ? a : "(none)", b ? b : "(none)");
	putchar('\n');
	++problems;
}

// The section a category key is, or is a group of: its index, or -1.
static int sectionOf(const char* key, bool* group) {
	for (int s = 0; key && s < SECTION_COUNT; ++s) {
		size_t length = strlen(sections[s].key);
		if (!strncmp(key, sections[s].key, length) && (key[length] == '\0' || (key[length] == '_' && key[length + 1]))) {
			*group = key[length] == '_';
			return s;
		}
	}
	return -1;
}

static int categoryIndex(const char* key) {
	for (int i = 0; key && i < categoryCount; ++i) {
		if (!strcmp(categories[i].key, key)) {
			return i;
		}
	}
	return -1;
}

static void check(void) {
	if (!categoryCount) {
		problem("no sections: every option needs a category%s%s", "", "");
		return;
	}
	// The categories: standard keys and names, sections in order, each group after its section. The app
	// lists only sections, and shows a group on its section's page, so a group without one isn't shown.
	int lastSection = -1;
	bool sectionSeen[SECTION_COUNT] = { false };
	for (int i = 0; i < categoryCount; ++i) {
		const struct Category* c = &categories[i];
		bool group = false;
		int s = sectionOf(c->key, &group);
		if (s < 0) {
			problem("category %s isn't a section or a section's group (%s)", c->key, "system, video, audio, input, link, media, advanced");
			continue;
		}
		if (s < lastSection) {
			problem("category %s comes after %s's, out of the sections' order", c->key, sections[lastSection].key);
		}
		if (!group) {
			if (sectionSeen[s]) {
				problem("section %s is given twice%s", c->key, "");
			}
			sectionSeen[s] = true;
			if (!c->desc || strcmp(c->desc, sections[s].name)) {
				problem("section %s is named \"%s\"", c->key, c->desc);
			}
		} else {
			if (!sectionSeen[s]) {
				problem("group %s comes before its section %s, or the core doesn't give it", c->key, sections[s].key);
			}
			size_t length = strlen(sections[s].name);
			if (!c->desc || strncmp(c->desc, sections[s].name, length) || strncmp(c->desc + length, ": ", 2) || !c->desc[length + 2]) {
				problem("group %s's name \"%s\" doesn't start with its section's name and a colon", c->key, c->desc);
			}
		}
		lastSection = s > lastSection ? s : lastSection;
	}
	// The definitions: each in a category that is given, in the categories' order.
	int lastIndex = -1;
	const char* lastKey = NULL;
	for (int i = 0; i < optionCount; ++i) {
		const struct Option* o = &options[i];
		int c = categoryIndex(o->category);
		if (!o->category) {
			problem("option %s has no section%s", o->key, "");
		} else if (c < 0) {
			problem("option %s is in category %s, which the core doesn't give", o->key, o->category);
		} else if (c < lastIndex) {
			problem("option %s (%s) comes after", o->key, o->category);
			problem("  %s (%s), out of the categories' order", lastKey, options[i - 1].category);
		}
		if (c >= 0) {
			lastIndex = c;
			lastKey = o->key;
		}
		// An option that is only on or off. ("enabled" among other values can mean something else.)
		bool onOff = o->valueCount == 2 && ((!strcmp(o->values[0], "disabled") && !strcmp(o->values[1], "enabled"))
			|| (!strcmp(o->values[0], "enabled") && !strcmp(o->values[1], "disabled")));
		for (int v = 0; onOff && v < o->valueCount; ++v) {
			const char* label = o->labels[v];
			if (!strcmp(o->values[v], "disabled") && label && strcmp(label, "Off")) {
				problem("option %s labels disabled \"%s\", not Off", o->key, label);
			}
			if (!strcmp(o->values[v], "enabled") && label && strcmp(label, "On")) {
				problem("option %s labels enabled \"%s\", not On", o->key, label);
			}
		}
	}
	for (int c = 0; c < categoryCount; ++c) {
		bool used = false;
		for (int i = 0; i < optionCount && !used; ++i) {
			used = options[i].category && !strcmp(options[i].category, categories[c].key);
		}
		if (!used) {
			problem("category %s has no options%s", categories[c].key, "");
		}
	}
}

// Every key, value and default against an earlier dump.
static void sameAs(const char* path) {
	FILE* f = fopen(path, "r");
	if (!f) {
		problem("%s: can't read%s", path, "");
		return;
	}
	static char line[65536];
	bool seen[MAX_OPTIONS] = { false };
	int before = 0, moved = 0, relabelled = 0;
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\n")] = '\0';
		char* fields[9] = { NULL };
		int n = 0;
		for (char* p = line; n < 9;) {
			fields[n++] = p;
			char* tab = strchr(p, '\t');
			if (!tab) {
				break;
			}
			*tab = '\0';
			p = tab + 1;
		}
		if (n < 8 || strcmp(fields[0], "option")) {
			continue;
		}
		++before;
		const char* key = fields[1];
		int i = 0;
		while (i < optionCount && strcmp(options[i].key, key)) {
			++i;
		}
		if (i == optionCount) {
			problem("option %s is gone%s", key, "");
			continue;
		}
		seen[i] = true;
		const struct Option* o = &options[i];
		if (strcmp(fields[5], o->defaultValue ? o->defaultValue : "")) {
			problem("option %s's default was %s", key, fields[5]);
		}
		// The values in order, without their labels.
		char values[8192] = "", labels[8192] = "";
		for (int v = 0; v < o->valueCount; ++v) {
			snprintf(values + strlen(values), sizeof(values) - strlen(values), "%s%s", v ? "|" : "", o->values[v]);
			snprintf(labels + strlen(labels), sizeof(labels) - strlen(labels), "%s%s=%s", v ? "|" : "", o->values[v],
				o->labels[v] ? o->labels[v] : "");
		}
		char old[8192] = "";
		for (char *p = fields[6], *next; p && *p; p = next) {
			next = strchr(p, '|');
			if (next) {
				*next++ = '\0';
			}
			char* equals = strchr(p, '=');
			if (equals) {
				*equals = '\0';
			}
			snprintf(old + strlen(old), sizeof(old) - strlen(old), "%s%s", *old ? "|" : "", p);
			if (equals) {
				*equals = '=';
			}
			if (next) {
				next[-1] = '|';
			}
		}
		if (strcmp(old, values)) {
			problem("option %s's values were %s", key, old);
		}
		moved += strcmp(fields[2], o->category ? o->category : "") != 0;
		relabelled += strcmp(fields[3], o->desc ? o->desc : "") || strcmp(fields[4], o->descCategorized ? o->descCategorized : "")
			|| strcmp(fields[6], labels);
	}
	fclose(f);
	for (int i = 0; i < optionCount; ++i) {
		if (!seen[i]) {
			problem("option %s is new%s", options[i].key, "");
		}
	}
	printf("%d options before, %d now: %d in another category, %d relabelled\n", before, optionCount, moved, relabelled);
}

int main(int argc, char** argv) {
	if (argc < 2) {
		fprintf(stderr, "usage: optcheck <core.so> [--dump | --same-as before.tsv]\n");
		return 2;
	}
	// A core can look for the frontend's own folders when it starts (Arqulators' migrate copies the old
	// names' saves and settings there), and must find none: this only reads its options.
	setenv("HOME", "/nonexistent-optcheck", 1);
	unsetenv("XDG_CONFIG_HOME");
	unsetenv("XDG_DATA_HOME");
	void* core = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
	if (!core) {
		fprintf(stderr, "%s\n", dlerror());
		return 2;
	}
	void (*setEnvironment)(retro_environment_t) = (void (*)(retro_environment_t)) dlsym(core, "retro_set_environment");
	void (*init)(void) = (void (*)(void)) dlsym(core, "retro_init");
	if (setEnvironment) {
		setEnvironment(environment);
	}
	if (!given && init) {
		init();
	}
	if (!given) {
		fprintf(stderr, "%s gives no options before a game is loaded\n", argv[1]);
		return 2;
	}
	if (argc > 2 && !strcmp(argv[2], "--dump")) {
		dump();
		return 0;
	}
	if (argc > 3 && !strcmp(argv[2], "--same-as")) {
		sameAs(argv[3]);
		printf(problems ? "%d problems\n" : "every key, value and default as before\n", problems);
		return problems ? 1 : 0;
	} else {
		printf("%s: %d sections and groups, %d options\n", argv[1], categoryCount, optionCount);
		check();
	}
	printf(problems ? "%d problems\n" : "all as docs/OPTIONS.md has them\n", problems);
	return problems ? 1 : 0;
}
