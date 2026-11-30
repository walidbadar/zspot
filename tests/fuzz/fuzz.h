/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

/*
 * A fuzz target: fuzz_target() takes one input, fuzz_seeds the inputs to start
 * from, and fuzz_check() what must hold. Built with CONFIG_ARCH_POSIX_LIBFUZZER
 * (clang) the target runs under LLVM's libFuzzer; otherwise it is a test that
 * runs the seeds and a mutation of them (fuzz.c).
 */

#ifndef ZSPOT_TESTS_FUZZ_H_
#define ZSPOT_TESTS_FUZZ_H_

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#ifndef CONFIG_ARCH_POSIX_LIBFUZZER
#include <zephyr/ztest.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* The largest input of the mutation; libFuzzer sets its own */
#define FUZZ_MAX 1024

struct fuzz_seed {
	const uint8_t *data;
	size_t len;
};

#define FUZZ_SEED(text) {(const uint8_t *)(text), sizeof(text) - 1}

/* Given by the target */
void fuzz_target(const uint8_t *data, size_t len);
extern const struct fuzz_seed fuzz_seeds[];
extern const size_t fuzz_seed_count;

#ifdef CONFIG_ARCH_POSIX_LIBFUZZER
#define fuzz_check(cond)                                                                           \
	do {                                                                                       \
		if (!(cond)) {                                                                     \
			abort();                                                                   \
		}                                                                                  \
	} while (0)
#else
#define fuzz_check(cond) zassert_true(cond, #cond)
#endif

#ifdef __cplusplus
}
#endif

#endif /* ZSPOT_TESTS_FUZZ_H_ */
