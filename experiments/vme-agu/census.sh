#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
export PSP_FPS_OVERLAY=0 NATIVE_FRAME_PACING=1 NATIVE_BOLSE_MANUAL=1
gen=build/experiments/native-bolse/manual-gen
out=build/experiments/vme-agu/census
if [[ ${1:-} == qualify || ${1:-} == stress || ${1:-} == integrated || ${1:-} == lifecycle || ${1:-} == fir || ${1:-} == wet || ${1:-} == residual ]]; then out=build/experiments/vme-agu/$1; fi
python3 experiments/native-bolse/prepare.py
AUDIO_TRIAL=production python3 experiments/audio-capacity/prepare.py
python3 "experiments/vme-agu/${1:-census}.py"
make -j12 -f Makefile -f experiments/native-bolse/native.mk -f experiments/audio-capacity/probe.mk \
    MANUAL=1 PACING=1 PSP_GFX_BACKEND=gu PSP_EBOOT_PSAR="$gen/native-world.pak" BUILD_DIR="$out" psp
cp "$gen/native-package-report.json" "$out/"
python3 experiments/native-bolse/residency.py "$gen/native-package-report.json" \
    "$out/EBOOT.PBP" "$gen/native-world.pak" "$out/starfox64.psp.elf"
