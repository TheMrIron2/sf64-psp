#!/usr/bin/env bash
# Resume paired fixtures without replacing prior captures
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
export PSPLINK_HOSTFS=${PSPLINK_HOSTFS:-build/experiments/parallel/hostfs}
runner=build/experiments/native-fx/run.sh
captures=build/experiments/frame-pacing/captures
test -s "$runner"
test -d "$PSPLINK_HOSTFS"

capture_pair() {
    local build=$1 label=$2 first=$3 last=$4 arm folder
    shift 4
    local output=$captures/$label
    local prx=build/experiments/native-$build/starfox64.psp.prx
    test -s "$prx"
    if [[ -s "$output/sha256.txt" ]]; then
        local actual
        actual=$(sha256sum "$prx")
        grep -Fqx "${actual%% *}  starfox64.psp.prx" "$output/sha256.txt"
    fi
    for arm in "$@"; do
        folder=$output/$arm
        if [[ -s "$folder/frame-pacing.done" ]]; then
            test -s "$folder/frame-pacing.bin"
            grep -qx dropped=0 "$folder/frame-pacing.done"
            continue
        fi
        if [[ -e "$folder" ]]; then
            printf 'Incomplete capture in %s, use a fresh label\n' "$folder" >&2
            return 1
        fi
        PACE_BUILD="build/experiments/native-$build" PACE_FIRST="$first" PACE_LAST="$last" \
            bash "$runner" "$label" "$arm"
    done
}

capture_pair quiet fx-quiet-repeat 540 1100 K1090560000 K1091608576
capture_pair quiet fx-quiet-view 848 1100 K8429568 K9478144
capture_pair train fx-train 540 1100 K1090560000 K1091608576
capture_pair train fx-train-view 724 766 K9478144 K8429568 K8429588 K9478164
capture_pair chain fx-chain-time 3740 3891 A1090551808 A1091600384
capture_pair rings fx-rings 540 1100 K1091608576 K1090560000
capture_pair rings fx-rings-view 724 766 K8429568 K9478144 K9478164 K8429588
