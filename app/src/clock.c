/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

/* gmtime_r() is POSIX, which the host C library of native_sim hides under -std=c17 */
#define _POSIX_C_SOURCE 200809L

#include "clock.h"

#include <errno.h>
#include <time.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/sntp.h>
#include <zephyr/sys/clock.h>

LOG_MODULE_DECLARE(zspot_player, LOG_LEVEL_INF);

/* One query, and how many are made at the start before the build time is used */
#define QUERY_TIMEOUT_MS 3000
#define QUERIES_AT_START 3
/* Between two checks of the clock, and between two attempts while the server has not answered */
#define CHECK_INTERVAL   K_HOURS(24)
#define RETRY_INTERVAL   K_MINUTES(5)
/*
 * NTP is not authenticated, so an answer is held to what a correct one can
 * say. Before the time of the build no correct clock stands, so an answer
 * there is refused. Once the clock has been set from the server, a day's
 * drift is seconds: an answer that would move it by more than MAX_STEP is
 * refused, until the server has given it STEP_INSISTED times in a row (on the
 * retry interval), when it is taken for a change on the server's side.
 */
#define MAX_STEP         3600
#define STEP_INSISTED    3

/* The time of the build, from CMakeLists.txt */
#ifndef ZSPOT_BUILD_EPOCH
#error "ZSPOT_BUILD_EPOCH is not defined"
#endif

static void clock_check(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(check_work, clock_check);
/* Whether the clock has been set from the server, and how often a step was refused since */
static bool set_from_server;
static unsigned int steps_refused;

static void clock_log(const char *how, time_t seconds)
{
	struct tm tm;

	if (gmtime_r(&seconds, &tm) == NULL) {
		return;
	}
	LOG_INF("Clock %s: %04d-%02d-%02d %02d:%02d UTC", how, tm.tm_year + 1900, tm.tm_mon + 1,
		tm.tm_mday, tm.tm_hour, tm.tm_min);
}

static int clock_set(time_t seconds, long nanoseconds)
{
	const struct timespec now = {.tv_sec = seconds, .tv_nsec = nanoseconds};
	int ret = sys_clock_settime(SYS_CLOCK_REALTIME, &now);

	if (ret != 0) {
		LOG_ERR("Cannot set the clock (%d)", ret);
	}
	return ret;
}

/* Asks the server once and sets the clock from its answer, when that is one a clock can show. */
static int clock_query(void)
{
	struct sntp_time answer;
	time_t seconds;
	int ret;

	ret = sntp_simple(CONFIG_ZSPOT_CLOCK_SERVER, QUERY_TIMEOUT_MS, &answer);
	if (ret != 0) {
		return ret;
	}

	seconds = (time_t)answer.seconds;
	if (seconds < ZSPOT_BUILD_EPOCH) {
		LOG_WRN("Refused a time before the build from %s", CONFIG_ZSPOT_CLOCK_SERVER);
		return -EINVAL;
	}

	if (set_from_server) {
		const time_t now = time(NULL);
		const time_t step = seconds > now ? seconds - now : now - seconds;

		if (step > MAX_STEP && ++steps_refused < STEP_INSISTED) {
			LOG_WRN("Refused a step of %lld s from %s (%u of %u)", (long long)step,
				CONFIG_ZSPOT_CLOCK_SERVER, steps_refused, STEP_INSISTED);
			return -ERANGE;
		}
		if (step > MAX_STEP) {
			LOG_WRN("Taking a step of %lld s that %s insists on", (long long)step,
				CONFIG_ZSPOT_CLOCK_SERVER);
		}
	}

	ret = clock_set(seconds, ((uint64_t)answer.fraction * NSEC_PER_SEC) >> 32);
	if (ret == 0) {
		set_from_server = true;
		steps_refused = 0;
	}
	return ret;
}

/* On the system workqueue: a query a day, or every few minutes until one is answered */
static void clock_check(struct k_work *work)
{
	int ret = clock_query();

	ARG_UNUSED(work);

	if (ret == 0) {
		clock_log("checked", time(NULL));
		k_work_reschedule(&check_work, CHECK_INTERVAL);
	} else {
		LOG_WRN("No answer from %s (%d)", CONFIG_ZSPOT_CLOCK_SERVER, ret);
		k_work_reschedule(&check_work, RETRY_INTERVAL);
	}
}

int clock_init(void)
{
	int ret = -EAGAIN;

	for (int attempt = 0; attempt < QUERIES_AT_START && ret != 0; attempt++) {
		ret = clock_query();
	}
	if (ret == 0) {
		clock_log("set from " CONFIG_ZSPOT_CLOCK_SERVER, time(NULL));
		k_work_reschedule(&check_work, CHECK_INTERVAL);
		return 0;
	}

	/*
	 * Without the server the clock would say 1970 and no certificate would
	 * be valid yet. From the time of the build, one that was valid then
	 * passes, including one that has expired since.
	 */
	LOG_WRN("No answer from %s (%d): the clock runs from the time of the build",
		CONFIG_ZSPOT_CLOCK_SERVER, ret);
	if (clock_set(ZSPOT_BUILD_EPOCH, 0) == 0) {
		clock_log("set from the build", time(NULL));
	}
	k_work_reschedule(&check_work, RETRY_INTERVAL);
	return ret;
}
