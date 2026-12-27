/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

/*
 * The icons of the UI, as fonts of their own: lighter than the symbols that
 * come with the fonts of LVGL, with round corners, and with a microphone,
 * which those have none of. A label shows and colours them like any other
 * text. They are drawn by scripts/make_icons.py.
 */

#ifndef ZSPOT_SAMPLE_ICONS_H_
#define ZSPOT_SAMPLE_ICONS_H_

#include <lvgl.h>

/* The texts of the icons */
#define ICON_PLAY       "A"
#define ICON_PAUSE      "B"
#define ICON_NEXT       "C"
#define ICON_PREVIOUS   "D"
#define ICON_REPEAT     "E"
#define ICON_SEARCH     "F"
#define ICON_MICROPHONE "G"

/* For a display of the size the UI is designed for, and for larger ones */
extern const lv_font_t icons_small;
extern const lv_font_t icons_medium;
extern const lv_font_t icons_large;

#endif /* ZSPOT_SAMPLE_ICONS_H_ */
