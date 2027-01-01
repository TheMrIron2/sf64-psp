#!/usr/bin/env bash
# LABEL BUILD ARMS...  run each arm on the PSP and sum up its ticks, T sets the timeout for one arm
set -uo pipefail
cd "$(git rev-parse --show-toplevel)"
label=$1 build=$2
shift 2
for arm in "$@"; do
    [[ $arm == N* ]] || { echo "arm $arm must start with N"; exit 1; }
done
PACE_BUILD=build/experiments/locked-60/$build PACE_TIMEOUT=${T:-45} \
    bash experiments/locked-60/run.sh "$label" "$@" 2>&1 | grep -v "usbipd: info" | sed 's/.*captures\///' | cut -c1-90
python3 experiments/locked-60/tools/ticks.py build/experiments/frame-pacing/captures/"$label"/*/scan.bin
