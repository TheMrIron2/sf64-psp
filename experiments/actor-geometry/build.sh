#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."

build=${PACE_BUILD:-build/experiments/actor-geometry/unified}
trial=()
if [[ ${ACTOR_FIGHTER_TRIAL:-0} == 1 ]]; then trial+=(ACTOR_FIGHTER_TRIAL=1); fi
if [[ ${ACTOR_PERSISTENT_TRIAL:-0} == 1 ]]; then trial+=(ACTOR_PERSISTENT_TRIAL=1); fi
python3 experiments/actor-geometry/prepare.py "$build/actor-hooks"
make -f Makefile -f experiments/actor-geometry/actor.mk -j"$(nproc)" \
    PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$build" "${trial[@]}" psp
