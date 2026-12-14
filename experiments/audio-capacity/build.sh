#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
export PSP_FPS_OVERLAY=0 NATIVE_FRAME_PACING=1 NATIVE_BOLSE_MANUAL=1
export NATIVE_MANUAL_BUILD_DIR=build/experiments/audio-optimisation/diagnostic
gen=build/experiments/native-bolse/manual-gen
if [[ ! -f $gen/native-world.pak || ${1:-} == assets ]]; then
    bash experiments/native-bolse/build-manual.sh
fi
python3 experiments/native-bolse/prepare.py
python3 experiments/audio-capacity/prepare.py
make -j12 -f Makefile -f experiments/native-bolse/native.mk -f experiments/audio-capacity/probe.mk \
    MANUAL=1 PACING=1 PSP_GFX_BACKEND=gu PSP_EBOOT_PSAR="$gen/native-world.pak" \
    BUILD_DIR="$NATIVE_MANUAL_BUILD_DIR" psp
cp "$gen/native-package-report.json" "$NATIVE_MANUAL_BUILD_DIR/"
python3 experiments/native-bolse/residency.py "$gen/native-package-report.json" \
    "$NATIVE_MANUAL_BUILD_DIR/EBOOT.PBP" "$gen/native-world.pak" "$NATIVE_MANUAL_BUILD_DIR/starfox64.psp.elf"
