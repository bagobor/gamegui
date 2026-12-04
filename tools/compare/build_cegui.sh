#!/bin/sh
# Builds cegui_bench into $OUT (default build/compare) against an installed CEGUI 0.8.7.
#
#   CEGUI_PREFIX=<install prefix> CEGUI_SRC=<CEGUI source tree, for datafiles/> GLM=<glm include dir> \
#       tools/compare/build_cegui.sh
#
# CEGUI_PREFIX needs CEGUIBase-0, the OpenGL 3 and Null renderers and GLEW; glfw comes from the system
# (Homebrew on macOS). docs/performance.md says how CEGUI 0.8.7 was built for the published numbers.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:-build/compare}
: "${CEGUI_PREFIX:?set CEGUI_PREFIX}" "${CEGUI_SRC:?set CEGUI_SRC}" "${GLM:?set GLM}"
CXX=${CXX:-c++}
BREW=$(brew --prefix 2>/dev/null || echo /usr/local)
case "$(uname)" in
	Darwin) GL="-framework OpenGL" ;;
	*) GL="-lGL" ;;
esac
mkdir -p "$OUT"
$CXX -std=c++17 -O2 -w "$HERE/cegui_bench.cpp" -o "$OUT/cegui_bench" \
	-DCEGUI_BENCH_DATA="\"$CEGUI_SRC/datafiles\"" \
	-I"$CEGUI_PREFIX/include/cegui-0" -I"$CEGUI_PREFIX/include" -I"$GLM" -I"$BREW/include" \
	-L"$CEGUI_PREFIX/lib" -lCEGUIBase-0 -lCEGUIOpenGLRenderer-0 -lCEGUINullRenderer-0 -lGLEW \
	-Wl,-rpath,"$CEGUI_PREFIX/lib" -L"$BREW/lib" -lglfw $GL
# CEGUI's macOS dylibs name @executable_path/../Frameworks.
[ "$(uname)" = Darwin ] && ln -sfn "$CEGUI_PREFIX/lib" "$OUT/../Frameworks"
echo "built $OUT/cegui_bench"
