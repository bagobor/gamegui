import struct
import unittest
import zlib

import support  # noqa: F401  (puts gamegui_devtools on the path)

from gamegui_devtools import png
from gamegui_devtools.png import Image

# What gui::devtools::encodePng (src/guidevtools/png_encode.cpp, libpng)
# writes for the 2x2 RGBA image below: an sRGB chunk, the top row with the
# Sub filter, the bottom row with Up.
SERVER_PNG = (
    b"\x89\x50\x4e\x47\x0d\x0a\x1a\x0a\x00\x00\x00\x0d\x49\x48\x44\x52\x00\x00\x00\x02"
    b"\x00\x00\x00\x02\x08\x06\x00\x00\x00\x72\xb6\x0d\x24\x00\x00\x00\x01\x73\x52\x47"
    b"\x42\x00\xae\xce\x1c\xe9\x00\x00\x00\x1a\x49\x44\x41\x54\x08\x99\x63\xe4\x12\x91"
    b"\xfb\x2f\x67\x13\x75\x92\x89\x89\x89\xf9\x37\x2b\x2b\x2b\x2b\x00\x27\x2b\x03\xd2"
    b"\x7f\x44\x7a\x1a\x00\x00\x00\x00\x49\x45\x4e\x44\xae\x42\x60\x82"
)
SERVER_PIXELS = bytes([
    10, 20, 30, 255, 40, 80, 120, 200,
    12, 22, 33, 250, 45, 85, 125, 205,
])


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def make_png(width, height, color_type, scanlines, idat_parts=1):
    """A PNG of filtered scanlines (each starts with its filter byte)."""
    header = struct.pack(">IIBBBBB", width, height, 8, color_type, 0, 0, 0)
    data = zlib.compress(bytes(scanlines))
    step = -(-len(data) // idat_parts)
    idats = b"".join(chunk(b"IDAT", data[i:i + step]) for i in range(0, len(data), step))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + idats + chunk(b"IEND", b"")


# A 2x2 RGB image: (10,20,30) (50,70,90) over (15,125,200) (60,100,250). The
# top row is unfiltered; the bottom row with each filter, worked out by hand.
RGB_TOP = [0, 10, 20, 30, 50, 70, 90]
RGB_BOTTOM = {
    0: [0, 15, 125, 200, 60, 100, 250],
    1: [1, 15, 125, 200, 45, 231, 50],      # 100 - 125 wraps to 231
    2: [2, 5, 105, 170, 10, 30, 160],
    3: [3, 10, 115, 185, 28, 3, 105],       # (200 + 90) // 2 = 145, no wrap before halving
    4: [4, 5, 105, 170, 10, 231, 50],       # predicts b, a, a
}
RGB_PIXELS = bytes([
    10, 20, 30, 255, 50, 70, 90, 255,
    15, 125, 200, 255, 60, 100, 250, 255,
])


class DecodeTest(unittest.TestCase):
    def test_server_encoder(self):
        image = png.decode(SERVER_PNG)
        self.assertEqual((image.width, image.height), (2, 2))
        self.assertEqual(image.pixels, SERVER_PIXELS)
        self.assertEqual(image.pixel(1, 1), (45, 85, 125, 205))

    def test_filters(self):
        for kind, bottom in RGB_BOTTOM.items():
            with self.subTest(filter=kind):
                image = png.decode(make_png(2, 2, 2, RGB_TOP + bottom))
                self.assertEqual(image.pixels, RGB_PIXELS)

    def test_paeth_predicts_a_b_and_c(self):
        # RGBA, 2x2: c = (100,200,200,255), b = (150,200,20,255) above,
        # a = (50,20,200,255) and x = (30,5,10,255) below. For x the channels
        # predict c, a, b and a (a tie), and every difference wraps.
        image = png.decode(make_png(2, 2, 6, [
            0, 100, 200, 200, 255, 150, 200, 20, 255,
            4, 206, 76, 0, 0, 186, 241, 246, 0,
        ]))
        self.assertEqual(image.pixels, bytes([
            100, 200, 200, 255, 150, 200, 20, 255,
            50, 20, 200, 255, 30, 5, 10, 255,
        ]))

    def test_average_on_the_first_pixel_halves_the_one_above(self):
        image = png.decode(make_png(1, 2, 6, [0, 200, 100, 51, 7, 3, 0, 0, 0, 0]))
        self.assertEqual(image.pixels, bytes([200, 100, 51, 7, 100, 50, 25, 3]))

    def test_idat_split_in_chunks(self):
        image = png.decode(make_png(2, 2, 2, RGB_TOP + RGB_BOTTOM[4], idat_parts=3))
        self.assertEqual(image.pixels, RGB_PIXELS)

    def test_wide_rows(self):
        # each filter over a row long enough for the fast paths
        width = 300
        top = bytes((i * 7) & 255 for i in range(width * 4))
        rows = [0] + list(top)
        for kind in (1, 2, 3, 4):
            rows += [kind] + [(i * 13 + kind) & 255 for i in range(width * 4)]
        image = png.decode(make_png(width, 5, 6, rows))
        self.assertEqual(image.pixels[:width * 4], top)
        prev = top
        for row, kind in enumerate((1, 2, 3, 4), start=1):
            raw = bytes((i * 13 + kind) & 255 for i in range(width * 4))
            expected = slow_unfilter(kind, raw, prev, 4)
            self.assertEqual(image.pixels[row * width * 4:(row + 1) * width * 4], expected, "filter %d" % kind)
            prev = expected

    def test_refusals(self):
        good = make_png(2, 2, 2, RGB_TOP + RGB_BOTTOM[0])
        cases = {
            "signature": b"GIF89a" + good[6:],
            "crc": good[:29] + bytes([good[29] ^ 1]) + good[30:],
            "16-bit": self.with_header(good, depth=16),
            "palette": self.with_header(good, color_type=3),
            "interlaced": self.with_header(good, interlace=1),
            "truncated": good[:-20],
            "filter 5": make_png(2, 2, 2, RGB_TOP + [5] + RGB_BOTTOM[0][1:]),
        }
        for name, data in cases.items():
            with self.subTest(name):
                with self.assertRaises(ValueError):
                    png.decode(data)

    @staticmethod
    def with_header(data, depth=8, color_type=2, interlace=0):
        header = struct.pack(">IIBBBBB", 2, 2, depth, color_type, 0, 0, interlace)
        return data[:8] + chunk(b"IHDR", header) + data[33:]


def slow_unfilter(kind, raw, prev, bpp):
    """PNG's unfiltering, byte by byte, as the specification writes it."""
    out = bytearray()
    for i, x in enumerate(raw):
        a = out[i - bpp] if i >= bpp else 0
        b = prev[i]
        c = prev[i - bpp] if i >= bpp else 0
        if kind == 1:
            pred = a
        elif kind == 2:
            pred = b
        elif kind == 3:
            pred = (a + b) // 2
        else:
            p = a + b - c
            pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
            pred = a if pa <= pb and pa <= pc else b if pb <= pc else c
        out.append((x + pred) & 255)
    return bytes(out)


class EncodeTest(unittest.TestCase):
    def test_round_trip(self):
        image = Image(3, 2, bytes(range(24)))
        data = png.encode(image)
        self.assertTrue(data.startswith(b"\x89PNG\r\n\x1a\n"))
        self.assertEqual(png.decode(data), image)

    def test_rows_are_unfiltered(self):
        data = png.encode(Image(2, 2, SERVER_PIXELS))
        idat = data.index(b"IDAT")
        length = struct.unpack(">I", data[idat - 4:idat])[0]
        raw = zlib.decompress(data[idat + 4:idat + 4 + length])
        self.assertEqual(raw, b"\x00" + SERVER_PIXELS[:8] + b"\x00" + SERVER_PIXELS[8:])


class DiffTest(unittest.TestCase):
    def setUp(self):
        self.a = Image(3, 2, bytes([100] * 24))

    def changed(self, *edits):
        pixels = bytearray(self.a.pixels)
        for index, value in edits:
            pixels[index] = value
        return Image(3, 2, bytes(pixels))

    def test_same(self):
        count, image = png.diff(self.a, Image(3, 2, bytes(self.a.pixels)))
        self.assertEqual(count, 0)
        self.assertEqual((image.width, image.height), (3, 2))
        self.assertNotIn((255, 0, 0, 255), [image.pixel(x, y) for y in range(2) for x in range(3)])

    def test_counts_pixels_past_the_tolerance(self):
        # pixel (1, 0): one channel off by 3; pixel (2, 1): alpha off by 10
        b = self.changed((4 + 1, 103), (20 + 3, 90))
        self.assertEqual(png.diff(self.a, b)[0], 2)
        self.assertEqual(png.diff(self.a, b, 2)[0], 2)
        self.assertEqual(png.diff(self.a, b, 3)[0], 1)
        self.assertEqual(png.diff(self.a, b, 10)[0], 0)

    def test_image_marks_the_pixels(self):
        count, image = png.diff(self.a, self.changed((4, 0)))
        self.assertEqual(count, 1)
        self.assertEqual(image.pixel(1, 0), (255, 0, 0, 255))
        for x, y in ((0, 0), (2, 0), (0, 1), (1, 1), (2, 1)):
            self.assertNotEqual(image.pixel(x, y), (255, 0, 0, 255))

    def test_sizes_must_match(self):
        with self.assertRaises(ValueError):
            png.diff(self.a, Image(2, 3, self.a.pixels))


if __name__ == "__main__":
    unittest.main()
