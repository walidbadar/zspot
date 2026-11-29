/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include <string>

#include <zephyr/ztest.h>

#include "core/Utils.h"

/* What the Spotify app sends: base64 with its "+", "/" and "=" escaped */
ZTEST(zspot_urldecode, test_form_encoding)
{
	zassert_str_equal(urlDecode("abc").c_str(), "abc");
	zassert_str_equal(urlDecode("a+b").c_str(), "a b");
	zassert_str_equal(urlDecode("%2B%2F%3D").c_str(), "+/=");
	zassert_str_equal(urlDecode("%2b%2f%3d").c_str(), "+/=");
	zassert_str_equal(urlDecode("x%41%42y").c_str(), "xABy");
	zassert_str_equal(urlDecode("").c_str(), "");
}

/* A "%" without two hexadecimal digits behind it is kept, not read past the end */
ZTEST(zspot_urldecode, test_incomplete_escape)
{
	zassert_str_equal(urlDecode("%").c_str(), "%");
	zassert_str_equal(urlDecode("a%").c_str(), "a%");
	zassert_str_equal(urlDecode("a%4").c_str(), "a%4");
	zassert_str_equal(urlDecode("%zz").c_str(), "%zz");
	zassert_str_equal(urlDecode("%4z1").c_str(), "%4z1");
	zassert_str_equal(urlDecode("%%41").c_str(), "%A");
}

ZTEST_SUITE(zspot_urldecode, NULL, NULL, NULL, NULL, NULL);
