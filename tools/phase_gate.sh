#!/bin/zsh
# Checks the working tree against a base commit: the control script draws the same pixels with every
# renderer, the draw cache's verify mode finds nothing, and tools/benchmark.py times both builds.
#
#   tools/phase_gate.sh origin/master
#   tools/phase_gate.sh origin/master --allow-diff "gl metal vulkan software"
#
# --allow-diff "<renderers>"  a change of pixels with these renderers does not fail the gate: for a
#                             commit that changes them on purpose. The gate prints the rectangle that
#                             holds the changed pixels (tools/png_diff.py); both images stay in $OUT.
# --no-bench                  skip the timings
#
# BUILD  the working tree's build folder (default build/styles)
# BASE   where the base commit is checked out and built (default build/cmake-gate-base)
# OUT    screenshots and logs (default $BUILD/gate)
# JOBS   parallel compile jobs (default 8)
#
# The timings are printed, not judged: read them on an idle machine, with the windows in front.
# Exit status 0 when the screenshots match (or may differ) and verify mode is clean.

if (( $# < 1 )); then
	print -u2 "usage: tools/phase_gate.sh <base-ref> [--allow-diff \"<renderers>\"] [--no-bench]"
	exit 2
fi
BASE_REF=$1; shift
ALLOW=()
BENCH=1
while (( $# )); do
	case $1 in
		--allow-diff) ALLOW=(${=2}); shift 2 ;;
		--no-bench) BENCH=0; shift ;;
		*) print -u2 "unknown option $1"; exit 2 ;;
	esac
done

ROOT=${0:A:h:h}
cd $ROOT || exit 2
BUILD=${BUILD:-build/styles}
BASE=${BASE:-build/cmake-gate-base}
OUT=${OUT:-$BUILD/gate}
JOBS=${JOBS:-8}
mkdir -p $OUT

# 1. the base commit, checked out beside the build and built like the working tree
want=$(git rev-parse --verify "$BASE_REF^{commit}") || exit 2
if [[ -e $BASE/.git ]]; then
	have=$(git -C $BASE rev-parse HEAD)
	[[ $have == $want ]] || git -C $BASE checkout -q --detach $want || exit 2
else
	git worktree add -q --detach $BASE $want || exit 2
fi
build() {	# source dir, build dir, log
	cmake -S $1 -B $2 -DCMAKE_BUILD_TYPE=Release > $3 2>&1 && cmake --build $2 -j$JOBS >> $3 2>&1
}
print "building the base ($BASE_REF = ${want[1,8]})"
build $BASE $BASE/build $OUT/build-base.log || { print -u2 "the base does not build: $OUT/build-base.log"; exit 2 }
print "building the working tree"
build . $BUILD $OUT/build-new.log || { print -u2 "the working tree does not build: $OUT/build-new.log"; exit 2 }
# absolute paths: the control script saves its own pictures where it runs, so it runs in $OUT
NEW=${BUILD:A}/guitest
OLD=${BASE:A}/build/guitest
NEWDATA=$ROOT/bin/data
OLDDATA=${BASE:A}/bin/data
OUT=${OUT:A}

# 2. the same pixels with every renderer the build has
failed=0
for r in gl metal vulkan software; do
	$NEW --help 2>&1 | grep -qw $r || { print "screenshots $r: not in this build"; continue }
	mkdir -p $OUT/shots-base $OUT/shots-new
	# a run that saves nothing must not leave the last run's picture to compare
	rm -f $OUT/base-$r.png $OUT/new-$r.png
	(cd $OUT/shots-base && $OLD --data $OLDDATA --renderer $r --script guitest/controls.script --screenshot $OUT/base-$r.png > $OUT/base-$r.log 2>&1)
	oldrc=$?
	(cd $OUT/shots-new && $NEW --data $NEWDATA --renderer $r --script guitest/controls.script --screenshot $OUT/new-$r.png > $OUT/new-$r.log 2>&1)
	newrc=$?
	if (( newrc )); then
		print "screenshots $r: FAIL, the control script exits with $newrc (base: $oldrc), see $OUT/new-$r.log"
		failed=1
	elif (( oldrc )); then
		print "screenshots $r: FAIL, the base's control script exits with $oldrc, see $OUT/base-$r.log"
		failed=1
	elif [[ ! -s $OUT/base-$r.png || ! -s $OUT/new-$r.png ]]; then
		# --allow-diff must not let a run through that saved no picture
		print "screenshots $r: FAIL, a run saved no screenshot, see $OUT/base-$r.log and $OUT/new-$r.log"
		failed=1
	elif cmp -s $OUT/base-$r.png $OUT/new-$r.png; then
		print "screenshots $r: identical"
	elif (( ${ALLOW[(Ie)$r]} )); then
		print "screenshots $r: differ (allowed), $(python3 tools/png_diff.py $OUT/base-$r.png $OUT/new-$r.png)"
	else
		print "screenshots $r: FAIL, $(python3 tools/png_diff.py $OUT/base-$r.png $OUT/new-$r.png)"
		failed=1
	fi
done

# 3. every window renders every frame and is compared with its cached quads
(cd $OUT/shots-new && GAMEGUI_DRAW_CACHE=verify $NEW --data $NEWDATA --renderer software --script guitest/controls.script > $OUT/verify.log 2>&1)
rc=$?
if grep -q "Draw cache:" $OUT/verify.log; then
	print "verify mode: FAIL, $(grep -c 'Draw cache:' $OUT/verify.log) windows drew differently, see $OUT/verify.log"
	failed=1
elif (( rc )); then
	print "verify mode: FAIL, the control script exits with $rc, see $OUT/verify.log"
	failed=1
else
	print "verify mode: clean"
fi

# 4. timings, base then working tree
if (( BENCH )); then
	for pair in "base $OLD" "new $NEW"; do
		print "\n## benchmark.py, ${pair%% *}"
		python3 tools/benchmark.py ${pair#* }
		print "\n## benchmark.py --static-frames 1000, ${pair%% *}"
		python3 tools/benchmark.py ${pair#* } --static-frames 1000
	done
fi

(( failed )) && { print "\ngate: FAILED"; exit 1 }
print "\ngate: passed"
