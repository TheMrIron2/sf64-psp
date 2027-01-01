#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
features=()
assets=(--corneria --residency --inventory build/experiments/native-bolse/inventory.json
    --selection experiments/native-bolse/corneria-selection.json
    --selection experiments/native-bolse/meteo-selection.json
    --selection experiments/native-bolse/sector-z-selection.json
    --selection experiments/native-bolse/campaign-selection.json)
if [[ ${NATIVE_FRAME_PACING:-0} == 1 ]]; then
    features+=(PACING=1)
    if [[ ${NATIVE_GE_WIDE:-0} == 1 ]]; then
        features+=(GE_WIDE=1)
    elif [[ ${NATIVE_GE_TRIAL:-0} == 1 ]]; then
        features+=(GE_TRIAL=1)
    fi
elif [[ ${NATIVE_CORNERIA_CAPTURE:-0} == 1 ]]; then
    features+=(CAPTURE=1)
    if [[ ${NATIVE_AQUAS_DRAW_PROFILE:-0} == 1 ]]; then
        features+=(DRAW_PROFILE=1)
    fi
elif [[ ${NATIVE_GE_PREVIEW:-0} == 1 ]]; then
    features+=(GE_TRIAL=1 GE_PREVIEW=1)
fi
if [[ ${NATIVE_WORLD_CENSUS:-0} == 1 ]]; then
    features+=(CENSUS=1)
fi
python3 experiments/native-bolse/ground-assets.py
python3 experiments/native-bolse/radio-atlas.py build/experiments/native-bolse/gen/radio-atlas.bin
python3 experiments/native-bolse/assets.py "${assets[@]}" "$@"
NATIVE_BOLSE_MANUAL=1 python3 experiments/native-bolse/prepare.py
gen=build/experiments/native-bolse/manual-gen
manual=${NATIVE_MANUAL_BUILD_DIR:-build/experiments/native-bolse/manual}
make -f Makefile -f experiments/native-bolse/native.mk -j12 MANUAL=1 "${features[@]}" PSP_GFX_BACKEND="${PSP_GFX_BACKEND:-gu}" \
    PSP_EBOOT_PSAR="$gen/native-world.pak" BUILD_DIR="$manual" psp
cp "$gen/native-package-report.json" "$manual/"
python3 experiments/native-bolse/residency.py "$manual/native-package-report.json" "$manual/EBOOT.PBP" \
    "$gen/native-world.pak" "$manual/starfox64.psp.elf"
if [[ ${NATIVE_WORLD_CENSUS:-0} == 1 ]]; then
    cp build/experiments/native-bolse/inventory.json "$manual/native-census-inventory.json"
    psp-nm -S -n --defined-only "$manual/starfox64.psp.elf" \
        > "$manual/native-census-symbols.nm"
fi
