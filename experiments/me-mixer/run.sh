#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."

out=build/experiments/me-mixer
export PSPLINK_HOSTFS=$out/hostfs
export PACE_BUILD=${MIXER_BUILD:-$out/diagnostic}
export PSPSH=experiments/me-mixer/pspsh.sh
label=${1:?Specify a fresh capture label}
shift
runs=()
for arm in "$@"; do
    flags=16809984
    case "$arm" in
        ddr) ;;
        local) ((flags += 1 << 27)) ;;
        audit-ddr) ((flags += 1 << 28)) ;;
        audit-local) ((flags += (1 << 27) | (1 << 28))) ;;
        aspect-local) ((flags += (1 << 27) | 4)) ;;
        transitions-ddr) ((flags += 1 << 29)) ;;
        transitions-local) ((flags += (1 << 27) | (1 << 29))) ;;
        *) printf 'Unknown mixer arm %s\n' "$arm" >&2; exit 2 ;;
    esac
    runs+=("B$flags")
done
[[ ! -e build/experiments/frame-pacing/captures/$label ]]
exec bash experiments/frame-pacing/run.sh "$label" "${runs[@]}"
