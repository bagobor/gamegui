#!/usr/bin/env python3
"""Draws the shape masks of the material skin (bin/data/imageset/material.imageset).

    tools/skin_field/draw_masks.py [directory]

Writes circle.png, arrow_up.png, arrow_down.png, arrow_right.png, close.png,
grip.png, frame.png and frame_bold.png next to this script (or into the
directory given). box.png and tick.png were drawn by hand and are kept as they
are. Then build the atlas:

    tools/make_distance_field.py --size 48 --spread 12 bin/data/imageset/material_field.png \\
        tools/skin_field/{box,circle,tick,arrow_up,arrow_down,arrow_right,close,grip,frame,frame_bold}.png

Needs only Python 3.
"""

import math
import os
import struct
import sys
import zlib

UNIT = 384          # mask pixels on the longer side: 8 for a field texel at --size 48


def write_mask(path, width, height, inside):
    """Writes a grey PNG: white where inside(x, y) holds for the pixel's centre.

    x and y run 0..1 across the longer side of the mask."""
    scale = 1.0 / max(width, height)
    raw = bytearray()
    for j in range(height):
        raw.append(0)
        y = (j + 0.5) * scale
        raw += bytes(255 if inside((i + 0.5) * scale, y) else 0 for i in range(width))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    with open(path, "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n")
        out.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0)))
        out.write(chunk(b"IDAT", zlib.compress(bytes(raw), 9)))
        out.write(chunk(b"IEND", b""))
    print(f"wrote {path}: {width} x {height}")


def circle(x, y):
    return (x - 0.5) ** 2 + (y - 0.5) ** 2 <= 0.25


def triangle(a, b, c):
    def side(p, q, x, y):
        return (q[0] - p[0]) * (y - p[1]) - (q[1] - p[1]) * (x - p[0])

    def inside(x, y):
        s1, s2, s3 = side(a, b, x, y), side(b, c, x, y), side(c, a, x, y)
        return (s1 >= 0 and s2 >= 0 and s3 >= 0) or (s1 <= 0 and s2 <= 0 and s3 <= 0)
    return inside


def rounded_box(x0, y0, x1, y1, radius):
    def inside(x, y):
        if not (x0 <= x <= x1 and y0 <= y <= y1):
            return False
        cx = min(max(x, x0 + radius), x1 - radius)
        cy = min(max(y, y0 + radius), y1 - radius)
        return (x - cx) ** 2 + (y - cy) ** 2 <= radius * radius
    return inside


def frame(radius, thickness):
    """A hollow rounded box: the outline of a control that shows what is behind it."""
    outer = rounded_box(0.0, 0.0, 1.0, 1.0, radius)
    inner = rounded_box(thickness, thickness, 1.0 - thickness, 1.0 - thickness,
                        max(radius - thickness, 0.0))
    return lambda x, y: outer(x, y) and not inner(x, y)


def strokes(lines, width):
    """Lines with round ends."""
    half = width * 0.5

    def distance(x, y, p, q):
        dx, dy = q[0] - p[0], q[1] - p[1]
        t = ((x - p[0]) * dx + (y - p[1]) * dy) / (dx * dx + dy * dy)
        t = max(0.0, min(1.0, t))
        return math.hypot(x - p[0] - t * dx, y - p[1] - t * dy)

    def inside(x, y):
        return any(distance(x, y, p, q) <= half for p, q in lines)
    return inside


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.abspath(__file__))
    half = UNIT // 2

    def path(name):
        return os.path.join(out, name)

    write_mask(path("circle.png"), UNIT, UNIT, circle)
    # arrows fill their box: twice as wide as they are tall
    write_mask(path("arrow_down.png"), UNIT, half, triangle((0.0, 0.0), (1.0, 0.0), (0.5, 0.5)))
    write_mask(path("arrow_up.png"), UNIT, half, triangle((0.0, 0.5), (1.0, 0.5), (0.5, 0.0)))
    write_mask(path("arrow_right.png"), half, UNIT, triangle((0.0, 0.0), (0.0, 1.0), (0.5, 0.5)))
    write_mask(path("close.png"), UNIT, UNIT,
               strokes([((0.09, 0.09), (0.91, 0.91)), ((0.91, 0.09), (0.09, 0.91))], 0.15))
    # two strokes across the bottom right corner
    write_mask(path("grip.png"), UNIT, UNIT,
               strokes([((0.93, 0.25), (0.25, 0.93)), ((0.93, 0.62), (0.62, 0.93))], 0.13))
    # Outlines, sliced by the skin: 16 texels of corner under a 4 texel line
    # (a text field: 4 units of corner, 1 of line), and a line as thick as
    # its corner (a check box: 2 and 2).
    write_mask(path("frame.png"), UNIT, UNIT, frame(16.0 / 48.0, 4.0 / 48.0))
    write_mask(path("frame_bold.png"), UNIT, UNIT, frame(6.0 / 48.0, 6.0 / 48.0))


if __name__ == "__main__":
    main()
