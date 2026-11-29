#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
capture=()
if [[ ${NATIVE_CORNERIA_CAPTURE:-0} == 1 ]]; then
    capture=(CAPTURE=1)
fi
python3 experiments/native-bolse/assets.py --corneria
python3 experiments/native-bolse/ground-assets.py
NATIVE_BOLSE_MANUAL=1 python3 experiments/native-bolse/prepare.py
make -f Makefile -f experiments/native-bolse/native.mk -j12 MANUAL=1 "${capture[@]}" PSP_GFX_BACKEND=gu \
    BUILD_DIR=build/experiments/native-bolse/manual psp
