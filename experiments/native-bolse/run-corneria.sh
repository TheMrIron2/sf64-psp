#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
root=build/experiments/native-bolse
host=build/experiments/reunion/hostfs
app=$host/corneria-world
out=$root/captures/${1:?}
fixture=${NATIVE_CAPTURE_BUILD:-$root/manual}
shift
mkdir "$out"
mkdir -p "$app"
cp "$fixture/starfox64.psp.prx" "$fixture/EBOOT.PBP" "$app/"
cp build/psp/unified/kcall.prx "$app/"
printf '%s\n' version=2 graphics_backend=gu graphics_quality=fast ge_lighting=powered \
    ge_side_clip=off ge_persistent_vertices=on > "$app/sf64-settings.cfg"
sha256sum "$app/starfox64.psp.prx" > "$out/sha256.txt"
for mode in "$@"; do
    files=(corneria-run.csv corneria-done.txt)
    limit=135
    if [[ $mode == [apqrstwxyz] ]]; then
        files=(aquas-presentations.csv aquas-wakes.csv aquas-done.txt)
        limit=280
    fi
    if [[ $mode == a ]]; then
        files=(aquas-draw.csv aquas-multiply.csv "${files[@]}")
    fi
    done_file=${files[-1]}
    mkdir "$out/$mode"
    timeout 3 pspsh -e modlist > "$out/$mode/modules.log" 2>&1 || true
    if rg -q 'Name: Star Fox 64' "$out/$mode/modules.log"; then
        timeout 4 pspsh -e reset > "$out/$mode/reset.log" 2>&1 || true
        sleep 2
    fi
    for i in {1..8}; do
        timeout 3 pspsh -e modlist > "$out/$mode/modules.log" 2>&1 || true
        if rg -q 'Name: USBHostFS' "$out/$mode/modules.log" &&
           ! rg -q 'Name: Star Fox 64' "$out/$mode/modules.log"; then break; fi
        sleep 1
    done
    rg -q 'Name: USBHostFS' "$out/$mode/modules.log"
    ! rg -q 'Name: Star Fox 64' "$out/$mode/modules.log"
    printf '%s\n' "$mode" > "$host/corneria-mode.txt"
    shopt -s nullglob
    for f in "${files[@]/#/$host/}" "$host"/{corneria-compat.csv,corneria-view-*.rgb565}; do
        [[ ! -f "$f" ]] || mv "$f" "$out/$mode/prior-${f##*/}"
    done
    timeout 15 pspsh -e './corneria-world/starfox64.psp.prx' > "$out/$mode/launch.log" 2>&1
    rg 'Load/Start' "$out/$mode/launch.log"
    for ((i=0; i<limit; i++)); do
        if [[ -s "$host/$done_file" ]]; then break; fi
        sleep 1
    done
    if [[ ! -s "$host/$done_file" ]]; then
        timeout 6 pspsh -e "scrshot host0:/corneria-world/stalled-$mode.bmp" > "$out/$mode/screenshot.log" 2>&1 || true
        exit 1
    fi
    mv "${files[@]/#/$host/}" "$host"/corneria-view-*.rgb565 "$out/$mode/"
    if [[ -s "$host/corneria-compat.csv" ]]; then mv "$host/corneria-compat.csv" "$out/$mode/"; fi
    if [[ $mode == a ]]; then
        wc -l "$out/$mode/aquas-draw.csv" "$out/$mode/aquas-presentations.csv"
    else
        wc -l "$out/$mode/${files[0]}"
    fi
done
