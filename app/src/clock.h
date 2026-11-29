/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

/*
 * The clock of the device, which the validity periods of the certificates
 * are checked against (CONFIG_MBEDTLS_HAVE_TIME_DATE). The device has no
 * clock that keeps running: the time comes from an NTP server once the
 * network is up (CONFIG_ZSPOT_CLOCK_SERVER) and is checked against it once a
 * day. Until the server has answered, the clock runs from the time of the
 * build.
 */

#ifndef ZSPOT_SAMPLE_CLOCK_H_
#define ZSPOT_SAMPLE_CLOCK_H_

#include <errno.h>

#if defined(CONFIG_SNTP)

/**
 * Sets the clock. Call once the network is up; returns when the server has
 * answered or the attempts are used up, a few seconds at most.
 *
 * @return 0 when the clock was set from the server, or a negative errno when
 *         it runs from the time of the build until the server answers
 */
int clock_init(void);

#else

static inline int clock_init(void)
{
	return -ENOTSUP;
}

#endif /* CONFIG_SNTP */

#endif /* ZSPOT_SAMPLE_CLOCK_H_ */
