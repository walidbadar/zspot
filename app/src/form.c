/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "form.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void text_add(struct text *text, const char *piece)
{
	const size_t len = strlen(piece);

	if (text->full || text->len + len >= text->size) {
		text->full = true;
		return;
	}
	memcpy(text->buf + text->len, piece, len + 1);
	text->len += len;
}

void text_add_json_string(struct text *text, const char *value)
{
	char escaped[8];

	text_add(text, "\"");
	for (; *value != '\0'; value++) {
		if (*value == '"' || *value == '\\') {
			snprintf(escaped, sizeof(escaped), "\\%c", *value);
		} else if ((unsigned char)*value < 0x20) {
			snprintf(escaped, sizeof(escaped), "\\u%04x", *value);
		} else {
			escaped[0] = *value;
			escaped[1] = '\0';
		}
		text_add(text, escaped);
	}
	text_add(text, "\"");
}

const char *form_find(const char *form, const char *name)
{
	const size_t name_len = strlen(name);
	const char *field = form;

	while (field != NULL) {
		if (strncmp(field, name, name_len) == 0 && field[name_len] == '=') {
			return field + name_len + 1;
		}
		field = strchr(field, '&');
		if (field != NULL) {
			field++;
		}
	}
	return NULL;
}

bool form_decode(const char *value, char *out, size_t size)
{
	size_t n = 0;

	while (*value != '\0' && *value != '&') {
		if (n == size - 1) {
			return false;
		}
		if (*value == '+') {
			out[n++] = ' ';
			value++;
		} else if (*value == '%' && isxdigit((unsigned char)value[1]) &&
			   isxdigit((unsigned char)value[2])) {
			char hex[3] = {value[1], value[2], '\0'};

			out[n++] = (char)strtoul(hex, NULL, 16);
			value += 3;
		} else {
			out[n++] = *value++;
		}
	}
	out[n] = '\0';
	return true;
}

bool form_field(const char *form, const char *name, char *out, size_t size)
{
	const char *value = form_find(form, name);

	return value != NULL && form_decode(value, out, size);
}
