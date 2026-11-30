/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include <errno.h>
#include <string.h>

#include "fuzz.h"

/* The lines are split inside lyrics.c: built into this target, as in tests/app/lyrics */
#include "lyrics.c"

static struct {
	struct ui_lyrics lyrics;
	struct ui_lyrics_line lines[LINES_MAX];
} parsed;
static char text[FUZZ_MAX + 1];

/* Nothing is fetched or shown */
int zspot_http_request(const char *method, const char *url, const char *const *headers,
		       const char *content_type, const char *body, uint8_t *buf, size_t size,
		       size_t *len)
{
	return -ENOTCONN;
}

bool ui_show_lyrics(struct ui_lyrics *new_lyrics)
{
	return false;
}

void ui_set_lyrics_status(const char *title, const char *status)
{
}

/* The lines point into the text and there are never more than there is room for */
static void split(const uint8_t *data, size_t len, bool synced)
{
	memcpy(text, data, len);
	text[len] = '\0';
	split_lines(&parsed.lyrics, text, synced);

	fuzz_check(parsed.lyrics.count <= LINES_MAX);
	for (int i = 0; i < parsed.lyrics.count; i++) {
		const char *line = parsed.lyrics.lines[i].text;

		fuzz_check(line >= text && line <= text + len);
	}
}

void fuzz_target(const uint8_t *data, size_t len)
{
	len = MIN(len, FUZZ_MAX);
	split(data, len, false);
	split(data, len, true);
}

const struct fuzz_seed fuzz_seeds[] = {
	FUZZ_SEED("[00:12.34] First\n[01:02.50]Second\n[10:00.00]  Third\n[00:05] Whole\n"),
	FUZZ_SEED("[ar:Artist]\n[ti:Title]\n[00:00.00]\n[99:59.99]End"),
	FUZZ_SEED("First line\nSecond line\n\nAfter a gap"),
	FUZZ_SEED("[1e9:00.00] huge\n[-1:00] negative\n[00:00.0000000000001] tiny\n["),
	FUZZ_SEED(""),
};
const size_t fuzz_seed_count = ARRAY_SIZE(fuzz_seeds);
