# Contributing: formatting and static checks

gamegui's C and C++ code is checked by three tools: the compiler's warnings (every one fails the
build, see `gamegui_warnings()` in `CMakeLists.txt`), clang-format and clang-tidy. The last two
run as [pre-commit](https://pre-commit.com) hooks on your machine and as the `Lint` job in CI.

clang-format and clang-tidy look at the lines a change adds or edits, never the whole file. The
older code predates the rules, and reformatting all of it at once would bury its history; it
meets them as it is edited. A line whose only change is trailing whitespace does not count.

## Setting up

```bash
pip install pre-commit        # or: uv tool install pre-commit
pre-commit install
```

From then on every `git commit` runs the hooks on the staged files. The first run downloads
pinned clang-format and clang-tidy builds (Python wheels) into pre-commit's cache, so the
versions match CI's on every platform.

clang-tidy also needs the compile commands of a configured build. A configure is enough, with
precompiled headers off (clang-tidy cannot read the compiler's):

```bash
cmake -S . -B build/cmake-tidy -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON
cmake --build build/cmake-tidy --target png_genfiles
```

The second line generates `pnglibconf.h`, which the files that include libpng need. Without the
build folder the clang-tidy hook prints a note and passes; CI still runs it.

## The hooks

| Hook | What it does |
|---|---|
| `trailing-whitespace`, `end-of-file-fixer`, `mixed-line-ending` | Strip trailing spaces, end every text file with one newline, use LF line endings. They fix the file; stage the fix and commit again. |
| `check-merge-conflict`, `check-case-conflict`, `check-yaml`, `check-json`, `check-added-large-files` | Refuse conflict markers, file names that differ only in case, broken YAML or JSON, and new files over 1 MB. |
| `clang-format` | Formats the staged lines with `.clang-format`: tabs, braces on their own line, namespace contents indented, no line length limit. It leaves the result in the working tree; look it over, stage it and commit again. |
| `clang-tidy` | Runs the `.clang-tidy` checks on the staged lines and fails on any finding. |

`external/`, the generated `src/guiplatform/vulkan/gui_shaders_spv.h` and the font licence texts
are left alone.

To run the hooks without committing:

```bash
pre-commit run                 # the staged files
pre-commit run --all-files     # every file (clang-format and clang-tidy still see staged lines only)
```

To skip one hook for one commit, name it: `SKIP=clang-tidy git commit ...`. CI runs it anyway.

## The clang-tidy checks

`.clang-tidy` enables, as errors:

- `bugprone-*` and `clang-analyzer-*`: real bugs (use after move, dangling handles, self-assignment,
  suspicious memory calls, null dereferences the analyzer can prove). A few noisy ones are off;
  the file says which and why.
- `performance-*`: copies that could be references or moves, inefficient string and container use.
- Selected `modernize-*`: `nullptr`, `override`, `= default`, `= delete`, `make_unique` and
  `make_shared`, range-for loops, `emplace`.
- Selected `cppcoreguidelines-*`, `misc-*` and `readability-*`: slicing, polymorphic classes
  without a virtual destructor, `std::forward` on forwarding references, duplicate includes,
  misleading indentation and a few more.

To check more than the staged lines, call the script the hook runs:

```bash
python3 tools/lint/clang_tidy_changed.py --base origin/master     # everything your branch changes
python3 tools/lint/clang_tidy_changed.py --all src/guilib/src/window.cpp
python3 tools/lint/clang_tidy_changed.py --base origin/master --fix   # apply the fixes clang-tidy offers
```

It takes `-p <build folder>` (default `build/cmake-tidy`, then `build/cmake`), `-j <processes>` and
`--clang-tidy <binary>` (or the `CLANG_TIDY` environment variable). A changed header is checked
through one source file that includes it. Files the build does not compile on your platform (the
Metal renderer on Linux, say) are skipped with a note.

To silence a finding that is wrong, put `// NOLINT(check-name)` on the line, with a comment that
says why.

## clang-format by hand

The script the hook runs formats a branch's changed lines too:

```bash
python3 tools/lint/clang_format_changed.py --base origin/master           # format them in place
python3 tools/lint/clang_format_changed.py --base origin/master --check   # show the differences, as CI does
```

Wrap code whose layout carries meaning (a table, a matrix) in `// clang-format off` and
`// clang-format on`.
