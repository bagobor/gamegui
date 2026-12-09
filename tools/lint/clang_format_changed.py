#!/usr/bin/env python3
"""Format the C and C++ lines a change touches with .clang-format.

Only changed lines are formatted, so older code meets the style as it is
edited; a line whose only change is trailing whitespace does not count.

  clang_format_changed.py --staged             format the staged lines in place (the pre-commit hook)
  clang_format_changed.py --base origin/master format everything since that commit in place
  clang_format_changed.py --base REF --check   print what would change and fail if anything would (CI)

Formatting in place leaves the result in the working tree to look over and
stage. Standard library only.
"""

import argparse
import difflib
import os
import shutil
import subprocess
import sys

from changed import add_mode_arguments, changed_lines, git


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    add_mode_arguments(parser)
    parser.add_argument("--check", action="store_true", help="change nothing; print the differences and fail if there are any")
    parser.add_argument("--clang-format", default=os.environ.get("CLANG_FORMAT", "clang-format"), help="the clang-format to run")
    args = parser.parse_args()

    os.chdir(git("rev-parse", "--show-toplevel").strip())
    lines = changed_lines(args)
    if not lines:
        return 0
    tool = shutil.which(args.clang_format)
    if not tool:
        print(f"clang-format: {args.clang_format} not found (pip install clang-format, or set CLANG_FORMAT)", file=sys.stderr)
        return 2

    differs = []
    for path, ranges in sorted(lines.items()):
        with open(path, encoding="utf-8", newline="") as f:
            before = f.read()
        cmd = [tool, "--style=file", "--assume-filename=" + path] + [f"--lines={a}:{b}" for a, b in ranges]
        proc = subprocess.run(cmd, input=before, capture_output=True, text=True, encoding="utf-8")
        if proc.returncode != 0:
            print(f"clang-format: {path}: {proc.stderr.strip()}", file=sys.stderr)
            return 2
        after = proc.stdout
        if after == before:
            continue
        differs.append(path)
        if args.check:
            sys.stdout.writelines(difflib.unified_diff(before.splitlines(True), after.splitlines(True), "a/" + path, "b/" + path))
        else:
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(after)
            print(f"clang-format: formatted the changed lines of {path}")

    if differs:
        if args.check:
            print(f"clang-format: {len(differs)} files have changed lines that differ from .clang-format;"
                  " run tools/lint/clang_format_changed.py --base <base> to format them", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
