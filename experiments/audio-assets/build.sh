#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
export PSP_FPS_OVERLAY=0 NATIVE_FRAME_PACING=1 NATIVE_BOLSE_MANUAL=1
gen=build/experiments/native-bolse/manual-gen
out=build/experiments/audio-assets/${2:-${1:-trial}}
python3 experiments/native-bolse/prepare.py
AUDIO_TRIAL=production python3 experiments/audio-capacity/prepare.py
python3 experiments/vme-agu/integrated.py
python3 experiments/audio-assets/probe.py "${1:-trial}"
make -j12 -f Makefile -f experiments/native-bolse/native.mk -f experiments/audio-capacity/probe.mk -f experiments/audio-assets/probe.mk \
    MANUAL=1 PACING=1 PSP_GFX_BACKEND=gu PSP_EBOOT_PSAR="$gen/native-world.pak" BUILD_DIR="$out" psp
cp "$gen"/{native-package-report.json,main.c,fox_game.c,audio_thread.c,audio_pcm.c,audio_me.c,audio_mixer.c,audio_synthesis.c,renderer_bridge.c} "$out/"
python3 experiments/native-bolse/residency.py "$out/native-package-report.json" \
    "$out/EBOOT.PBP" "$gen/native-world.pak" "$out/starfox64.psp.elf"
