#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
python3 experiments/native-bolse/assets.py --corneria
python3 experiments/native-bolse/ground-assets.py
NATIVE_BOLSE_MANUAL=1 python3 experiments/native-bolse/prepare.py
make -f Makefile -f experiments/native-bolse/native.mk -j12 MANUAL=1 PSP_GFX_BACKEND=gu BUILD_DIR=build/experiments/native-bolse/manual psp
