#!/usr/bin/env python3
#
# Copyright (c) 2026 Muhammad Waleed Badar
#
# SPDX-License-Identifier: GPL-3.0-only

"""Draws the icons of the UI and writes them as LVGL fonts.

The symbols that come with the fonts of LVGL are heavy and have sharp corners,
and there is no microphone among them. These are drawn from a few shapes
instead, with rounded corners, in the three sizes the UI is laid out in. Each
size is a font of a few glyphs, 8 bits a pixel, so that the UI shows and
colours them like any other label.

    scripts/make_icons.py            writes app/src/icons.c
    scripts/make_icons.py --preview icons.png
                                     also draws them, enlarged, to look at
"""

import argparse
import math
import struct
import zlib
from pathlib import Path

OUTPUT = Path(__file__).resolve().parent.parent / "app" / "src" / "icons.c"

# The fonts, and the pixels of their icons. Play and pause stand on a disc,
# next and previous beside it; the line is as high as the largest icon.
SIZES = (
    ("small", {"play": 22, "skip": 24, "repeat": 26, "search": 16, "microphone": 20}),
    ("medium", {"play": 30, "skip": 34, "repeat": 36, "search": 22, "microphone": 27}),
    ("large", {"play": 36, "skip": 41, "repeat": 44, "search": 28, "microphone": 35}),
)

# The glyphs, in the order of their characters: see icons.h
GLYPHS = ("play", "pause", "next", "previous", "repeat", "search", "microphone")
FIRST_CHAR = ord("A")


# --- Shapes: distance from a point to the edge, negative inside -------------
# The icons are drawn in a square from -1 to 1, y pointing down.


def polygon(p, points):
    x, y = p
    best = float("inf")
    inside = False
    for i, (ax, ay) in enumerate(points):
        bx, by = points[i - 1]
        ex, ey = bx - ax, by - ay
        wx, wy = x - ax, y - ay
        t = max(0.0, min(1.0, (wx * ex + wy * ey) / (ex * ex + ey * ey)))
        best = min(best, math.hypot(wx - ex * t, wy - ey * t))
        if (ay > y) != (by > y) and x < ax + (y - ay) * ex / ey:
            inside = not inside
    return -best if inside else best


def rounded(distance, radius):
    return distance - radius


def box(p, centre, half, radius=0.0):
    qx = abs(p[0] - centre[0]) - half[0] + radius
    qy = abs(p[1] - centre[1]) - half[1] + radius
    outside = math.hypot(max(qx, 0.0), max(qy, 0.0))
    return outside + min(max(qx, qy), 0.0) - radius


def line(p, start, end, width):
    ex, ey = end[0] - start[0], end[1] - start[1]
    wx, wy = p[0] - start[0], p[1] - start[1]
    t = max(0.0, min(1.0, (wx * ex + wy * ey) / (ex * ex + ey * ey)))
    return math.hypot(wx - ex * t, wy - ey * t) - width / 2


def outline(distance, width):
    return abs(distance) - width / 2


def mirrored(shape):
    return lambda p: shape((-p[0], p[1]))


# --- The icons ---------------------------------------------------------------


def play(p):
    return rounded(polygon(p, ((-0.62, -0.86), (0.88, 0.0), (-0.62, 0.86))), 0.08)


def pause(p):
    return min(
        box(p, (-0.50, 0.0), (0.27, 0.94), 0.06),
        box(p, (0.50, 0.0), (0.27, 0.94), 0.06),
    )


def next_(p):
    # The triangle runs into the bar it points at
    return min(
        rounded(polygon(p, ((-0.90, -0.90), (0.72, 0.0), (-0.90, 0.90))), 0.04),
        box(p, (0.80, 0.0), (0.15, 0.94), 0.03),
    )


def repeat(p):
    # A loop with round corners. Its lower side is open left of the middle,
    # where the arrow that comes from the right points.
    loop = outline(box(p, (0.0, -0.12), (0.90, 0.64), 0.36), 0.17)
    loop = max(loop, -box(p, (-0.34, 0.52), (0.22, 0.20)))
    arrow = min(
        line(p, (-0.12, 0.52), (0.14, 0.27), 0.17),
        line(p, (-0.12, 0.52), (0.14, 0.77), 0.17),
    )
    return min(loop, arrow)


def search(p):
    # A magnifier: the glass and its handle
    glass = outline(math.hypot(p[0] + 0.20, p[1] + 0.20) - 0.50, 0.17)
    return min(glass, line(p, (0.24, 0.24), (0.76, 0.76), 0.19))


def tapered(p, start, start_radius, end, end_radius):
    # A bar with round ends that narrows from one end to the other
    ex, ey = end[0] - start[0], end[1] - start[1]
    length = math.hypot(ex, ey)
    wx, wy = p[0] - start[0], p[1] - start[1]
    along = (wx * ex + wy * ey) / length
    across = abs(wx * ey - wy * ex) / length
    slope = (start_radius - end_radius) / length
    flat = math.sqrt(1 - slope * slope)
    where = along * flat - across * slope
    if where < 0:
        return math.hypot(across, along) - start_radius
    if where > flat * length:
        return math.hypot(across, along - length) - end_radius
    return across * flat + along * slope - start_radius


def microphone(p):
    # Held at a slant: the round head at the top right, and under it the
    # handle, slimmer than the head, which narrows a little to its round end
    # at the bottom left. Both are outlines.
    centre, end = (0.42, -0.42), (-0.58, 0.58)
    head = math.hypot(p[0] - centre[0], p[1] - centre[1]) - 0.42
    handle = max(tapered(p, centre, 0.34, end, 0.24), -head)
    return min(outline(head, 0.15), outline(handle, 0.15))


SHAPES = {
    "play": play,
    "pause": pause,
    "next": next_,
    "previous": mirrored(next_),
    "repeat": repeat,
    "search": search,
    "microphone": microphone,
}

# The glyphs whose size goes by another name in SIZES
SIZED_AS = {"pause": "play", "next": "skip", "previous": "skip"}


def size_of(glyph, sizes):
    return sizes[SIZED_AS.get(glyph, glyph)]


def draw(shape, size):
    """The icon as rows of opacities, 0 to 255, size pixels a side."""
    scale = size / 2
    rows = []
    for row in range(size):
        y = (row + 0.5) / scale - 1
        rows.append(
            bytes(
                round(255 * max(0.0, min(1.0, 0.5 - shape(((col + 0.5) / scale - 1, y)) * scale)))
                for col in range(size)
            )
        )
    return rows


# --- Output ------------------------------------------------------------------


def font(name, sizes):
    line_height = max(sizes.values())
    bitmap = []
    glyphs = ["\t{0},"]
    for glyph in GLYPHS:
        size = size_of(glyph, sizes)
        rows = draw(SHAPES[glyph], size)
        # A smaller icon stands in the middle of the line
        glyphs.append(
            f"\t{{.bitmap_index = {sum(len(row) for row in bitmap)}, "
            f".adv_w = {size * 16}, .box_w = {size}, .box_h = {size}, "
            f".ofs_y = {(line_height - size) // 2}}},"
        )
        bitmap += rows

    lines = [f"/* {name}: a line of {line_height} px */", ""]
    lines.append(f"static const uint8_t {name}_bitmap[] = {{")
    for row in bitmap:
        lines.append("\t" + " ".join(f"0x{value:02x}," for value in row))
    lines += ["};", ""]
    lines.append(f"static const lv_font_fmt_txt_glyph_dsc_t {name}_glyphs[] = {{")
    lines += glyphs
    lines += ["};", ""]
    lines += [
        f"static const lv_font_fmt_txt_dsc_t {name}_dsc = {{",
        f"\t.glyph_bitmap = {name}_bitmap,",
        f"\t.glyph_dsc = {name}_glyphs,",
        "\t.cmaps = &cmap,",
        "\t.cmap_num = 1,",
        "\t.bpp = 8,",
        "};",
        "",
        f"const lv_font_t icons_{name} = {{",
        "\t.get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,",
        "\t.get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,",
        f"\t.line_height = {line_height},",
        "\t.subpx = LV_FONT_SUBPX_NONE,",
        "#if LV_VERSION_CHECK(9, 3, 0)",
        "\t.static_bitmap = 1,",
        "#endif",
        f"\t.dsc = &{name}_dsc,",
        "};",
        "",
    ]
    return lines


def source():
    lines = [
        "/*",
        " * Copyright (c) 2026 Muhammad Waleed Badar",
        " *",
        " * SPDX-License-Identifier: GPL-3.0-only",
        " */",
        "",
        "/* Written by scripts/make_icons.py, which draws the icons: change them there. */",
        "",
        "#include <lvgl.h>",
        "",
        '#include "icons.h"',
        "",
        "static const lv_font_fmt_txt_cmap_t cmap = {",
        f"\t.range_start = {FIRST_CHAR},",
        f"\t.range_length = {len(GLYPHS)},",
        "\t.glyph_id_start = 1,",
        "\t.type = LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY,",
        "};",
        "",
    ]
    for name, sizes in SIZES:
        lines += font(name, sizes)
    return "\n".join(lines).rstrip() + "\n"


def preview(path, zoom=6, gap=8):
    """The largest icons side by side, enlarged, on the colours of the UI."""
    _, sizes = SIZES[-1]
    line_height = max(sizes.values())
    background, text, disc = (0x12, 0x12, 0x12), (0xB3, 0xB3, 0xB3), (0xFF, 0xFF, 0xFF)
    cell = line_height + 2 * gap
    width, height = cell * len(GLYPHS), cell
    pixels = [[background] * width for _ in range(height)]

    for index, glyph in enumerate(GLYPHS):
        size = size_of(glyph, sizes)
        on_disc = glyph in ("play", "pause")
        left = index * cell + (cell - size) // 2
        top = (cell - size) // 2
        if on_disc:
            centre = (index * cell + cell / 2, cell / 2)
            for y in range(height):
                for x in range(index * cell, (index + 1) * cell):
                    if math.hypot(x + 0.5 - centre[0], y + 0.5 - centre[1]) < cell / 2 - 1:
                        pixels[y][x] = disc
        colour = background if on_disc else text
        for y, row in enumerate(draw(SHAPES[glyph], size)):
            for x, opacity in enumerate(row):
                under = pixels[top + y][left + x]
                pixels[top + y][left + x] = tuple(
                    (c * opacity + u * (255 - opacity)) // 255 for c, u in zip(colour, under)
                )

    raw = b"".join(
        b"\x00" + b"".join(bytes(pixel) * zoom for pixel in row)
        for row in pixels
        for _ in range(zoom)
    )

    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))

    header = struct.pack(">IIBBBBB", width * zoom, height * zoom, 8, 2, 0, 0, 0)
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(raw))
        + chunk(b"IEND", b"")
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--preview", type=Path, help="also draw the icons to this PNG file")
    args = parser.parse_args()

    OUTPUT.write_text(source())
    if args.preview:
        preview(args.preview)


if __name__ == "__main__":
    main()
