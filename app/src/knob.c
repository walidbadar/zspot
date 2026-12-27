/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#include "knob.h"

/* One step of the knob: a thirty-second of the range */
#define KNOB_STEP (UINT16_MAX / 32)

/* The volume as it was last set, by the knob or by something else */
static uint16_t volume = UINT16_MAX;
/* Steps of the knob that knob_apply() has not taken yet */
static atomic_t steps;
/* The knob was pressed since knob_apply() last ran */
static atomic_t was_pressed;
static void (*set_volume)(uint16_t volume);
static void (*pressed)(void);

static void knob_apply(struct k_work *work);
static K_WORK_DEFINE(knob_work, knob_apply);

/*
 * The steps are added up and applied on the system workqueue, and a press is
 * passed on there: both take the network, which the input thread must not
 * wait for.
 */
static void knob_apply(struct k_work *work)
{
	int32_t turned = atomic_clear(&steps);
	uint16_t new_volume = CLAMP((int32_t)volume + turned * KNOB_STEP, 0, UINT16_MAX);

	ARG_UNUSED(work);

	if (new_volume != volume && set_volume != NULL) {
		volume = new_volume;
		set_volume(new_volume);
	}
	if (atomic_clear(&was_pressed) && pressed != NULL) {
		pressed();
	}
}

static void on_turn(struct input_event *event, void *user_data)
{
	ARG_UNUSED(user_data);

	if (event->type == INPUT_EV_REL && event->code == INPUT_REL_WHEEL) {
		atomic_add(&steps, event->value);
		k_work_submit(&knob_work);
	}
}

/* The press comes as a play/pause key, from whatever device the board reports it with */
static void on_key(struct input_event *event, void *user_data)
{
	ARG_UNUSED(user_data);

	if (event->type == INPUT_EV_KEY && event->code == INPUT_KEY_PLAYPAUSE &&
	    event->value != 0) {
		atomic_set(&was_pressed, 1);
		k_work_submit(&knob_work);
	}
}

INPUT_CALLBACK_DEFINE_NAMED(DEVICE_DT_GET(DT_ALIAS(zspot_knob)), on_turn, NULL, knob_turn);
INPUT_CALLBACK_DEFINE_NAMED(NULL, on_key, NULL, knob_key);

void knob_init(void (*set_volume_cb)(uint16_t volume), void (*pressed_cb)(void))
{
	set_volume = set_volume_cb;
	pressed = pressed_cb;
}

void knob_set_volume(uint16_t new_volume)
{
	volume = new_volume;
}
