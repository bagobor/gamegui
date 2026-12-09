"""The lines a change adds or edits, for the lint scripts next to this one.

A line whose only change is trailing whitespace does not count, so a
whitespace clean-up does not pull old code under the format and tidy rules.
Standard library only.
"""

import re
import subprocess

SOURCE_EXTENSIONS = (".c", ".cc", ".cpp", ".cxx", ".m", ".mm")
HEADER_EXTENSIONS = (".h", ".hh", ".hpp", ".hxx", ".inl")
# Our own code; fetched and vendored code is not ours to fix.
OWN_FOLDERS = ("app/", "src/", "tests/", "tools/")
NOT_OURS = re.compile(r"(^|/)(external|_deps)/|gui_shaders_spv\.h$")


def git(*args):
    return subprocess.run(["git", *args], check=True, capture_output=True, text=True).stdout


def is_ours(path):
    """A C, C++ or Objective-C file of gamegui's own, by repo-relative path."""
    return path.startswith(OWN_FOLDERS) and not NOT_OURS.search(path) and path.endswith(SOURCE_EXTENSIONS + HEADER_EXTENSIONS)


def add_mode_arguments(parser):
    """--staged, --base REF: which change to look at."""
    which = parser.add_mutually_exclusive_group(required=True)
    which.add_argument("--staged", action="store_true", help="the staged changes (the pre-commit hook)")
    which.add_argument("--base", metavar="REF", help="the changes since REF, the working tree included (CI)")
    return which


def changed_lines(args):
    """{repo-relative path: [[first, last], ...]} for the lines the change adds."""
    diff_args = ["--cached"] if args.staged else [args.base]
    out = git("diff", "-U0", "--no-color", "--no-ext-diff", "--ignore-space-at-eol", "--diff-filter=AMRC", *diff_args)
    lines = {}
    path = None
    for line in out.splitlines():
        if line.startswith("+++ "):
            name = line[4:]
            path = name[2:] if name.startswith("b/") else None
        elif line.startswith("@@") and path:
            m = re.match(r"@@ -\S+ \+(\d+)(?:,(\d+))? @@", line)
            first, count = int(m.group(1)), int(m.group(2) or "1")
            if count:
                lines.setdefault(path, []).append([first, first + count - 1])
    return {p: r for p, r in lines.items() if is_ours(p)}
