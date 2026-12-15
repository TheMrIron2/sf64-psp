#!/usr/bin/env bash
set -euo pipefail
export PYTHONDONTWRITEBYTECODE=1 PSP_KCALL="$PWD/build/psp/audio-assets/kcall.prx"
cd build/experiments/audio-resampling/tree
test "$(cat ../source-head.txt)" = ecb0306450fdef94cb40670f49237d9f5f722307
bash experiments/audio-assets/run.sh "$@"
