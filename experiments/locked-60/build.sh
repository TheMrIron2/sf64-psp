#!/usr/bin/env bash
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
d=${1:-build/experiments/locked-60/trial}
mkdir -p "$d/sampler"
cp experiments/locked-60/sampler/* "$d/sampler/"
make -C "$d/sampler" > "$d/sampler.log" 2>&1
python3 experiments/locked-60/trial.py "$d"
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/locked-60/trial.mk -j12 \
    PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1 || { tail -30 "$d/build.log"; exit 1; }
grep -i stale "$d/build.log" || true
cp "$d/sampler/sampler.prx" "$d/"
sha256sum "$d/starfox64.psp.prx"
