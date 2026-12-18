#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."

out=build/experiments/me-resident
export PSPLINK_HOSTFS=$out/hostfs
export PACE_BUILD=${MIXER_BUILD:-$out/timing}
export PSPSH=experiments/me-mixer/pspsh.sh
label=${1:?Specify a fresh capture label}
shift
(( $# > 0 ))
campaign=build/experiments/frame-pacing/captures/$label
[[ ! -e $campaign ]]
sidecar=$PSPLINK_HOSTFS/mixer-resident.done

for arm in "$@"; do
    flags=16809984
    expected=0
    rejected=0
    case "$arm" in
        ddr) ;;
        copy) ((flags += 1 << 27)) ;;
        resident) ((flags += 1 << 30)); expected=1 ;;
        aspect-resident) ((flags += (1 << 30) | 4)); expected=1 ;;
        transitions-resident) ((flags += (1 << 30) | (1 << 29))); expected=2 ;;
        audit-resident) ((flags += (1 << 30) | (1 << 28) | (1 << 29))); expected=2 ;;
        fault-resident) ((flags += (1 << 30) | (1 << 26))); expected=1; rejected=1 ;;
        *) printf 'Unknown residency arm %s\n' "$arm" >&2; exit 2 ;;
    esac
    if [[ -f $sidecar ]]; then mv "$sidecar" "$out/prior-$label-B$flags.done"; fi
    bash experiments/frame-pacing/run.sh "$label" "B$flags"
    for attempt in {1..20}; do
        if [[ -s $sidecar ]] && rg -q '^complete=1$' "$sidecar"; then break; fi
        sleep 1
    done
    arm_result=$campaign/B$flags
    [[ -s $sidecar ]]
    mv "$sidecar" "$arm_result/mixer-resident.done"
    cat "$arm_result/mixer-resident.done"
    for field in imports requests acks; do
        rg -q "^$field=$expected$" "$arm_result/mixer-resident.done"
    done
    rg -q "^exports=$((expected-rejected))$" "$arm_result/mixer-resident.done"
    rg -q "^stale=$rejected$" "$arm_result/mixer-resident.done"
    rg -q "^mode=$((1+rejected))$" "$arm_result/mixer-resident.done"
    rg -q "^error=$((-3*rejected))$" "$arm_result/mixer-resident.done"
done
