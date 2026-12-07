#!/usr/bin/env python3
"""Makes the tiny font the tests fall back to for characters DejaVu lacks.

    pip install fonttools
    python3 tests/data/make_fallback_test_font.py

Two files with the same characters: fallback-cjk.ttf is light (weight 300),
fallback-second.ttf regular (400), to check that the order they are listed in
decides which draws, not their weights. Each has U+FF08, U+3042, U+65E5 and U+672C, each a filled square 1000 units wide, and a
plain letter A so that the tests can tell which font drew one.
"""
import os

from make_emoji_test_fonts import OUT, box, build, empty

for name, weight in (("fallback-cjk", 300), ("fallback-second", 400)):
    fb = build("Gamegui Test " + name, {
        ".notdef": empty(),
        "A": box(100, 0, 600, 700),
        "hiragana_a": box(100, 0, 900, 800),
        "sun": box(100, 0, 900, 800),
        "book": box(100, 0, 900, 800),
        "paren": box(100, 0, 900, 800),
    }, {0x41: "A", 0x3042: "hiragana_a", 0x65E5: "sun", 0x672C: "book", 0xFF08: "paren"})
    fb.font["OS/2"].usWeightClass = weight
    fb.save(os.path.join(OUT, name + ".ttf"))
