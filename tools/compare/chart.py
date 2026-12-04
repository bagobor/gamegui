#!/usr/bin/env python3
"""Draws the README's performance chart, light and dark SVG, from results.py's JSON.

    tools/compare/chart.py build/compare/results.json docs/images [--machine "Apple M5 MacBook Air"]

writes performance.svg and performance-dark.svg into the folder.
"""
import json
import math
import os
import sys

data = json.load(open(sys.argv[1]))
outdir = sys.argv[2]
machine = sys.argv[sys.argv.index("--machine") + 1] if "--machine" in sys.argv else "Apple M5 MacBook Air"

THEMES = {
    "light": dict(surface="#ffffff", ink="#191919", ink2="#666666", base="#c2c2c2", grid="#e7e7e7",
                  gamegui="#257de0", lvgl="#f47230", cegui="#00b894"),
    "dark": dict(surface="#191919", ink="#efefef", ink2="#9c9c9c", base="#474747", grid="#303030",
                 gamegui="#338ced", lvgl="#e76624", cegui="#00a888"),
}

PANELS = [
    ("Whole frame redrawn", "every widget drawn again", [
        ("LVGL 9.6, software", "lvgl", "lvgl|full|t1|wall"),
        ("gamegui, software, Material skin", "gamegui", "gamegui|sw-full|default|t1|cpu"),
        ("gamegui, software, classic skin", "gamegui", "gamegui|sw-full|classic|t1|cpu"),
        ("gamegui, Metal, every window rebuilt", "gamegui", "gamegui|gpu-rebuild-metal|default|t0|cpu"),
        ("CEGUI 0.8.7, OpenGL 3, every window", "cegui", "cegui|gl|full|wall"),
    ]),
    ("A slider moved", "the slider, a progress bar and a percentage label change", [
        ("LVGL 9.6, software", "lvgl", "lvgl|slider|t1|wall"),
        ("gamegui, software, Material skin", "gamegui", "gamegui|sw-slider|default|t1|cpu"),
        ("gamegui, Metal", "gamegui", "gamegui|gpu-slider-metal|default|t0|cpu"),
        ("CEGUI 0.8.7, OpenGL 3", "cegui", "cegui|gl|slider|wall"),
    ]),
    ("Nothing changed", "gamegui: one caret blinks every half second", [
        ("LVGL 9.6, software", "lvgl", "lvgl|idle|t1|wall"),
        ("gamegui, software, Material skin", "gamegui", "gamegui|sw-still|default|t1|cpu"),
        ("gamegui, Metal", "gamegui", "gamegui|gpu-still-metal|default|t0|cpu"),
        ("CEGUI 0.8.7, OpenGL 3", "cegui", "cegui|gl|static|wall"),
    ]),
]

W = 860
LABEL_W = 268
X0 = LABEL_W + 16          # bar baseline
X1 = W - 70                # longest bar ends here; its value label goes after it
ROW = 24
BAR = 14
FONT = 'font-family="system-ui, -apple-system, Segoe UI, Helvetica, Arial, sans-serif"'


def nice_ticks(vmax):
    raw = vmax / 4
    mag = 10 ** math.floor(math.log10(raw))
    for m in (1, 2, 2.5, 5, 10):
        if raw <= m * mag:
            step = m * mag
            break
    top = step * math.ceil(vmax / step)
    return [i * step for i in range(int(round(top / step)) + 1)], top


def tick(v):
    return "0" if v == 0 else fmt(v)


def fmt(v):
    if v < 0.0005:
        return "< 0.001" if v >= 0 else "0"
    if v < 0.01:
        return "%.3f" % v
    if v < 10:
        return "%.2f" % v
    return "%.1f" % v


def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;")


def bar_path(x, y, w, h, r=4):
    # Flat at the baseline, rounded at the data end.
    if w <= 0.5:
        return ""
    r = min(r, w, h / 2)
    return ("M%.1f,%.1f H%.1f Q%.1f,%.1f %.1f,%.1f V%.1f Q%.1f,%.1f %.1f,%.1f H%.1f Z" %
            (x, y, x + w - r, x + w, y, x + w, y + r, y + h - r, x + w, y + h, x + w - r, y + h, x))


def draw(theme):
    t = THEMES[theme]
    out = []
    y = 28
    out.append('<text x="0" y="%d" font-size="17" font-weight="600" fill="%s">Milliseconds per frame on the app\'s thread, '
               'lower is better</text>' % (y, t["ink"]))
    y += 20
    out.append('<text x="0" y="%d" font-size="12.5" fill="%s">Same scene, 2048×1536 pixels, %s, one rendering thread. '
               'Each panel has its own scale.</text>' % (y, t["ink2"], esc(machine)))
    # Legend
    y += 24
    lx = 0
    for key, name in (("gamegui", "gamegui"), ("lvgl", "LVGL"), ("cegui", "CEGUI")):
        out.append('<rect x="%d" y="%d" width="12" height="12" rx="3" fill="%s"/>' % (lx, y - 10, t[key]))
        out.append('<text x="%d" y="%d" font-size="12.5" fill="%s">%s</text>' % (lx + 17, y, t["ink2"], esc(name)))
        lx += 17 + 7.2 * len(name) + 22
    y += 14
    for title, sub, rows in PANELS:
        vals = [data.get(k) for _, _, k in rows]
        missing = [k for (_, _, k), v in zip(rows, vals) if v is None]
        if missing:
            sys.exit("missing: %s" % missing)
        ticks, top = nice_ticks(max(vals))
        scale = (X1 - X0) / top
        y += 30
        out.append('<text x="0" y="%d" font-size="14.5" fill="%s"><tspan font-weight="600">%s</tspan>'
                   '<tspan dx="8" font-size="12.5" fill="%s">— %s</tspan></text>' % (y, t["ink"], esc(title), t["ink2"], esc(sub)))
        y += 12
        top_y = y
        for tv in ticks[1:]:
            gx = X0 + tv * scale
            out.append('<line x1="%.1f" y1="%d" x2="%.1f" y2="%d" stroke="%s" stroke-width="1"/>' %
                       (gx, top_y, gx, top_y + ROW * len(rows) + 4, t["grid"]))
        for (label, key, _), v in zip(rows, vals):
            cy = y + ROW / 2
            out.append('<text x="%d" y="%.1f" font-size="13" text-anchor="end" dominant-baseline="central" '
                       'fill="%s">%s</text>' % (LABEL_W, cy, t["ink"], esc(label)))
            w = v * scale
            p = bar_path(X0, cy - BAR / 2, w, BAR)
            if p:
                out.append('<path d="%s" fill="%s"><title>%s: %s ms</title></path>' % (p, t[key], esc(label), esc(fmt(v))))
            out.append('<text x="%.1f" y="%.1f" font-size="12.5" dominant-baseline="central" fill="%s" '
                       'style="font-variant-numeric: tabular-nums">%s</text>' % (X0 + max(w, 0) + 6, cy, t["ink2"], esc(fmt(v))))
            y += ROW
        out.append('<line x1="%d" y1="%d" x2="%d" y2="%d" stroke="%s" stroke-width="1"/>' %
                   (X0, top_y, X0, y + 4, t["base"]))
        y += 4
        for tv in ticks:
            gx = X0 + tv * scale
            out.append('<text x="%.1f" y="%d" font-size="11" text-anchor="middle" fill="%s" '
                       'style="font-variant-numeric: tabular-nums">%s</text>' % (gx, y + 14, t["ink2"], tick(tv)))
        y += 18
    H = y + 12
    head = ('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="-12 0 %d %d" %s>'
            '<rect x="-12" y="0" width="%d" height="%d" rx="8" fill="%s"/>' %
            (W + 24, H, W + 24, H, FONT, W + 24, H, t["surface"]))
    return head + "\n".join(out) + "</svg>\n"


os.makedirs(outdir, exist_ok=True)
for theme, name in (("light", "performance.svg"), ("dark", "performance-dark.svg")):
    open("%s/%s" % (outdir, name), "w").write(draw(theme))
    print("wrote %s/%s" % (outdir, name))
