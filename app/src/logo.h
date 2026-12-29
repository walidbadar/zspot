/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

/*
 * The logo of zspot and its name, for the screen: scripts/make_logo.py writes
 * them, the logo from the drawing in doc/images/zspot-logo.svg.
 */

#ifndef ZSPOT_SAMPLE_LOGO_H_
#define ZSPOT_SAMPLE_LOGO_H_

#include <lvgl.h>

/*
 * The white parts of the logo, a mask of 8 bits a pixel as large as the tile
 * they stand on. The tile is a box with corners rounded by
 * LOGO_TILE_RADIUS_PERCENT of its size.
 */
extern const lv_image_dsc_t logo_mask;

/* The name "zspot" for below the logo, a mask as well */
extern const lv_image_dsc_t logo_name;

#define LOGO_TILE_RADIUS_PERCENT 22

#endif /* ZSPOT_SAMPLE_LOGO_H_ */
