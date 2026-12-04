#!/bin/zsh
# Times gamegui, LVGL and CEGUI on the same scene, 3 interleaved trials, and prints raw result lines
# for results.py. docs/performance.md describes every run.
#
#   tools/compare/compare.sh > build/compare/raw.txt
#
# GUITEST  gamegui's guitest (default build/rel/guitest)
# OUT      where build_lvgl.sh and build_cegui.sh put their programs (default build/compare)
# DATA     guitest's data folder (default bin/data); same_data.py cuts the same scene from it
# TRIALS   default 3
# Runs whatever of lvgl_bench_* and cegui_bench it finds in $OUT. Keep the machine idle while it runs,
# and the windows it opens in front: a covered window is throttled by the window system.
GUITEST=${GUITEST:-build/rel/guitest}
OUT=${OUT:-build/compare}
DATA=${DATA:-bin/data}
TRIALS=${TRIALS:-3}
SAME=$OUT/same-data
python3 ${0:h}/same_data.py $DATA $SAME >&2 || exit 1

# g label guitest data scheme threads api frames [VAR=value ...] [-- guitest flags ...]
g() {
  local label=$1 bin=$2 data=$3 sc=$4 t=$5 api=$6 n=$7; shift 7
  local envs=() flags=()
  while (( $# )); do [[ $1 == -- ]] && { shift; flags=("$@"); break; }; envs+=($1); shift; done
  local out=$(env GAMEGUI_SOFTWARE_THREADS=$t $envs $bin --renderer $api --data $data --scheme $sc --bench $n $flags 2>&1 | grep '^BENCH')
  echo "GG $label $sc t$t $out"
}
lv() { [[ -x $OUT/lvgl_bench_$2 ]] && echo "LV $1 $2 $($OUT/lvgl_bench_$2 --mode $1 --frames $3 | tr '\n' ' ')"; }
ce() { [[ -x $OUT/cegui_bench ]] && echo "CE $1 $2 $($OUT/cegui_bench --mode $2 --frames 300 ${@:3})"; }

uptime
for trial in $(seq $TRIALS); do
  echo "TRIAL $trial"
  for v in t1 t1_neon t8 t8_neon; do lv full $v 300; done
  for v in t1 t1_neon; do for m in slider idle; do lv $m $v 500; done; done
  for sc in default classic; do
    # Whole frames: the software device paints every pixel, as LVGL does after lv_obj_invalidate(screen).
    for t in 1 2 8; do g sw-full $GUITEST $SAME $sc $t software 150 GAMEGUI_SOFTWARE_KEEP=0; done
    for t in 1 8; do g sw-full-gallery $GUITEST $DATA $sc $t software 150 GAMEGUI_SOFTWARE_KEEP=0; done
    for t in 1 8; do g sw-slider $GUITEST $SAME $sc $t software 500 -- --moving-slider; done
    g sw-still $GUITEST $SAME $sc 1 software 500 -- --still
    for api in metal gl vulkan; do
      $GUITEST --help 2>&1 | grep -q "this build has:.*$api" || continue
      # Every window rebuilt (draw cache off), as CEGUI's --mode full regenerates every window.
      g gpu-rebuild-$api $GUITEST $SAME $sc 0 $api 500 GAMEGUI_DRAW_CACHE=0
      g gpu-slider-$api $GUITEST $SAME $sc 0 $api 500 -- --moving-slider
      g gpu-still-$api $GUITEST $SAME $sc 0 $api 500 -- --still
    done
  done
  for m in full static slider; do ce gl $m; ce --no-surfaces $m --no-surfaces; ce --null $m --null; done
done
uptime
