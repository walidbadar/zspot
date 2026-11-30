/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include <string.h>

#include <zephyr/ztest.h>

#include "form.h"

/* The form of the Wi-Fi setup page, as a browser encodes it */
static const char form[] = "ssid=My+Home%26Garden&password=p%C3%A4ss+w%2Frd&json=1";

static void expect_field(const char *name, const char *text)
{
	char out[64];

	zassert_true(form_field(form, name, out, sizeof(out)), "field %s", name);
	zassert_str_equal(out, text);
}

ZTEST(zspot_form, test_fields)
{
	expect_field("ssid", "My Home&Garden");
	expect_field("password", "p\xC3\xA4ss w/rd");
	expect_field("json", "1");
}

ZTEST(zspot_form, test_find)
{
	/* The first field, one in the middle, the last; the start of the value */
	zassert_equal(form_find(form, "ssid"), form + strlen("ssid="));
	zassert_str_equal(form_find(form, "json"), "1");

	/* Not a prefix of a name, not a value, not part of another name */
	zassert_is_null(form_find(form, "ssi"));
	zassert_is_null(form_find(form, "My"));
	zassert_is_null(form_find(form, "sword"));
	zassert_is_null(form_find(form, "missing"));
	zassert_is_null(form_find("", "ssid"));
	zassert_is_null(form_find("ssid", "ssid"));
}

ZTEST(zspot_form, test_decode)
{
	char out[8];

	/* An empty value, a value ending at the next field, a trailing one */
	zassert_true(form_decode("", out, sizeof(out)));
	zassert_str_equal(out, "");
	zassert_true(form_decode("ab&cd=e", out, sizeof(out)));
	zassert_str_equal(out, "ab");
	zassert_true(form_decode("%41%7a+", out, sizeof(out)));
	zassert_str_equal(out, "Az ");

	/* A percent sign that does not start an escape stays as it is */
	zassert_true(form_decode("%4", out, sizeof(out)));
	zassert_str_equal(out, "%4");
	zassert_true(form_decode("%zz%", out, sizeof(out)));
	zassert_str_equal(out, "%zz%");

	/* A byte of every value, including zero, survives as such */
	zassert_true(form_decode("%00%ff", out, sizeof(out)));
	zassert_equal(out[0], '\0');
	zassert_equal((unsigned char)out[1], 0xff);
}

ZTEST(zspot_form, test_decode_too_long)
{
	char out[4];

	zassert_true(form_decode("abc", out, sizeof(out)));
	zassert_str_equal(out, "abc");
	zassert_false(form_decode("abcd", out, sizeof(out)));
	zassert_false(form_decode("ab%43d", out, sizeof(out)));
	zassert_false(form_field("ssid=abcd", "ssid", out, sizeof(out)));
}

ZTEST(zspot_form, test_text)
{
	char buf[16];
	struct text text = {.buf = buf, .size = sizeof(buf)};

	text_add(&text, "0123456789");
	zassert_equal(text.len, 10);
	zassert_false(text.full);

	/* Exactly full counts the terminator */
	text_add(&text, "abcde");
	zassert_str_equal(buf, "0123456789abcde");
	zassert_false(text.full);

	/* A piece that does not fit leaves the text as it was, and marks it full */
	text_add(&text, "x");
	zassert_str_equal(buf, "0123456789abcde");
	zassert_true(text.full);
	text_add(&text, "");
	zassert_true(text.full);
}

ZTEST(zspot_form, test_json_string)
{
	char buf[64];
	struct text text = {.buf = buf, .size = sizeof(buf)};

	text_add_json_string(&text, "plain");
	zassert_str_equal(buf, "\"plain\"");

	text.len = 0;
	text_add_json_string(&text, "a\"b\\c\n\x01" "\xC3\xA4");
	zassert_str_equal(buf, "\"a\\\"b\\\\c\\u000a\\u0001\xC3\xA4\"");
	zassert_false(text.full);

	/* Cut: the closing quote does not fit, the text is marked full */
	text.len = 0;
	text.size = 8;
	text_add_json_string(&text, "0123456");
	zassert_true(text.full);
	zassert_str_equal(buf, "\"012345");
}

ZTEST_SUITE(zspot_form, NULL, NULL, NULL, NULL, NULL);
