#!/bin/sh
# Builds lvgl_bench in four variants into $OUT (default build/compare): lvgl_bench_t1 and _t8 (1 or 8
# draw units, i.e. threads) and the same with LVGL's NEON blending (_t1_neon, _t8_neon; arm64 only).
# Clones LVGL v9.6.0 into $OUT/lvgl unless LVGL points at a checkout.
#
#   tools/compare/build_lvgl.sh
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:-build/compare}
LV=${LVGL:-$OUT/lvgl}
CC=${CC:-cc}
mkdir -p "$OUT"
[ -d "$LV/src" ] || git clone --depth 1 --branch v9.6.0 https://github.com/lvgl/lvgl.git "$LV"
# Everything but the drivers, the GPU/vendor draw units and the libraries that need other packages.
find "$LV/src" -name '*.c' \
	| grep -v -E '/(drivers|libs/(ffmpeg|gstreamer|thorvg|nanovg|gltf|vg_lite_driver|FT800-FT813))/' \
	| grep -v -E '/draw/(nanovg|opengles|sdl|vg_lite|nxp|renesas|espressif|eve|dma2d|nema_gfx|gigadevice|sifli)/' \
	> "$OUT/lvgl_srcs.txt"
build() {
	name=$1; shift
	obj=$OUT/lvgl_obj_$name
	mkdir -p "$obj"
	export OBJ="$obj" CC FLAGS="-O3 -DNDEBUG -DLV_CONF_INCLUDE_SIMPLE -I$HERE -I$LV -w $*"
	xargs -P 8 -n 1 sh -c 'o="$OBJ/$(echo "$0" | tr / _).o"; [ -f "$o" ] || $CC $FLAGS -c "$0" -o "$o"' < "$OUT/lvgl_srcs.txt"
	$CC $FLAGS "$HERE/lvgl_bench.c" "$obj"/*.o -lpthread -lm -o "$OUT/lvgl_bench_$name"
	echo "built $OUT/lvgl_bench_$name"
}
build t1 -DLV_DRAW_SW_DRAW_UNIT_CNT=1
build t8 -DLV_DRAW_SW_DRAW_UNIT_CNT=8
build t1_neon -DLV_DRAW_SW_DRAW_UNIT_CNT=1 -DLV_USE_DRAW_SW_ASM=LV_DRAW_SW_ASM_NEON || echo "no NEON build (not arm64?)"
build t8_neon -DLV_DRAW_SW_DRAW_UNIT_CNT=8 -DLV_USE_DRAW_SW_ASM=LV_DRAW_SW_ASM_NEON || echo "no NEON build (not arm64?)"
