#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
export PYTHONDONTWRITEBYTECODE=1
export PSP_FPS_OVERLAY=0 NATIVE_FRAME_PACING=0 NATIVE_CORNERIA_CAPTURE=0 NATIVE_WORLD_CENSUS=0 NATIVE_BOLSE_MANUAL=1
gen=build/experiments/native-bolse/manual-gen
out=build/experiments/audio-resampling/quiet
test -s "$gen/native-world.pak"
python3 experiments/native-bolse/prepare.py
make -j12 -f Makefile -f experiments/native-bolse/native.mk MANUAL=1 PSP_GFX_BACKEND=unified \
    PSP_EBOOT_PSAR="$gen/native-world.pak" BUILD_DIR="$out" psp
cp "$gen/native-package-report.json" "$out/"
python3 experiments/native-bolse/residency.py "$out/native-package-report.json" \
    "$out/EBOOT.PBP" "$gen/native-world.pak" "$out/starfox64.psp.elf"
python3 experiments/audio-capacity/package.py --resampling
