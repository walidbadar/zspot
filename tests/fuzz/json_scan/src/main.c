/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include <string.h>

#include "fuzz.h"
#include "json_scan.h"

/* The scanner reads a NUL-terminated document; nothing it returns may point outside it */
static char doc[FUZZ_MAX + 1];

static void check_inside(const char *p, size_t len)
{
	fuzz_check(p == NULL || (p >= doc && p <= doc + len));
}

void fuzz_target(const uint8_t *data, size_t len)
{
	char out[24];
	int elements = 0;

	len = MIN(len, FUZZ_MAX);
	memcpy(doc, data, len);
	doc[len] = '\0';

	for (const char *key = "id\0name\0items\0\0"; key[0] != '\0'; key += strlen(key) + 1) {
		const char *value = json_member(doc, key);

		check_inside(value, len);
		if (value != NULL) {
			if (json_string(value, out, sizeof(out))) {
				fuzz_check(strlen(out) < sizeof(out));
			}
			(void)json_uint(value, 7);
			check_inside(json_member(value, "id"), len);
		}
	}

	for (const char *e = json_first(doc); e != NULL && elements < 64; e = json_next(e)) {
		check_inside(e, len);
		elements++;
	}
}

const struct fuzz_seed fuzz_seeds[] = {
	FUZZ_SEED("{\"id\":\"p1\",\"name\":\"Mix, with ] and } inside\",\"items\":[1,2,{\"id\":\"x\"}],"
		  "\"total\":2,\"flags\":[true,false,null]}"),
	FUZZ_SEED("[{\"id\":\"a\"},{\"id\":\"b\\\"q\\\"\",\"name\":\"\\u00e4\\n\"}]"),
	FUZZ_SEED("{\"name\":\"unterminated"),
	FUZZ_SEED("{\"id\": 123456789012, \"name\": \"\", \"items\": []}"),
	FUZZ_SEED(""),
};
const size_t fuzz_seed_count = ARRAY_SIZE(fuzz_seeds);
