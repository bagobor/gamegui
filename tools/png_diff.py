#!/usr/bin/env python3
"""Says where two PNG screenshots differ: how many pixels, and the rectangle that holds them all.

    tools/png_diff.py base.png new.png
    tools/png_diff.py base.png new.png --inside 10 300 340 740

With --inside "left top right bottom" the exit status is 1 unless every differing pixel lies in
that rectangle (right and bottom are exclusive). Without it the status is 0 for images of the same
size. Reads 8-bit RGB and RGBA PNGs that are not interlaced, which is what guitest --screenshot
writes; needs nothing but Python's own library.
"""
import struct
import sys
import zlib


def read_png(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit(f"{path} is not a PNG")
    pos, idat, header = 8, [], None
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat.append(body)
        pos += 12 + length
    width, height, depth, colour, _, _, interlace = header
    if depth != 8 or colour not in (2, 6) or interlace:
        sys.exit(f"{path}: only 8-bit RGB or RGBA without interlacing is read")
    bpp = 3 if colour == 2 else 4
    raw = zlib.decompress(b"".join(idat))
    stride = width * bpp
    rows, prev = [], bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        kind = raw[start]
        line = bytearray(raw[start + 1:start + 1 + stride])
        if kind == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif kind == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif kind == 3:
            for i in range(stride):
                left = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 255
        elif kind == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(bytes(line))
        prev = line
    return width, height, bpp, rows


def main():
    args = sys.argv[1:]
    inside = None
    if "--inside" in args:
        i = args.index("--inside")
        inside = [int(v) for v in args[i + 1:i + 5]]
        del args[i:i + 5]
    if len(args) != 2 or (inside is not None and len(inside) != 4):
        sys.exit(__doc__)
    wa, ha, ba, a = read_png(args[0])
    wb, hb, bb, b = read_png(args[1])
    if (wa, ha, ba) != (wb, hb, bb):
        print(f"sizes differ: {wa}x{ha} and {wb}x{hb}")
        sys.exit(1)
    count, left, top, right, bottom = 0, wa, ha, 0, 0
    for y in range(ha):
        if a[y] == b[y]:
            continue
        ra, rb = a[y], b[y]
        for x in range(wa):
            if ra[x * ba:(x + 1) * ba] != rb[x * ba:(x + 1) * ba]:
                count += 1
                left, right = min(left, x), max(right, x + 1)
                top, bottom = min(top, y), max(bottom, y + 1)
    if not count:
        print("identical pixels")
        return
    print(f"{count} pixels differ, all inside {left} {top} {right} {bottom} (left top right bottom)")
    if inside and not (inside[0] <= left and inside[1] <= top and right <= inside[2] and bottom <= inside[3]):
        print(f"outside the allowed {' '.join(map(str, inside))}")
        sys.exit(1)


if __name__ == "__main__":
    main()
