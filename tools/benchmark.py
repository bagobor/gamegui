#!/usr/bin/env python3
"""Times every renderer a guitest build has and prints a Markdown table.

Each trial runs `guitest --renderer <api> --bench <frames>` once per
renderer, taking turns so that a burst of background load hits them all
alike. The trial with the lowest median CPU time (GUI update plus device
draw) counts for each renderer: the others were slowed by something outside
the program. The software renderer also runs on one thread
(GAMEGUI_SOFTWARE_THREADS=1) to show what the threads buy.

    tools/benchmark.py build/rel/guitest
    tools/benchmark.py build/rel/guitest --trials 5 --frames 2000 --size 1280 720

Close other programs and keep the window in front while it runs: a hidden
or covered window is throttled by the window system.
"""

import argparse
import os
import re
import subprocess
import sys


def available(guitest):
    out = subprocess.run([guitest, "--help"], capture_output=True, text=True).stdout
    m = re.search(r"this build has: (.*)", out)
    if not m:
        sys.exit("Could not read the renderer list from %s --help" % guitest)
    return [name.strip() for name in m.group(1).split(",") if name.strip()]


def run(guitest, api, frames, size, threads=None):
    cmd = [guitest, "--renderer", api, "--bench", str(frames)]
    if size:
        cmd += ["--size", str(size[0]), str(size[1])]
    env = dict(os.environ)
    if threads:
        env["GAMEGUI_SOFTWARE_THREADS"] = str(threads)
    out = subprocess.run(cmd, capture_output=True, text=True, env=env)
    for line in out.stdout.splitlines():
        if line.startswith("BENCH "):
            f = line.split()
            # BENCH api w h frame_mean frame_median begin update render end gpu
            return {
                "pixels": "%sx%s" % (f[2], f[3]),
                "mean": float(f[4]),
                "frame": float(f[5]),
                "begin": float(f[6]),
                "update": float(f[7]),
                "render": float(f[8]),
                "end": float(f[9]),
                "gpu": float(f[10]),
            }
    sys.stderr.write("%s failed (exit %d):\n%s%s" % (" ".join(cmd), out.returncode, out.stdout, out.stderr))
    return None


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("guitest", nargs="?", default="build/guitest")
    p.add_argument("--renderers", help="comma-separated, default: all the build has")
    p.add_argument("--frames", type=int, default=1000, help="timed frames per run (default 1000)")
    p.add_argument("--trials", type=int, default=3, help="runs per renderer (default 3)")
    p.add_argument("--size", type=int, nargs=2, metavar=("W", "H"), help="window size")
    args = p.parse_args()

    apis = args.renderers.split(",") if args.renderers else available(args.guitest)
    runs = [(api, api, None) for api in apis]
    if "software" in apis:
        runs.append(("software, 1 thread", "software", 1))

    best = {}
    for trial in range(args.trials):
        for label, api, threads in runs:
            r = run(args.guitest, api, args.frames, args.size, threads)
            if not r:
                continue
            cpu = r["update"] + r["render"]
            sys.stderr.write("trial %d %-20s cpu %7.3f ms, frame %7.3f ms\n" % (trial + 1, label, cpu, r["frame"]))
            if label not in best or cpu < best[label]["update"] + best[label]["render"]:
                best[label] = r

    if not best:
        sys.exit(1)
    pixels = next(iter(best.values()))["pixels"]
    print("Median milliseconds per frame at %s pixels, vsync off, best of %d runs of %d frames.\n"
          % (pixels, args.trials, args.frames))
    print("| Renderer | GUI update (CPU) | Device draw (CPU) | Submit and present (CPU) | GPU | Frame interval |")
    print("| --- | ---: | ---: | ---: | ---: | ---: |")
    for label, _, _ in runs:
        if label in best:
            r = best[label]
            gpu = "%.2f" % r["gpu"] if r["gpu"] >= 0 else "-"
            print("| %s | %.2f | %.2f | %.2f | %s | %.2f |" % (
                label, r["update"], r["render"], r["end"], gpu, r["frame"]))


if __name__ == "__main__":
    main()
