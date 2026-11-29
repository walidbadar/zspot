/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

#include <zephyr/ztest.h>

#include "core/Utils.h"

/* Whether extract<T>() at this position throws instead of reading */
template <typename T> static bool refused(const std::vector<uint8_t> &v, size_t pos)
{
	try {
		(void)extract<T>(v, pos);
	} catch (const std::runtime_error &) {
		return true;
	}
	return false;
}

/* A value that fits before the end is read as the bytes lie, up to the last one */
ZTEST(zspot_extract, test_within_bounds)
{
	const std::vector<uint8_t> v = {1, 2, 3, 4, 5, 6};
	uint16_t two;
	uint32_t four;

	zassert_equal(extract<uint8_t>(v, 0), 1);
	zassert_equal(extract<uint8_t>(v, 5), 6);

	two = extract<uint16_t>(v, 4);
	zassert_mem_equal(&two, &v[4], sizeof(two));

	four = extract<uint32_t>(v, 2);
	zassert_mem_equal(&four, &v[2], sizeof(four));

	zassert_false(refused<uint16_t>(v, 4));
	zassert_false(refused<uint32_t>(v, 2));
}

/* A value that would end past the last byte is refused, whatever the position */
ZTEST(zspot_extract, test_past_end)
{
	const std::vector<uint8_t> v = {1, 2, 3, 4, 5, 6};
	const std::vector<uint8_t> empty;

	zassert_true(refused<uint8_t>(v, 6));
	zassert_true(refused<uint16_t>(v, 5));
	zassert_true(refused<uint32_t>(v, 3));
	zassert_true(refused<uint64_t>(v, 0));
	zassert_true(refused<uint8_t>(empty, 0));
	/* A position past the end must not wrap the room that is left */
	zassert_true(refused<uint8_t>(v, SIZE_MAX));
	zassert_true(refused<uint32_t>(v, SIZE_MAX - 1));
}

ZTEST_SUITE(zspot_extract, NULL, NULL, NULL, NULL, NULL);
