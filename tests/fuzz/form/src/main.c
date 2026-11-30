/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include <string.h>

#include "form.h"
#include "fuzz.h"

/* The form is a NUL-terminated text; the fields come out within their buffers */
static char form[FUZZ_MAX + 1];

void fuzz_target(const uint8_t *data, size_t len)
{
	char ssid[33];
	char password[65];
	char json[48];
	struct text text = {.buf = json, .size = sizeof(json)};
	const char *value;

	len = MIN(len, FUZZ_MAX);
	memcpy(form, data, len);
	form[len] = '\0';

	if (form_field(form, "ssid", ssid, sizeof(ssid))) {
		fuzz_check(strlen(ssid) < sizeof(ssid));
	}
	if (form_field(form, "password", password, sizeof(password))) {
		fuzz_check(strlen(password) < sizeof(password));
	}
	value = form_find(form, "json");
	fuzz_check(value == NULL || (value > form && value <= form + len));

	json[0] = '\0';
	text_add(&text, "{\"ssid\":");
	text_add_json_string(&text, form);
	text_add(&text, "}");
	fuzz_check(text.len < text.size);
	fuzz_check(strlen(json) == text.len);
}

const struct fuzz_seed fuzz_seeds[] = {
	FUZZ_SEED("ssid=My+Home%26Garden&password=p%C3%A4ss+w%2Frd&json=1"),
	FUZZ_SEED("password=x&ssid="),
	FUZZ_SEED("ssid=%4&json=%zz%"),
	FUZZ_SEED("ssid=\"quoted\\\x01\n&password=12345678"),
	FUZZ_SEED(""),
};
const size_t fuzz_seed_count = ARRAY_SIZE(fuzz_seeds);
