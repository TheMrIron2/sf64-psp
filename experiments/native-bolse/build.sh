#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
python3 experiments/native-bolse/assets.py
python3 experiments/native-bolse/prepare.py
make -f Makefile -f experiments/native-bolse/native.mk -j12 BUILD_DIR=build/experiments/native-bolse/bench psp
python3 experiments/native-bolse/package.py
