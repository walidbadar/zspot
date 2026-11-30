/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "fuzz.h"

#include <string.h>

#include <zephyr/kernel.h>

#ifdef CONFIG_ARCH_POSIX_LIBFUZZER

/* Each input comes in as an interrupt and is run on the main thread, as in Zephyr's fuzz sample */

#include <nsi_main.h>
#include <zephyr/arch/posix/posix_soc_if.h>
#include <zephyr/irq.h>

static const uint8_t *input;
static size_t input_len;
static K_SEM_DEFINE(input_ready, 0, K_SEM_MAX_LIMIT);

static void input_isr(const void *arg)
{
	ARG_UNUSED(arg);
	k_sem_give(&input_ready);
}

int main(void)
{
	IRQ_CONNECT(CONFIG_ARCH_POSIX_FUZZ_IRQ, 0, input_isr, NULL, 0);
	irq_enable(CONFIG_ARCH_POSIX_FUZZ_IRQ);

	while (true) {
		k_sem_take(&input_ready, K_FOREVER);
		fuzz_target(input, input_len);
	}
	return 0;
}

#if defined(CONFIG_BOARD_NATIVE_SIM)
NATIVE_SIMULATOR_IF
#endif
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t len)
{
	static bool started;

	if (!started) {
		nsi_init(0, NULL);
		started = true;
	}
	input = data;
	input_len = len;
	hw_irq_ctrl_set_irq(CONFIG_ARCH_POSIX_FUZZ_IRQ);
	nsi_exec_for(k_ticks_to_us_ceil64(CONFIG_ARCH_POSIX_FUZZ_TICKS));
	return 0;
}

#else /* a test: the seeds, then mutations of them */

#ifndef FUZZ_ITERATIONS
#define FUZZ_ITERATIONS 20000
#endif

/* Bytes that mean something to a parser */
static const uint8_t special[] = {0, 0xff, '%', '&', '=', '+', '"', '\\', '[', ']', '{', '}',
				  ',', ':', '\n', ' ', '0', '9', '.', '-'};

static uint32_t state = 0x9E3779B9;

static uint32_t next_random(void)
{
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	return state;
}

static size_t below(size_t n)
{
	return n == 0 ? 0 : next_random() % n;
}

/* One change to the input; the length may change */
static size_t mutate(uint8_t *buf, size_t len)
{
	size_t at = below(len + 1);
	size_t n;

	switch (next_random() % 8) {
	case 0: /* a bit */
		if (len > 0) {
			buf[below(len)] ^= 1 << below(8);
		}
		break;
	case 1: /* a byte */
		if (len > 0) {
			buf[below(len)] = (uint8_t)next_random();
		}
		break;
	case 2: /* a byte a parser knows */
		if (len > 0) {
			buf[below(len)] = special[below(ARRAY_SIZE(special))];
		}
		break;
	case 3: /* a piece gone */
		n = below(len - at + 1);
		memmove(buf + at, buf + at + n, len - at - n);
		len -= n;
		break;
	case 4: /* a piece twice */
		n = MIN(below(len - at + 1), FUZZ_MAX - len);
		memmove(buf + at + n, buf + at, len - at);
		len += n;
		break;
	case 5: /* random bytes in */
		n = MIN(1 + below(8), FUZZ_MAX - len);
		memmove(buf + at + n, buf + at, len - at);
		for (size_t i = 0; i < n; i++) {
			buf[at + i] = (uint8_t)next_random();
		}
		len += n;
		break;
	case 6: /* a piece of another seed in */
		{
			const struct fuzz_seed *other = &fuzz_seeds[below(fuzz_seed_count)];
			size_t from = below(other->len + 1);

			n = MIN(below(other->len - from + 1), FUZZ_MAX - len);
			memmove(buf + at + n, buf + at, len - at);
			memcpy(buf + at, other->data + from, n);
			len += n;
		}
		break;
	default: /* cut */
		len = at;
		break;
	}
	return len;
}

ZTEST(fuzz, test_seeds)
{
	for (size_t i = 0; i < fuzz_seed_count; i++) {
		fuzz_target(fuzz_seeds[i].data, fuzz_seeds[i].len);
	}
}

ZTEST(fuzz, test_mutations)
{
	static uint8_t buf[FUZZ_MAX];

	for (int i = 0; i < FUZZ_ITERATIONS; i++) {
		const struct fuzz_seed *seed = &fuzz_seeds[below(fuzz_seed_count)];
		size_t len = MIN(seed->len, FUZZ_MAX);

		memcpy(buf, seed->data, len);
		for (int changes = 1 + below(4); changes > 0; changes--) {
			len = mutate(buf, len);
		}
		fuzz_target(buf, len);
	}
}

ZTEST_SUITE(fuzz, NULL, NULL, NULL, NULL, NULL);

#endif /* CONFIG_ARCH_POSIX_LIBFUZZER */
