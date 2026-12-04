#!/usr/bin/env python3
"""Copies guitest's data folder without the two gallery parts lvgl_bench and cegui_bench do not rebuild.

The comparison's "same scene" is the guitest gallery minus the SkinFields strip and the Layouts window.

    tools/compare/same_data.py bin/data build/compare/same-data
"""
import re
import shutil
import sys

CUT = ("SkinFields", "Layouts")


def main():
    src, dst = sys.argv[1], sys.argv[2]
    shutil.rmtree(dst, ignore_errors=True)
    shutil.copytree(src, dst)
    path = dst + "/guitest/test.xml"
    # The file mixes encodings in comments, so work on bytes.
    lines = open(path, "rb").read().split(b"\n")
    out, i = [], 0
    cut = 0
    while i < len(lines):
        m = re.match(rb'(\s*)<(\w+) name="(\w+)"', lines[i])
        if m and m.group(3).decode() in CUT:
            indent, tag = m.group(1), m.group(2)
            end = i + 1
            while not lines[end].startswith(indent + b"</" + tag + b">"):
                end += 1
            i = end + 1
            cut += 1
            continue
        out.append(lines[i])
        i += 1
    if cut != len(CUT):
        sys.exit("expected to cut %d windows from %s, cut %d" % (len(CUT), path, cut))
    open(path, "wb").write(b"\n".join(out))
    print("wrote %s without %s" % (dst, ", ".join(CUT)))


if __name__ == "__main__":
    main()
