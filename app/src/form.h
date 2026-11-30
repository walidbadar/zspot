/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

/*
 * The form of the Wi-Fi setup page as the browser sends it
 * ("ssid=...&password=..."), and the text that answers a request.
 */

#ifndef ZSPOT_SAMPLE_FORM_H_
#define ZSPOT_SAMPLE_FORM_H_

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Text that is built up in a buffer and cut where it would not fit. */
struct text {
	char *buf;
	size_t size;
	size_t len;
	bool full;
};

/** Appends @p piece; the text is marked full and left as it was when it does not fit. */
void text_add(struct text *text, const char *piece);

/** Appends @p value as a JSON string: quotes, backslashes and control characters escaped. */
void text_add_json_string(struct text *text, const char *value);

/** Where the value of the field @p name starts in @p form, or NULL. */
const char *form_find(const char *form, const char *name);

/**
 * Decodes a value as the browser encodes it: "+" for a space, "%XX" for a
 * byte. Returns false when it does not fit @p out.
 */
bool form_decode(const char *value, char *out, size_t size);

/** Finds and decodes the field @p name of @p form. */
bool form_field(const char *form, const char *name, char *out, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* ZSPOT_SAMPLE_FORM_H_ */
