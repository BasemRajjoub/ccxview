#!/bin/sh
# Run the interface script (src/ui_test.c): clicks through the real program and
# checks that every panel, list and window still answers. The cases run side by side
# in several programs, each on a display of its own (Xvfb), in build/ui-test/N/.
# Prints only the failures and the count; everything: build/ui-test/log.txt.
#   scripts/ui-test.sh [binary] [model.frd]
#   UI_TEST_ONLY="issue 54|import STL" scripts/ui-test.sh   only the cases whose name holds a part
#   UI_TEST_JOBS=1         one after the other (default 8, at most half the cores)
#   UI_TEST_DISPLAY=:77    on this display, all of them
#   UI_TEST_RENDER=1       with the render view's shadows and ambient occlusion (slow without a graphics card)
#   UI_TEST_VERBOSE=1      the passed cases too
root=$(pwd)
abs() { case $1 in /*) echo "$1" ;; *) echo "$root/$1" ;; esac; }
bin=$(abs "${1:-build/ccxview}")
frd=$(abs "${2:-samples/showcase/showcase.frd}")
out=build/ui-test
cores=$( (nproc || sysctl -n hw.ncpu) 2>/dev/null | head -1)
jobs=${UI_TEST_JOBS:-8}
[ -z "$UI_TEST_JOBS" ] && [ "$jobs" -gt $((${cores:-2} / 2)) ] && jobs=$((${cores:-2} / 2))
[ -n "$UI_TEST_ONLY" ] && jobs=1        # a few cases: they may build on each other
[ "$jobs" -lt 1 ] && jobs=1
export LP_NUM_THREADS="${LP_NUM_THREADS:-$(((${cores:-2} + jobs - 1) / jobs))}"     # Mesa's software renderer

if [ -z "$UI_TEST_DISPLAY" ] && ! command -v Xvfb >/dev/null 2>&1; then
    [ -n "$DISPLAY" ] || { echo "ui-test: no display and no Xvfb" >&2; exit 1; }
    UI_TEST_DISPLAY=$DISPLAY
fi

# one run of consecutive cases, in a directory of its own: the script writes to build/ui-test/ below it
shard() {
    d=$root/$out/$1
    rm -rf "$d"; mkdir -p "$d/$out/model"
    ln -s "$root/samples" "$d/samples"
    cp "${frd%.*}".* "$d/$out/model/"
    rm -f "$d/$out/model/"*.ccxview             # a view saved by hand would change what the cases see
    cd "$d" || exit 1
    xpid=
    if [ -n "$UI_TEST_DISPLAY" ]; then export DISPLAY="$UI_TEST_DISPLAY"
    else                                    # the X server picks a free number and writes it once it answers
        Xvfb -displayfd 3 -screen 0 1600x1000x24 3>display >/dev/null 2>&1 &
        xpid=$!
        for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do [ -s display ] && break; sleep 0.2; done
        DISPLAY=:$(cat display); export DISPLAY
    fi
    UI_TEST_SHARD=$1/$jobs "$bin" "$out/model/$(basename "$frd")" --ui-test "$out" --size 1400x900 >log.txt 2>&1
    echo $? >status
    [ -n "$xpid" ] && kill "$xpid"
}

mkdir -p "$out"
k=1
while [ "$k" -le "$jobs" ]; do (shard "$k") & k=$((k + 1)); done
wait

: >"$out/log.txt"
bad=0 cases=0 failed=0 k=1
while [ "$k" -le "$jobs" ]; do
    d=$out/$k
    sed "s|screenshot: |screenshot: $d/|" "$d/log.txt" >>"$out/log.txt"
    n=$(sed -n 's/^ui-test: \([0-9]*\) cases, \([0-9]*\) failed$/\1 \2/p' "$d/log.txt")
    if [ -z "$n" ]; then echo "ui-test: run $k ended early, see $d/log.txt"; tail -5 "$d/log.txt"; bad=1
    else cases=$((cases + ${n% *})); failed=$((failed + ${n#* })); fi
    [ "$(cat "$d/status" 2>/dev/null)" = 0 ] || bad=1
    k=$((k + 1))
done
if [ -n "$UI_TEST_VERBOSE" ]; then cat "$out/log.txt"; else grep -A2 '^FAIL' "$out/log.txt"; fi
echo "ui-test: $cases cases, $failed failed"
[ "$bad" = 0 ] && [ "$failed" = 0 ]
