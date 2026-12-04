#!/usr/bin/env python3
"""Reads compare.sh's output, keeps the best of the trials' medians (lowest time; highest share of
unchanged frames), prints them and writes them as JSON for chart.py.

    tools/compare/results.py build/compare/raw.txt build/compare/results.json
"""
import json
import sys
from collections import defaultdict

best = defaultdict(lambda: None)


def keep(key, value, highest=False):
    if highest:
        if best[key] is None or value > best[key]:
            best[key] = value
        return
    if value < 0:
        return
    if best[key] is None or value < best[key]:
        best[key] = value


lines = open(sys.argv[1]).read().splitlines()
for i, line in enumerate(lines):
    f = line.split()
    if not f:
        continue
    if f[0] == "LV":
        # LV mode variant LVBENCH mode w h units median mean p10 p90 LVCPU mode units cpu
        mode, var = f[1], f[2]
        keep(("lvgl", mode, var, "wall"), float(f[8]))
        keep(("lvgl", mode, var, "cpu"), float(f[-1]))
    elif f[0] == "GG" and len(f) > 4:
        # GG label scheme tN BENCH api w h mean median begin update render end gpu [unchanged reused repainted]
        label, scheme, t = f[1], f[2], f[3]
        b = f[4:]
        update, render, end, gpu = float(b[7]), float(b[8]), float(b[9]), float(b[10])
        k = ("gamegui", label, scheme, t)
        keep(k + ("cpu",), update + render)
        keep(k + ("update",), update)
        keep(k + ("render",), render)
        keep(k + ("present",), end)
        keep(k + ("gpu",), gpu)
        if len(b) > 13:
            keep(k + ("unchanged",), float(b[11]), highest=True)
            keep(k + ("kept_vertices",), float(b[12]), highest=True)
            keep(k + ("repainted",), float(b[13]))
    elif f[0] == "CE" and len(f) > 3:
        # CE variant mode CEBENCH mode w h update render swap gpu wall thread_cpu
        var, mode = f[1], f[2]
        b = f[3:]
        keep(("cegui", var, mode, "wall"), float(b[8]))
        keep(("cegui", var, mode, "thread_cpu"), float(b[9]))
        keep(("cegui", var, mode, "gpu"), float(b[7]))
        keep(("cegui", var, mode, "swap"), float(b[6]))

out = {"|".join(k): round(v, 3) for k, v in sorted(best.items()) if v is not None}
for k, v in out.items():
    print("%-55s %8.3f" % (k, v))
if len(sys.argv) > 2:
    json.dump(out, open(sys.argv[2], "w"), indent=1)
