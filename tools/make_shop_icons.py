#!/usr/bin/env python3
"""Draws the prototype shop icons into bin/data/imageset/shop_icons.png and
writes shop_icons.imageset next to it.

The icons are placeholders for trying out a shop layout: eight kinds of
goods, six damage types, five skill trees, three coins and a slot frame that
a window tints with a rarity colour. Each icon is a few signed distance
shapes with a dark outline, so the script needs nothing but the standard
library. Run it from anywhere:

    python3 tools/make_shop_icons.py
"""

import math
import os
import struct
import zlib

CELL = 64           # pixels per icon
COLUMNS = 8
OUTLINE = (0.12, 0.11, 0.14)
OUTLINE_WIDTH = 0.035   # in icon units: the icon is 1 x 1


# --- distance functions: negative inside, in icon units ---------------------

def circle(cx, cy, r):
    return lambda x, y: math.hypot(x - cx, y - cy) - r


def box(cx, cy, hw, hh, r=0.0):
    def d(x, y):
        qx = abs(x - cx) - hw + r
        qy = abs(y - cy) - hh + r
        return math.hypot(max(qx, 0.0), max(qy, 0.0)) + min(max(qx, qy), 0.0) - r
    return d


def segment(ax, ay, bx, by, r):
    def d(x, y):
        px, py = x - ax, y - ay
        vx, vy = bx - ax, by - ay
        h = max(0.0, min(1.0, (px * vx + py * vy) / (vx * vx + vy * vy)))
        return math.hypot(px - vx * h, py - vy * h) - r
    return d


def polygon(points):
    def d(x, y):
        best = float("inf")
        inside = False
        n = len(points)
        for i in range(n):
            ax, ay = points[i]
            bx, by = points[i - 1]
            ex, ey = bx - ax, by - ay
            wx, wy = x - ax, y - ay
            h = max(0.0, min(1.0, (wx * ex + wy * ey) / (ex * ex + ey * ey)))
            best = min(best, math.hypot(wx - ex * h, wy - ey * h))
            if (ay > y) != (by > y) and x < ax + (y - ay) * ex / ey:
                inside = not inside
        return -best if inside else best
    return d


def star(cx, cy, outer, inner, points, turn=0.0):
    pts = []
    for i in range(points * 2):
        a = turn - math.pi / 2 + i * math.pi / points
        r = outer if i % 2 == 0 else inner
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    return polygon(pts)


def union(*shapes):
    return lambda x, y: min(s(x, y) for s in shapes)


def smooth_union(a, b, k):
    def d(x, y):
        da, db = a(x, y), b(x, y)
        h = max(k - abs(da - db), 0.0) / k
        return min(da, db) - h * h * k * 0.25
    return d


def intersect(*shapes):
    return lambda x, y: max(s(x, y) for s in shapes)


def subtract(a, b):
    return lambda x, y: max(a(x, y), -b(x, y))


def below(y0):
    """Everything under the line y = y0."""
    return lambda x, y: y0 - y


def above(y0):
    return lambda x, y: y - y0


def left_of(x0):
    return lambda x, y: x - x0


def rotated(shape, degrees, cx=0.5, cy=0.5):
    a = math.radians(degrees)
    c, s = math.cos(a), math.sin(a)

    def d(x, y):
        dx, dy = x - cx, y - cy
        return shape(cx + dx * c + dy * s, cy - dx * s + dy * c)
    return d


def scaled(shape, k, cx=0.5, cy=0.5):
    return lambda x, y: shape(cx + (x - cx) / k, cy + (y - cy) / k) * k


# --- icons: lists of (shape, colour, outlined) ------------------------------

def layer(shape, colour, outlined=True):
    return (shape, colour, outlined)


STEEL = (0.80, 0.83, 0.88)
GOLD = (0.95, 0.74, 0.22)
WOOD = (0.55, 0.34, 0.17)
LEATHER = (0.42, 0.26, 0.14)
WHITE = (0.97, 0.97, 0.97)


def sword_layers(colour_blade=STEEL, colour_hilt=GOLD, angle=45.0, k=1.0):
    blade = polygon([(0.5, 0.06), (0.565, 0.17), (0.565, 0.62), (0.435, 0.62), (0.435, 0.17)])
    guard = box(0.5, 0.655, 0.18, 0.04, 0.02)
    grip = box(0.5, 0.76, 0.04, 0.08)
    pommel = circle(0.5, 0.87, 0.055)
    parts = [(grip, LEATHER), (blade, colour_blade), (guard, colour_hilt), (pommel, colour_hilt)]
    return [layer(scaled(rotated(s, angle), k), c) for s, c in parts]


def arrow_layers():
    shaft = segment(0.5, 0.22, 0.5, 0.86, 0.024)
    head = polygon([(0.5, 0.05), (0.61, 0.25), (0.39, 0.25)])
    left = polygon([(0.48, 0.66), (0.35, 0.77), (0.35, 0.93), (0.48, 0.83)])
    right = polygon([(0.52, 0.66), (0.65, 0.77), (0.65, 0.93), (0.52, 0.83)])
    red = (0.85, 0.22, 0.2)
    return [layer(rotated(s, 45.0), c) for s, c in
            [(shaft, WOOD), (left, red), (right, red), (head, STEEL)]]


def badge(colour, symbol):
    hexagon = polygon([(0.5 + 0.44 * math.cos(math.radians(a)), 0.5 + 0.44 * math.sin(math.radians(a)))
                       for a in range(-90, 270, 60)])
    return [layer(hexagon, colour)] + symbol


def coin(colour, rim):
    return [
        layer(circle(0.5, 0.5, 0.4), colour),
        layer(subtract(circle(0.5, 0.5, 0.31), circle(0.5, 0.5, 0.27)), rim, False),
        layer(star(0.5, 0.5, 0.15, 0.065, 4), rim, False),
    ]


ICONS = {
    # goods
    "Sword": sword_layers(),
    "Shield": [
        layer(polygon([(0.17, 0.12), (0.83, 0.12), (0.83, 0.46), (0.76, 0.64), (0.64, 0.79),
                       (0.5, 0.9), (0.36, 0.79), (0.24, 0.64), (0.17, 0.46)]), (0.22, 0.42, 0.78)),
        layer(box(0.5, 0.47, 0.045, 0.33), GOLD, False),
        layer(box(0.5, 0.38, 0.29, 0.045), GOLD, False),
        layer(circle(0.5, 0.38, 0.09), GOLD),
    ],
    "Potion": [
        layer(union(circle(0.5, 0.63, 0.26), box(0.5, 0.3, 0.085, 0.14)), (0.86, 0.92, 0.95)),
        layer(intersect(circle(0.5, 0.63, 0.215), above(0.53)), (0.86, 0.17, 0.25), False),
        layer(box(0.5, 0.13, 0.1, 0.055, 0.02), WOOD),
        layer(circle(0.41, 0.6, 0.04), WHITE, False),
    ],
    "Scroll": [
        layer(box(0.5, 0.5, 0.27, 0.3), (0.93, 0.86, 0.67)),
        layer(segment(0.18, 0.2, 0.82, 0.2, 0.075), (0.82, 0.71, 0.5)),
        layer(segment(0.18, 0.8, 0.82, 0.8, 0.075), (0.82, 0.71, 0.5)),
    ] + [layer(segment(0.34, y, 0.66, y, 0.016), (0.55, 0.42, 0.3), False) for y in (0.39, 0.5, 0.61)],
    "Ring": [
        layer(subtract(circle(0.5, 0.6, 0.27), circle(0.5, 0.6, 0.19)), GOLD),
        layer(polygon([(0.5, 0.13), (0.65, 0.3), (0.5, 0.45), (0.35, 0.3)]), (0.25, 0.75, 0.9)),
        layer(polygon([(0.5, 0.18), (0.57, 0.27), (0.5, 0.27)]), WHITE, False),
    ],
    "Helmet": [
        layer(intersect(circle(0.5, 0.58, 0.34), above(0.62)), STEEL),
        layer(box(0.5, 0.64, 0.37, 0.055, 0.025), (0.66, 0.69, 0.75)),
        layer(box(0.5, 0.75, 0.05, 0.13, 0.02), (0.66, 0.69, 0.75)),
        layer(box(0.5, 0.5, 0.22, 0.032, 0.015), OUTLINE, False),
        layer(segment(0.5, 0.24, 0.5, 0.08, 0.04), (0.85, 0.2, 0.2)),
    ],
    "Bow": [
        layer(intersect(subtract(circle(0.8, 0.5, 0.44), circle(0.8, 0.5, 0.37)), left_of(0.6)), WOOD),
        layer(segment(0.6, 0.11, 0.6, 0.89, 0.012), (0.92, 0.9, 0.82), False),
        layer(box(0.375, 0.5, 0.05, 0.08, 0.02), LEATHER),
    ],
    "Arrow": arrow_layers(),

    # damage types
    "DamagePhysical": [
        layer(star(0.5, 0.5, 0.44, 0.22, 8, math.radians(11)), (0.72, 0.74, 0.78)),
        layer(star(0.5, 0.5, 0.2, 0.1, 8, math.radians(11)), WHITE, False),
    ],
    "DamageFire": [
        layer(smooth_union(circle(0.5, 0.64, 0.25), polygon([(0.53, 0.04), (0.74, 0.5), (0.26, 0.5)]), 0.15),
              (0.95, 0.42, 0.12)),
        layer(smooth_union(circle(0.5, 0.71, 0.13), polygon([(0.5, 0.33), (0.62, 0.66), (0.38, 0.66)]), 0.1),
              (1.0, 0.85, 0.3), False),
    ],
    "DamageFrost": [
        layer(union(*[rotated(segment(0.5, 0.1, 0.5, 0.9, 0.04), a) for a in (0, 60, 120)]
                    + [rotated(segment(0.5, 0.25, x, 0.14, 0.03), a) for a in range(0, 360, 60) for x in (0.4, 0.6)]),
              (0.62, 0.86, 1.0)),
    ],
    "DamageLightning": [
        layer(polygon([(0.6, 0.05), (0.24, 0.55), (0.47, 0.55), (0.36, 0.95), (0.78, 0.4),
                       (0.54, 0.4), (0.68, 0.05)]), (1.0, 0.86, 0.18)),
    ],
    "DamagePoison": [
        layer(smooth_union(circle(0.5, 0.63, 0.27), polygon([(0.5, 0.06), (0.74, 0.52), (0.26, 0.52)]), 0.12),
              (0.35, 0.78, 0.25)),
        layer(circle(0.42, 0.62, 0.07), (0.7, 0.95, 0.55), False),
        layer(circle(0.58, 0.75, 0.045), (0.7, 0.95, 0.55), False),
    ],
    "DamageArcane": [
        layer(star(0.5, 0.5, 0.45, 0.14, 4), (0.66, 0.4, 0.95)),
        layer(circle(0.5, 0.5, 0.09), (0.93, 0.85, 1.0), False),
    ],

    # skill trees: a badge in the tree's colour with its sign
    "TreeWarrior": badge((0.78, 0.2, 0.2), sword_layers(WHITE, WHITE, 0.0, 0.62)),
    "TreeRanger": badge((0.22, 0.62, 0.3), [
        layer(rotated(intersect(circle(0.36, 0.5, 0.25), circle(0.64, 0.5, 0.25)), 45.0), WHITE),
        layer(rotated(segment(0.32, 0.5, 0.68, 0.5, 0.015), 45.0), (0.22, 0.62, 0.3), False),
    ]),
    "TreeMage": badge((0.3, 0.38, 0.85), [layer(star(0.5, 0.52, 0.27, 0.11, 5), WHITE)]),
    "TreeRogue": badge((0.36, 0.3, 0.42), sword_layers(WHITE, WHITE, -35.0, 0.5)),
    "TreeCleric": badge((0.88, 0.66, 0.2), [
        layer(union(box(0.5, 0.5, 0.06, 0.25, 0.02), box(0.5, 0.42, 0.19, 0.06, 0.02)), WHITE),
    ]),

    # coins
    "CoinGold": coin((0.98, 0.78, 0.22), (0.78, 0.55, 0.1)),
    "CoinSilver": coin((0.85, 0.87, 0.9), (0.6, 0.63, 0.68)),
    "CoinCopper": coin((0.85, 0.5, 0.28), (0.62, 0.32, 0.16)),

    # the slot behind a good's icon: white, tinted by the window with its rarity
    "Slot": [
        layer(box(0.5, 0.5, 0.47, 0.47, 0.13), (1.0, 1.0, 1.0), False),
        layer(subtract(box(0.5, 0.5, 0.47, 0.47, 0.13), box(0.5, 0.5, 0.41, 0.41, 0.09)), (0.78, 0.78, 0.78), False),
    ],
}


# --- rasteriser -------------------------------------------------------------

def shade(colour, y):
    """A little light from above: lighter at the top of the icon."""
    k = 1.12 - 0.24 * y
    return tuple(min(1.0, c * k) for c in colour)


def render(layers):
    """RGBA rows of floats, premultiplied, for one icon."""
    px = 1.0 / CELL
    out = [[(0.0, 0.0, 0.0, 0.0)] * CELL for _ in range(CELL)]
    for shape, colour, outlined in layers:
        for j in range(CELL):
            y = (j + 0.5) * px
            row = out[j]
            for i in range(CELL):
                x = (i + 0.5) * px
                d = shape(x, y)
                if d > OUTLINE_WIDTH + px:
                    continue
                r, g, b, a = row[i]
                if outlined:
                    ao = max(0.0, min(1.0, 0.5 - (d - OUTLINE_WIDTH) / px))
                    r, g, b, a = (OUTLINE[0] * ao + r * (1 - ao), OUTLINE[1] * ao + g * (1 - ao),
                                  OUTLINE[2] * ao + b * (1 - ao), ao + a * (1 - ao))
                af = max(0.0, min(1.0, 0.5 - d / px))
                if af > 0.0:
                    c = shade(colour, y) if colour is not OUTLINE else colour
                    r, g, b, a = (c[0] * af + r * (1 - af), c[1] * af + g * (1 - af),
                                  c[2] * af + b * (1 - af), af + a * (1 - af))
                row[i] = (r, g, b, a)
    return out


def write_png(path, width, height, pixels):
    raw = bytearray()
    for row in pixels:
        raw.append(0)
        for r, g, b, a in row:
            if a > 0.0:
                r, g, b = r / a, g / a, b / a
            raw.extend(int(round(max(0.0, min(1.0, v)) * 255)) for v in (r, g, b, a))

    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def main():
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "bin", "data", "imageset")
    names = list(ICONS)
    rows = (len(names) + COLUMNS - 1) // COLUMNS
    width, height = COLUMNS * CELL, rows * CELL
    atlas = [[(0.0, 0.0, 0.0, 0.0)] * width for _ in range(height)]
    places = {}
    for n, name in enumerate(names):
        cx, cy = (n % COLUMNS) * CELL, (n // COLUMNS) * CELL
        places[name] = (cx, cy)
        for j, row in enumerate(render(ICONS[name])):
            atlas[cy + j][cx:cx + CELL] = row
    write_png(os.path.join(root, "shop_icons.png"), width, height, atlas)

    lines = ['<?xml version="1.0" ?>',
             "<!-- Placeholder icons for the shop prototype (guitest/shop_demo.xml), made by",
             "     tools/make_shop_icons.py: edit that script, not this file. -->",
             '<Imageset id="shop_icons">',
             "  <Textures>",
             '    <Texture id="0" file="shop_icons.png" />',
             "  </Textures>",
             "  <Images>"]
    for name in names:
        x, y = places[name]
        lines.append('    <Image id="%s" width="%d" height="%d" >' % (name, CELL, CELL))
        lines.append('      <Rect Texture="0" left="%d" top="%d" right="%d" bottom="%d" x="0" y="0" />'
                     % (x, y, x + CELL, y + CELL))
        lines.append("    </Image>")
    lines += ["  </Images>", "</Imageset>", ""]
    with open(os.path.join(root, "shop_icons.imageset"), "w") as f:
        f.write("\n".join(lines))
    print("%d icons, %dx%d atlas" % (len(names), width, height))


if __name__ == "__main__":
    main()
