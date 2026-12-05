"""PNG images on zlib: decode, compare, encode.

decode() reads 8-bit RGB and RGBA PNGs that are not interlaced, which is what
the DevTools server writes; diff() compares two images pixel by pixel;
encode() writes RGBA with no filters.
"""

from __future__ import annotations

import struct
import zlib
from functools import lru_cache
from itertools import accumulate

SIGNATURE = b"\x89PNG\r\n\x1a\n"

# a pixel diff() marks, and how it lightens the others
_MARK = b"\xff\x00\x00\xff"
_FADE = bytes(191 + v // 4 for v in range(256))


class Image:
    """An RGBA image, 8 bits a channel: pixels holds the rows top first,
    width * 4 bytes each."""

    __slots__ = ("width", "height", "pixels")

    def __init__(self, width: int, height: int, pixels: bytes):
        if len(pixels) != width * height * 4:
            raise ValueError("%dx%d RGBA needs %d bytes, not %d" % (width, height, width * height * 4, len(pixels)))
        self.width = width
        self.height = height
        self.pixels = bytes(pixels)

    def pixel(self, x: int, y: int) -> tuple[int, int, int, int]:
        i = (y * self.width + x) * 4
        return tuple(self.pixels[i:i + 4])

    def __eq__(self, other: object) -> bool:
        return (isinstance(other, Image) and (self.width, self.height, self.pixels)
                == (other.width, other.height, other.pixels))

    def __repr__(self) -> str:
        return "Image(%d, %d)" % (self.width, self.height)


def decode(data: bytes) -> Image:
    """The image in a PNG. Raises ValueError for what is no PNG, a broken
    one, or one that is not 8-bit RGB or RGBA without interlacing."""
    if data[:8] != SIGNATURE:
        raise ValueError("not a PNG")
    pos = 8
    header = None
    idat = []
    while True:
        if pos + 8 > len(data):
            raise ValueError("the PNG ends before its IEND chunk")
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        crc = data[pos + 8 + length:pos + 12 + length]
        if len(crc) != 4:
            raise ValueError("the PNG ends inside its %s chunk" % kind.decode("latin-1"))
        if zlib.crc32(kind + body) != struct.unpack(">I", crc)[0]:
            raise ValueError("the PNG's %s chunk fails its CRC" % kind.decode("latin-1"))
        pos += 12 + length
        if kind == b"IHDR":
            if len(body) != 13:
                raise ValueError("the PNG's IHDR chunk has %d bytes, not 13" % len(body))
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat.append(body)
        elif kind == b"IEND":
            break
    if header is None:
        raise ValueError("the PNG has no IHDR chunk")
    width, height, depth, color_type, compression, filtering, interlace = header
    if depth != 8 or color_type not in (2, 6):
        raise ValueError("only 8-bit RGB and RGBA PNGs are read (bit depth %d, colour type %d)" % (depth, color_type))
    if compression != 0 or filtering != 0 or interlace != 0:
        raise ValueError("only PNGs that are not interlaced are read")
    try:
        raw = zlib.decompress(b"".join(idat))
    except zlib.error as e:
        raise ValueError("the PNG's image data does not inflate: %s" % e) from None
    bpp = 4 if color_type == 6 else 3
    pixels = _unfilter(raw, width, height, bpp)
    if bpp == 3:
        rgba = bytearray(width * height * 4)
        for c in range(3):
            rgba[c::4] = pixels[c::3]
        rgba[3::4] = b"\xff" * (width * height)
        pixels = rgba
    return Image(width, height, bytes(pixels))


def encode(image: Image) -> bytes:
    """An RGBA PNG of the image, every row unfiltered."""
    stride = image.width * 4
    raw = b"".join(b"\x00" + image.pixels[y * stride:(y + 1) * stride] for y in range(image.height))
    header = struct.pack(">IIBBBBB", image.width, image.height, 8, 6, 0, 0, 0)
    return SIGNATURE + _chunk(b"IHDR", header) + _chunk(b"IDAT", zlib.compress(raw, 9)) + _chunk(b"IEND", b"")


def diff(a: Image, b: Image, tolerance: int = 0) -> tuple[int, Image]:
    """How many pixels differ in some channel by more than tolerance, and an
    image of a, lightened, with those pixels red. The sizes must match."""
    if (a.width, a.height) != (b.width, b.height):
        raise ValueError("%dx%d and %dx%d: the sizes differ" % (a.width, a.height, b.width, b.height))
    out = bytearray(a.pixels.translate(_FADE))
    out[3::4] = b"\xff" * (a.width * a.height)
    count = 0
    stride = a.width * 4
    for y in range(a.height):
        start = y * stride
        row_a = a.pixels[start:start + stride]
        row_b = b.pixels[start:start + stride]
        if row_a == row_b:
            continue
        for i in range(0, stride, 4):
            if max(abs(row_a[i] - row_b[i]), abs(row_a[i + 1] - row_b[i + 1]),
                   abs(row_a[i + 2] - row_b[i + 2]), abs(row_a[i + 3] - row_b[i + 3])) > tolerance:
                count += 1
                out[start + i:start + i + 4] = _MARK
    return count, Image(a.width, a.height, bytes(out))


def _chunk(kind: bytes, body: bytes) -> bytes:
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))


def _unfilter(raw: bytes, width: int, height: int, bpp: int) -> bytearray:
    stride = width * bpp
    if len(raw) != (stride + 1) * height:
        raise ValueError("the PNG's image data has %d bytes, not %d" % (len(raw), (stride + 1) * height))
    out = bytearray(stride * height)
    prev = bytes(stride)
    for y in range(height):
        start = y * (stride + 1)
        kind = raw[start]
        line = raw[start + 1:start + 1 + stride]
        if kind == 0:
            row = line
        elif kind == 1:
            row = _sub(line, bpp)
        elif kind == 2:
            row = _add(line, prev)
        elif kind == 3:
            row = _average(line, prev, bpp)
        elif kind == 4:
            row = _paeth(line, prev, bpp)
        else:
            raise ValueError("row %d of the PNG has filter %d" % (y, kind))
        out[y * stride:(y + 1) * stride] = row
        prev = bytes(row)
    return out


def _add(a: bytes, b: bytes) -> bytes:
    """a + b byte by byte, mod 256, on whole rows as integers: the low seven
    bits of each byte add without reaching the next byte, the top bit XORs."""
    n = len(a)
    low, high = _masks(n)
    x = int.from_bytes(a, "little")
    y = int.from_bytes(b, "little")
    return (((x & low) + (y & low)) ^ ((x ^ y) & high)).to_bytes(n, "little")


@lru_cache(maxsize=4)
def _masks(n: int) -> tuple[int, int]:
    return int.from_bytes(b"\x7f" * n, "little"), int.from_bytes(b"\x80" * n, "little")


def _sub(line: bytes, bpp: int) -> bytearray:
    # each channel is a running sum, mod 256
    row = bytearray(len(line))
    for c in range(bpp):
        row[c::bpp] = bytes(map((255).__and__, accumulate(line[c::bpp])))
    return row


def _average(line: bytes, prev: bytes, bpp: int) -> bytearray:
    row = bytearray(line)
    for i in range(len(row)):
        left = row[i - bpp] if i >= bpp else 0
        row[i] = (row[i] + ((left + prev[i]) >> 1)) & 255
    return row


def _paeth(line: bytes, prev: bytes, bpp: int) -> bytearray:
    row = bytearray(line)
    for i in range(min(bpp, len(row))):
        row[i] = (row[i] + prev[i]) & 255
    for i in range(bpp, len(row)):
        a = row[i - bpp]
        b = prev[i]
        c = prev[i - bpp]
        pa = abs(b - c)
        pb = abs(a - c)
        pc = abs(a + b - 2 * c)
        if pa <= pb and pa <= pc:
            row[i] = (row[i] + a) & 255
        elif pb <= pc:
            row[i] = (row[i] + b) & 255
        else:
            row[i] = (row[i] + c) & 255
    return row
