#!/usr/bin/env python3
"""Turns shape masks into a distance field atlas for imageset field layers.

    tools/make_distance_field.py [--size 32] [--spread 4] out.png mask.png [mask.png ...]

Each mask is a PNG of one shape, drawn large (eight or more mask pixels per
field texel) in its box: white or opaque is inside, black or clear outside.
A mask with an alpha channel is read by its alpha, unless it is opaque all
over: then, like a mask without one, by its brightness.
The shape's box becomes --size texels on its longer side, plus --spread texels
of margin all round, and the cells are packed left to right into out.png. The
alpha of a texel is the distance to the outline: 128 on it, 255 --spread texels
inside, 0 that far outside. The script prints the <Rect> of each cell for the
imageset; see "Distance field layers" in docs/xml-reference.md.

Needs only Python 3: PNGs are read and written here (8 bits a channel, not
interlaced).
"""

import argparse
import math
import struct
import sys
import zlib

INF = 1e20


def read_png(path):
    """Returns (width, height, coverage) with coverage 0..255, row by row."""
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit(f"{path}: not a PNG file")
    pos, idat, palette, trns = 8, b"", None, None
    width = height = depth = ctype = interlace = None
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            width, height, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif kind == b"PLTE":
            palette = body
        elif kind == b"tRNS":
            trns = body
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    if depth != 8 or interlace:
        sys.exit(f"{path}: only 8-bit, non-interlaced PNGs are read")
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(ctype)
    if channels is None:
        sys.exit(f"{path}: unknown PNG colour type {ctype}")

    raw = zlib.decompress(idat)
    stride = width * channels
    rows, prev = [], bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        ftype = raw[start]
        line = bytearray(raw[start + 1:start + 1 + stride])
        if ftype == 1:
            for i in range(channels, stride):
                line[i] = (line[i] + line[i - channels]) & 255
        elif ftype == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif ftype == 3:
            for i in range(stride):
                left = line[i - channels] if i >= channels else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 255
        elif ftype == 4:
            for i in range(stride):
                a = line[i - channels] if i >= channels else 0
                b = prev[i]
                c = prev[i - channels] if i >= channels else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pred = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pred) & 255
        rows.append(line)
        prev = line

    # An image with an alpha channel is read by it, unless it is opaque all
    # over: then its shape is in the colours, as in an image without alpha.
    opaque = ctype in (4, 6) and all(line[i] == 255 for line in rows
                                     for i in range(channels - 1, stride, channels))

    coverage = []
    for line in rows:
        if ctype == 0:
            coverage.append(list(line))
        elif ctype == 2:
            coverage.append([(line[i] * 299 + line[i + 1] * 587 + line[i + 2] * 114) // 1000
                             for i in range(0, stride, 3)])
        elif ctype == 3:
            if trns:
                coverage.append([trns[i] if i < len(trns) else 255 for i in line])
            else:
                coverage.append([(palette[i * 3] * 299 + palette[i * 3 + 1] * 587 + palette[i * 3 + 2] * 114) // 1000
                                 for i in line])
        elif ctype == 4:
            coverage.append([line[i if opaque else i + 1] for i in range(0, stride, 2)])
        elif opaque:
            coverage.append([(line[i] * 299 + line[i + 1] * 587 + line[i + 2] * 114) // 1000
                             for i in range(0, stride, 4)])
        else:
            coverage.append([line[i + 3] for i in range(0, stride, 4)])
    return width, height, coverage


def write_png(path, width, height, alpha_rows):
    """Writes white RGBA pixels with the given alpha."""
    raw = bytearray()
    for row in alpha_rows:
        raw.append(0)
        for a in row:
            raw += bytes((255, 255, 255, a))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    with open(path, "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n")
        out.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)))
        out.write(chunk(b"IDAT", zlib.compress(bytes(raw), 9)))
        out.write(chunk(b"IEND", b""))


def distance_1d(f):
    """Squared distance transform of one line (Felzenszwalb and Huttenlocher)."""
    n = len(f)
    d, v, z = [0.0] * n, [0] * n, [0.0] * (n + 1)
    k = 0
    z[0], z[1] = -INF, INF
    for q in range(1, n):
        while True:
            p = v[k]
            s = ((f[q] + q * q) - (f[p] + p * p)) / (2 * q - 2 * p)
            if s > z[k]:
                break
            k -= 1
        k += 1
        v[k] = q
        z[k], z[k + 1] = s, INF
    k = 0
    for q in range(n):
        while z[k + 1] < q:
            k += 1
        p = v[k]
        d[q] = (q - p) * (q - p) + f[p]
    return d


def distance_to(inside, width, height):
    """Distance from every pixel to the nearest pixel where inside is true."""
    grid = [[0.0 if inside[y][x] else INF for x in range(width)] for y in range(height)]
    for x in range(width):
        column = distance_1d([grid[y][x] for y in range(height)])
        for y in range(height):
            grid[y][x] = column[y]
    return [[math.sqrt(v) for v in distance_1d(row)] for row in grid]


def make_field(path, size, spread):
    """Returns (cell width, cell height, rows of field bytes) for one mask."""
    width, height, coverage = read_png(path)
    scale = max(width, height) / size          # mask pixels per texel
    if scale < 4:
        print(f"{path}: only {scale:.1f} mask pixels per texel; draw the mask larger for a clean field",
              file=sys.stderr)
    cell_w = int(math.ceil(width / scale)) + 2 * spread
    cell_h = int(math.ceil(height / scale)) + 2 * spread

    # the mask with the margin around it, in mask pixels
    pad = int(math.ceil(spread * scale)) + 1
    full_w, full_h = width + 2 * pad, height + 2 * pad
    inside = [[False] * full_w for _ in range(full_h)]
    for y in range(height):
        row, target = coverage[y], inside[y + pad]
        for x in range(width):
            target[x + pad] = row[x] >= 128
    if not any(any(row) for row in inside):
        sys.exit(f"{path}: the mask is empty")

    to_shape = distance_to(inside, full_w, full_h)
    to_outside = distance_to([[not v for v in row] for row in inside], full_w, full_h)

    def signed(x, y):
        # distances run between pixel centres: the outline lies half a pixel in
        x = min(max(x, 0), full_w - 1)
        y = min(max(y, 0), full_h - 1)
        return to_outside[y][x] - 0.5 if inside[y][x] else 0.5 - to_shape[y][x]

    rows = []
    for j in range(cell_h):
        row = []
        for i in range(cell_w):
            # the texel's footprint in the mask, averaged over a grid of samples
            x0 = pad + (i - spread) * scale
            y0 = pad + (j - spread) * scale
            steps = max(1, min(4, int(scale)))
            total = 0.0
            for sy in range(steps):
                for sx in range(steps):
                    total += signed(int(x0 + (sx + 0.5) * scale / steps), int(y0 + (sy + 0.5) * scale / steps))
            texels = total / (steps * steps) / scale
            row.append(max(0, min(255, int(round(128 + texels * 128 / spread)))))
        rows.append(row)
    return cell_w, cell_h, rows


def main():
    parser = argparse.ArgumentParser(description="Make a distance field atlas from shape masks.")
    parser.add_argument("--size", type=int, default=32, help="texels on the longer side of a shape's box (default 32)")
    parser.add_argument("--spread", type=int, default=4, help="texels the field reaches either side of the outline (default 4)")
    parser.add_argument("out", help="the atlas PNG to write")
    parser.add_argument("masks", nargs="+", help="mask PNGs, one shape each")
    args = parser.parse_args()
    if args.size < 4 or args.spread < 2:
        sys.exit("--size must be at least 4 and --spread at least 2")

    cells = [make_field(path, args.size, args.spread) for path in args.masks]
    atlas_w = sum(c[0] for c in cells)
    atlas_h = max(c[1] for c in cells)
    atlas = [[0] * atlas_w for _ in range(atlas_h)]
    x = 0
    for path, (cell_w, cell_h, rows) in zip(args.masks, cells):
        for j in range(cell_h):
            atlas[j][x:x + cell_w] = rows[j]
        print(f'<!-- {path} --> <Rect left="{x}" top="0" right="{x + cell_w}" bottom="{cell_h}" field="{args.spread}" />')
        x += cell_w
    write_png(args.out, atlas_w, atlas_h, atlas)
    print(f"wrote {args.out}: {atlas_w} x {atlas_h}", file=sys.stderr)


if __name__ == "__main__":
    main()
