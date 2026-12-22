#!/usr/bin/env python3
"""Run clang-tidy on the C and C++ lines a change touches.

The checks live in .clang-tidy at the repository root. Only changed lines
are held to them, so older code meets them as it is edited:

  clang_tidy_changed.py --staged          the staged changes (the pre-commit hook)
  clang_tidy_changed.py --base origin/master
                                          everything since that commit (CI)
  clang_tidy_changed.py --all FILE...     every line of the files named

clang-tidy needs the compile commands of a configured build, without
precompiled headers (clang-tidy cannot read the compiler's):

  cmake -S . -B build/cmake-tidy -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON

Configuring is enough; nothing needs to be built.

A changed header is checked through one source file that includes it. A file
the build does not compile on this platform (the Metal renderer on Linux,
say) is skipped with a note. Lines whose only change is trailing whitespace
are not checked. Standard library only.
"""

import argparse
import concurrent.futures
import json
import os
import re
import shutil
import subprocess
import sys

from changed import HEADER_EXTENSIONS, add_mode_arguments, changed_lines, git, is_ours

def find_build_dir(asked):
    candidates = [asked] if asked else [os.environ.get("GAMEGUI_BUILD_DIR", ""), "build/cmake-tidy", "build/cmake"]
    for d in candidates:
        if d and os.path.isfile(os.path.join(d, "compile_commands.json")):
            return d
    return None


def load_sources(build_dir, root):
    """Compiled sources and CMake's standalone header-check translation units."""
    with open(os.path.join(build_dir, "compile_commands.json"), encoding="utf-8") as f:
        entries = json.load(f)
    sources = set()
    header_checks = {}
    for e in entries:
        path = os.path.normpath(os.path.join(e.get("directory", ""), e["file"]))
        # tests/CMakeLists.txt mirrors src/ under tests/header_check/. The
        # build directory can be outside the repository.
        _, marker, stub = path.replace(os.sep, "/").rpartition("/tests/header_check/")
        if marker and stub.endswith(".cpp"):
            header_checks["src/" + stub[:-4] + ".h"] = path
            continue
        rel = os.path.relpath(path, root)
        if not rel.startswith(".."):
            sources.add(rel.replace(os.sep, "/"))
    return sources, header_checks


def includer_of(header, sources, root):
    """One compiled source that includes header, the one with the same stem first."""
    name = os.path.basename(header)
    stem = os.path.splitext(header)[0]
    pattern = re.compile(r'^\s*#\s*(?:include|import)\s*[<"](?:[^">]*/)?' + re.escape(name) + r'[">]', re.M)
    ordered = sorted(sources, key=lambda s: (os.path.splitext(s)[0] != stem, os.path.dirname(s) != os.path.dirname(header), s))
    for src in ordered:
        if not is_ours(src):
            continue
        try:
            with open(os.path.join(root, src), encoding="utf-8", errors="replace") as f:
                if pattern.search(f.read()):
                    return src
        except OSError:
            continue
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    which = add_mode_arguments(parser)
    which.add_argument("--all", action="store_true", help="every line of the files named")
    parser.add_argument("files", nargs="*", help="with --all: the files; otherwise: limit the check to these")
    parser.add_argument("-p", dest="build_dir", help="build folder with compile_commands.json (default: build/cmake)")
    parser.add_argument("-j", dest="jobs", type=int, default=os.cpu_count() or 4, help="clang-tidy processes at once")
    parser.add_argument("--clang-tidy", default=os.environ.get("CLANG_TIDY", "clang-tidy"), help="the clang-tidy to run")
    parser.add_argument("--skip-without-build", action="store_true",
                        help="succeed with a note when there are no compile commands (for the pre-commit hook)")
    parser.add_argument("--fix", action="store_true", help="apply the fixes clang-tidy offers")
    args = parser.parse_args()

    root = git("rev-parse", "--show-toplevel").strip()
    os.chdir(root)

    if args.all:
        if not args.files:
            parser.error("--all needs the files to check")
        lines = {f.replace(os.sep, "/"): None for f in args.files if is_ours(f.replace(os.sep, "/"))}
    else:
        lines = changed_lines(args)
        if args.files:
            wanted = {f.replace(os.sep, "/") for f in args.files}
            lines = {p: r for p, r in lines.items() if p in wanted}
    if not lines:
        return 0

    build_dir = find_build_dir(args.build_dir)
    if not build_dir:
        msg = ("clang-tidy: no compile_commands.json; configure with: cmake -S . -B build/cmake-tidy"
               " -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON")
        if args.skip_without_build:
            print(msg + " (skipped)")
            return 0
        print(msg, file=sys.stderr)
        return 2
    tidy = shutil.which(args.clang_tidy)
    if not tidy:
        print(f"clang-tidy: {args.clang_tidy} not found (pip install clang-tidy, or set CLANG_TIDY)", file=sys.stderr)
        return 2

    with open(os.path.join(build_dir, "compile_commands.json"), encoding="utf-8") as f:
        if "cmake_pch" in f.read():
            print(f"clang-tidy: {build_dir} uses precompiled headers; reconfigure it with -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON",
                  file=sys.stderr)
            return 2
    extra = []
    if sys.platform == "darwin":
        # A clang-tidy that is not Apple's does not know where the SDK is.
        sdk = subprocess.run(["xcrun", "--show-sdk-path"], capture_output=True, text=True).stdout.strip()
        if sdk:
            extra = ["--extra-arg-before=-isysroot" + sdk]

    sources, header_checks = load_sources(build_dir, root)
    units = {}  # source to compile -> the changed files it checks
    for path in sorted(lines):
        unit = path if path in sources else None
        if not unit and path.endswith(HEADER_EXTENSIONS):
            unit = includer_of(path, sources, root) or header_checks.get(path)
        if unit:
            units.setdefault(unit, []).append(path)
        else:
            print(f"clang-tidy: {path}: not compiled in {build_dir} on this platform, skipped")

    def run(unit):
        cmd = [tidy, "-p", build_dir, "--quiet", *extra]
        if unit not in sources:
            cmd.append("--config-file=" + os.path.join(root, ".clang-tidy"))
        if args.fix:
            cmd.append("--fix")
        checked = units[unit]
        if all(lines[p] is not None for p in checked):
            # Only the changed lines of the files this unit checks; a file
            # missing from the filter reports nothing.
            cmd.append("--line-filter=" + json.dumps([{"name": p, "lines": lines[p]} for p in checked]))
        elif unit not in checked:
            cmd.append("--line-filter=" + json.dumps([{"name": p} for p in checked]))
        cmd.append(unit)
        proc = subprocess.run(cmd, capture_output=True, text=True)
        # "N warnings generated" and the like are noise; keep the findings.
        out = "\n".join(l for l in (proc.stdout + proc.stderr).splitlines()
                        if l.strip() and not re.match(r"^\d+ (warning|error)s? (generated|treated as errors)|^Suppressed \d+ warnings|^Use -header-filter|^Error while processing", l))
        return unit, proc.returncode, out

    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        for unit, code, out in pool.map(run, sorted(units)):
            if out:
                print(out)
            if code != 0:
                failed += 1
                if not out:
                    print(f"clang-tidy: {unit}: failed with exit code {code}")
    if failed:
        print(f"clang-tidy: {failed} of {len(units)} files have findings on the changed lines", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
