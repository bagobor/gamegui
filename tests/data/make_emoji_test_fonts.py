#!/usr/bin/env python3
"""Makes the two tiny colour fonts the tests draw emoji with.

    pip install fonttools
    python3 tests/data/make_emoji_test_fonts.py

Both have one emoji, U+1F600: a square whose left half is red and whose
right half is blue, 800 units wide, standing on the baseline.

  emoji-colr.ttf  COLR version 0: two outline layers with palette colours.
                  It also has a plain letter A, which has no colours.
  emoji-sbix.ttf  sbix: a 32 by 32 PNG picture for 40 pixels an em, and a
                  second size, 20 pixels an em, that leaves the emoji out
                  (as Apple Color Emoji leaves glyphs out of some sizes).
                  Its missing glyph has no width.
"""
import os
import struct
import zlib

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import newTable
from fontTools.ttLib.tables import sbixGlyph, sbixStrike

HERE = os.path.dirname(os.path.abspath(__file__))
# where the GUI looks for fonts: font/emojitest.font and font/emojitestpng.font name them
OUT = os.path.normpath(os.path.join(HERE, "..", "..", "bin", "data", "font", "test"))
RED = (1.0, 0.0, 0.0, 1.0)
BLUE = (0.0, 0.0, 1.0, 1.0)


def box(x0, y0, x1, y1):
    pen = TTGlyphPen(None)
    pen.moveTo((x0, y0))
    pen.lineTo((x0, y1))
    pen.lineTo((x1, y1))
    pen.lineTo((x1, y0))
    pen.closePath()
    return pen.glyph()


def empty():
    return TTGlyphPen(None).glyph()


def build(name, glyphs, cmap, notdef=500):
    order = list(glyphs)
    fb = FontBuilder(1000, isTTF=True)
    fb.setupGlyphOrder(order)
    fb.setupCharacterMap(cmap)
    fb.setupGlyf(glyphs)
    # a glyph's left side bearing is where its outline starts
    glyf = fb.font["glyf"]
    fb.setupHorizontalMetrics({
        g: (1000 if g != ".notdef" else notdef, getattr(glyf[g], "xMin", 0) if glyf[g].numberOfContours else 0)
        for g in order})
    fb.setupHorizontalHeader(ascent=800, descent=-200)
    fb.setupNameTable({"familyName": name, "styleName": "Regular"})
    fb.setupOS2(sTypoAscender=800, sTypoDescender=-200, usWinAscent=800, usWinDescent=200)
    fb.setupPost()
    return fb


def png(width, height, pixel):
    rows = b"".join(
        b"\x00" + b"".join(bytes(pixel(x, y)) for x in range(width)) for y in range(height))

    def chunk(tag, data):
        body = tag + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))

    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows, 9))
            + chunk(b"IEND", b""))


def colr():
    fb = build("Gamegui Test Emoji COLR", {
        ".notdef": empty(),
        "A": box(100, 0, 600, 700),
        "emoji": box(100, 0, 900, 800),
        "emoji.left": box(100, 0, 500, 800),
        "emoji.right": box(500, 0, 900, 800),
    }, {0x41: "A", 0x1F600: "emoji"})
    fb.setupCOLR({"emoji": [("emoji.left", 0), ("emoji.right", 1)]})
    fb.setupCPAL([[RED, BLUE]])
    fb.save(os.path.join(OUT, "emoji-colr.ttf"))


def sbix():
    fb = build("Gamegui Test Emoji sbix", {
        ".notdef": empty(),
        "emoji": empty(),
    }, {0x1F600: "emoji"}, notdef=0)
    picture = png(32, 32, lambda x, y: (255, 0, 0, 255) if x < 16 else (0, 0, 255, 255))
    # 32 pixels at 40 pixels an em: 0.8 em, starting 4 pixels (0.1 em) in
    strike = sbixStrike.Strike(ppem=40, resolution=72)
    strike.glyphs[".notdef"] = sbixGlyph.Glyph(glyphName=".notdef")
    strike.glyphs["emoji"] = sbixGlyph.Glyph(
        glyphName="emoji", graphicType="png ", imageData=picture, originOffsetX=4, originOffsetY=0)
    # a smaller size with no picture for the emoji: text of 20 pixels an em
    # or less has to take the picture of the larger size
    small = sbixStrike.Strike(ppem=20, resolution=72)
    small.glyphs[".notdef"] = sbixGlyph.Glyph(glyphName=".notdef")
    small.glyphs["emoji"] = sbixGlyph.Glyph(glyphName="emoji")
    table = newTable("sbix")
    table.version = 1
    table.flags = 1
    table.strikes = {20: small, 40: strike}
    fb.font["sbix"] = table
    fb.save(os.path.join(OUT, "emoji-sbix.ttf"))


if __name__ == "__main__":
    colr()
    sbix()
