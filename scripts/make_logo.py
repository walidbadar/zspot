#!/usr/bin/env python3
#
# Copyright (c) 2026 Muhammad Waleed Badar
#
# SPDX-License-Identifier: GPL-3.0-only

"""Writes the logo that shows while the player starts, from its drawing.

The UI cannot render doc/images/zspot-logo.svg, so this does it ahead of the
build, with ImageMagick. It writes two masks of 8 bits a pixel:

  logo_mask  the white parts of the logo, which the UI lays over a tile in
             its accent colour
  logo_name  the name below the logo, in the lettering of the banner, which
             is larger than the fonts of the UI

A mask suits a display of any pixel format.

    scripts/make_logo.py             writes app/src/logo.c
"""

import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DRAWING = ROOT / "doc" / "images" / "zspot-logo.svg"
OUTPUT = ROOT / "app" / "src" / "logo.c"

# The logo: its pixels on the screen, those of its drawing, and the colour of
# the tile in the drawing, which is not part of the mask
LOGO_SIZE = 160
DRAWING_SIZE = 256
TILE_COLOUR = "#1db954"

# The name, as the banner (doc/images/zspot-banner.svg) writes it
NAME = "zspot"
NAME_FONT = "DejaVu Sans, Helvetica, Arial, sans-serif"
NAME_FONT_SIZE = 44

# ImageMagick draws this many times larger and scales down, for smooth edges
OVERSAMPLING = 4

NAME_DRAWING = """\
<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}">
  <text x="{x}" y="{y}" font-family="{font}" font-size="{font_size}" font-weight="bold"
        fill="#ffffff">{name}</text>
</svg>
"""

FILE_HEADER = """\
/*
 * Copyright (c) 2026 Muhammad Waleed Badar
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

/* Written by scripts/make_logo.py from doc/images/zspot-logo.svg: change the logo there. */

#include <lvgl.h>

#include "logo.h"
"""

IMAGE = """
static const uint8_t {symbol}_pixels[] = {{
{rows}
}};

const lv_image_dsc_t {symbol} = {{
	.header = {{
		.magic = LV_IMAGE_HEADER_MAGIC,
		.cf = LV_COLOR_FORMAT_A8,
		.w = {width},
		.h = {height},
		.stride = {width},
	}},
	.data_size = sizeof({symbol}_pixels),
	.data = {symbol}_pixels,
}};
"""


def render(drawing, scale=1.0, trim=False):
    """Draws an SVG, white on black, and returns (width, height, pixels).

    A pixel is a byte: as bright as the drawing is white there.
    """
    command = ["magick", "-background", "black"]
    command += ["-density", str(96 * scale * OVERSAMPLING), "svg:-"]
    command += ["-resize", f"{100 // OVERSAMPLING}%"]
    command += ["-alpha", "off", "-colorspace", "gray"]
    if trim:
        command += ["-trim", "+repage"]
    command += ["-depth", "8", "pgm:-"]

    picture = subprocess.run(command, input=drawing.encode(), capture_output=True, check=True)

    # A PGM file: "P5", the width, the height, the brightest value, then the pixels
    magic, width, height, brightest, pixels = picture.stdout.split(maxsplit=4)
    width = int(width)
    height = int(height)
    if magic != b"P5" or brightest != b"255" or len(pixels) != width * height:
        raise SystemExit("ImageMagick did not answer with a picture of 8 bits a pixel")
    return width, height, pixels


def render_logo():
    """The white parts of the logo, at the size it has on the screen."""
    drawing = DRAWING.read_text()
    if TILE_COLOUR not in drawing:
        raise SystemExit(f"{DRAWING.name}: no tile in {TILE_COLOUR}")

    # With the tile black on black, the white parts are what is left
    drawing = drawing.replace(TILE_COLOUR, "#000000")
    return render(drawing, scale=LOGO_SIZE / DRAWING_SIZE)


def render_name():
    """The name, cut to its letters."""
    # Room around the text for any of the fonts; the trim takes it away again
    drawing = NAME_DRAWING.format(
        width=len(NAME) * NAME_FONT_SIZE,
        height=2 * NAME_FONT_SIZE,
        x=NAME_FONT_SIZE // 2,
        y=NAME_FONT_SIZE * 3 // 2,
        font=NAME_FONT,
        font_size=NAME_FONT_SIZE,
        name=NAME,
    )
    return render(drawing, trim=True)


def image(symbol, width, height, pixels):
    """A mask as the C source of an LVGL image, a row of pixels a line."""
    rows = []
    for start in range(0, len(pixels), width):
        row = pixels[start : start + width]
        rows.append("\t" + " ".join(f"0x{pixel:02x}," for pixel in row))

    return IMAGE.format(symbol=symbol, width=width, height=height, rows="\n".join(rows))


def main():
    logo = image("logo_mask", *render_logo())
    name = image("logo_name", *render_name())
    OUTPUT.write_text(FILE_HEADER + logo + name)


if __name__ == "__main__":
    main()
