#!/usr/bin/env bash
# Each feature in a real VS Code twice, the model read whole and served; the pictures and
# exports must be the same.   DISPLAY=:77 scripts/vscode-parity.sh CCXVIEW WORKDIR [case...]
set -u
cd "$(dirname "$0")/.."
exe="$(realpath "$1")"; work="$(realpath -m "$2")"; shift 2
rm -rf "$work"; mkdir -p "$work/model/other"
./build/gen_frd 20000 "$work/model/m.frd" --binary --steps 10 >/dev/null
./build/gen_frd 20000 "$work/model/other/c.frd" --binary --steps 8 >/dev/null
declare -A cases=(
    [step]="--step 7 --field STRESS"       [history]="--history 500 --field STRESS"
    [integrals]="--integrate volume:all --field STRESS"
    [compare]="--compare other/c.frd --step 5" [calc]="--step 4 --calc Mises*2"
    [csv]="--export csv --step 6"          [vtk]="--export vtk --step 6"
    [pvd]="--export pvd"                   [gif]="--export gifsteps"
    [report]="--report r.md"
)
names=("$@"); [ $# -gt 0 ] || names=(step history integrals compare calc csv vtk pvd gif report)
fail=0
for c in "${names[@]}"; do
    for mode in whole served; do
        out="$work/$c-$mode"; mkdir -p "$out"
        mb=100000; [ $mode = served ] && mb=0.001
        mkdir -p "$work/run"
        rm -rf "$work/model/m_paraview" "$work/model/m_paraview.pvd"
        t0=$(date +%s.%N)
        CCXVIEW_SAVE_DIR="$out" timeout 300 node scripts/vscode-e2e.mjs "$work/run/$c-$mode" "$work/model/m.frd" --wait 8 \
            --settings "{\"ccxview.executable\":\"$exe\",\"ccxview.maxTabFileMB\":$mb}" --shot "$out/shot.png" \
            -- ${cases[$c]} > "$out.log" 2>&1 || echo "$c $mode: did not load"
        [ -d "$work/model/m_paraview" ] && mv "$work/model/m_paraview" "$work/model/m_paraview.pvd" "$out/"
    done
    if scripts/same-output.py "$work/$c-whole" "$work/$c-served" > "$work/$c.diff" 2>&1; then
        echo "$c: same ($(cd "$work/$c-served" && find . -type f | wc -l) files)"
    else
        echo "$c: DIFFERENT"; head -6 "$work/$c.diff"; fail=1
    fi
done
exit $fail
