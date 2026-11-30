/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include <string>

#include "core/Utils.h"
#include "fuzz.h"

/* Decoding never makes a text longer */
void fuzz_target(const uint8_t *data, size_t len)
{
	std::string in(reinterpret_cast<const char *>(data), len);
	std::string out = urlDecode(in);

	fuzz_check(out.size() <= in.size());
}

const struct fuzz_seed fuzz_seeds[] = {
	FUZZ_SEED("userName=alice&blob=AbC%2B%2F%3D%3D&clientKey=%00%ff&deviceName=zspot"),
	FUZZ_SEED("a+b%20c%2"),
	FUZZ_SEED("%%%%%G1%4"),
	FUZZ_SEED(""),
};
const size_t fuzz_seed_count = ARRAY_SIZE(fuzz_seeds);
