#!/usr/bin/env bash
set -euo pipefail
export PYTHONDONTWRITEBYTECODE=1
cd build/experiments/audio-resampling/tree
test -e ../source-head.txt
sed '/^python3 experiments\/audio-assets\/probe.py/a python3 experiments/audio-resampling/probe.py' \
    experiments/audio-assets/build.sh > experiments/audio-assets/build-fir.sh
bash experiments/audio-assets/build-fir.sh final "${1:-fir}"
