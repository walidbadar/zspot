/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "watchdog.h"

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/task_wdt/task_wdt.h>

LOG_MODULE_DECLARE(zspot_player, LOG_LEVEL_INF);

#define TIMEOUT_MS    (CONFIG_ZSPOT_WATCHDOG_TIMEOUT_SECONDS * MSEC_PER_SEC)
#define FEED_INTERVAL K_SECONDS(CONFIG_ZSPOT_WATCHDOG_TIMEOUT_SECONDS / 4)

static void feed_workqueue(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(workqueue_feed, feed_workqueue);
static int workqueue_channel = -ENODEV;

static void expired(int channel, void *name)
{
	ARG_UNUSED(channel);

	LOG_ERR("The %s has not run for %d s: restarting", (const char *)name,
		CONFIG_ZSPOT_WATCHDOG_TIMEOUT_SECONDS);
	LOG_PANIC();
	sys_reboot(SYS_REBOOT_COLD);
}

int watchdog_watch(const char *name)
{
	int channel = task_wdt_add(TIMEOUT_MS, expired, (void *)name);

	if (channel < 0) {
		LOG_ERR("Cannot watch the %s (%d)", name, channel);
	}
	return channel;
}

void watchdog_feed(int channel)
{
	if (channel >= 0) {
		(void)task_wdt_feed(channel);
	}
}

static void feed_workqueue(struct k_work *work)
{
	ARG_UNUSED(work);

	watchdog_feed(workqueue_channel);
	k_work_reschedule(&workqueue_feed, FEED_INTERVAL);
}

int watchdog_init(void)
{
	const struct device *hardware = DEVICE_DT_GET_OR_NULL(DT_ALIAS(watchdog0));
	int ret;

	if (hardware != NULL && !device_is_ready(hardware)) {
		LOG_WRN("The hardware watchdog is not ready, going without it");
		hardware = NULL;
	}

	ret = task_wdt_init(hardware);
	if (ret != 0) {
		LOG_ERR("Cannot start the watchdog (%d)", ret);
		return ret;
	}

	workqueue_channel = watchdog_watch("system workqueue");
	if (workqueue_channel < 0) {
		return workqueue_channel;
	}
	k_work_reschedule(&workqueue_feed, FEED_INTERVAL);

	LOG_INF("Watchdog of %d s%s", CONFIG_ZSPOT_WATCHDOG_TIMEOUT_SECONDS,
		hardware != NULL ? ", with the hardware watchdog behind it" : "");
	return 0;
}
