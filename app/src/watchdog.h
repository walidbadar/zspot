/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

/*
 * The watchdog of the player: a task watchdog (CONFIG_ZSPOT_WATCHDOG) that the
 * threads it cannot do without feed, with the hardware watchdog (devicetree
 * alias watchdog0) behind it. A thread that has not fed for
 * CONFIG_ZSPOT_WATCHDOG_TIMEOUT_SECONDS restarts the device.
 */

#ifndef ZSPOT_SAMPLE_WATCHDOG_H_
#define ZSPOT_SAMPLE_WATCHDOG_H_

#include <errno.h>

#if defined(CONFIG_ZSPOT_WATCHDOG)

/** Starts the watchdog and watches the system workqueue. Call first. */
int watchdog_init(void);

/**
 * Watches another thread, which feeds the channel returned from itself.
 *
 * @param name Names the thread in the log when it has stopped
 * @return The channel, or a negative errno
 */
int watchdog_watch(const char *name);

/** Feeds a channel; a negative one is ignored. */
void watchdog_feed(int channel);

#else

static inline int watchdog_init(void)
{
	return -ENOTSUP;
}

static inline int watchdog_watch(const char *name)
{
	return -ENOTSUP;
}

static inline void watchdog_feed(int channel)
{
}

#endif /* CONFIG_ZSPOT_WATCHDOG */

#endif /* ZSPOT_SAMPLE_WATCHDOG_H_ */
