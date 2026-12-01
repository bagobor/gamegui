#!/bin/sh
# Builds the web site into build/site: the library compiled to WebAssembly,
# the documentation and the playground. Needs the Emscripten SDK (emcmake on
# the PATH), CMake and Python 3. Arguments go to web/build.py.
#
#   web/build.sh
#   python3 -m http.server --directory build/site 8000
set -eu
cd "$(dirname "$0")/.."

if ! command -v emcmake >/dev/null; then
	echo "emcmake not found: install and activate the Emscripten SDK (https://emscripten.org)" >&2
	exit 1
fi

emcmake cmake -S . -B build/web -DCMAKE_BUILD_TYPE=Release
# Only the playground: the dependencies' own tools and tests are not needed.
cmake --build build/web --target playground --parallel

if [ ! -x build/site-venv/bin/python ]; then
	python3 -m venv build/site-venv
fi
build/site-venv/bin/python -m pip install --quiet --disable-pip-version-check -r web/requirements.txt
build/site-venv/bin/python web/build.py "$@"
