/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

/**
 * @file
 * Volume knob: the rotary encoder behind the devicetree alias zspot-knob
 * turns the volume up and down, and its press, which the board reports as
 * the key INPUT_KEY_PLAYPAUSE, plays and pauses. Compiled in only when the
 * board has such a knob.
 */

#ifndef ZSPOT_SAMPLE_KNOB_H_
#define ZSPOT_SAMPLE_KNOB_H_

#include <stdint.h>

#if defined(CONFIG_ZSPOT_KNOB)

/**
 * Starts following the knob.
 *
 * Both functions are called on the system workqueue.
 *
 * @param set_volume  called with the volume the knob was turned to
 * @param pressed     called when the knob was pressed
 */
void knob_init(void (*set_volume)(uint16_t volume), void (*pressed)(void));

/** The volume was set by something else: the knob goes on from there. */
void knob_set_volume(uint16_t volume);

#else

static inline void knob_init(void (*set_volume)(uint16_t volume), void (*pressed)(void))
{
}

static inline void knob_set_volume(uint16_t volume)
{
}

#endif /* CONFIG_ZSPOT_KNOB */

#endif /* ZSPOT_SAMPLE_KNOB_H_ */
