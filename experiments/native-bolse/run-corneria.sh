#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
root=build/experiments/native-bolse
host=build/experiments/reunion/hostfs
app=$host/corneria-world
out=$root/captures/${1:?}
shift
mkdir "$out"
mkdir -p "$app"
cp "$root/manual/starfox64.psp.prx" "$root/manual/EBOOT.PBP" "$app/"
cp build/psp/unified/kcall.prx "$app/"
printf '%s\n' version=2 graphics_backend=gu graphics_quality=fast ge_lighting=powered \
    ge_side_clip=off ge_persistent_vertices=on > "$app/sf64-settings.cfg"
sha256sum "$app/starfox64.psp.prx" > "$out/sha256.txt"
for mode in "$@"; do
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
    for f in "$host"/{corneria-run.csv,corneria-done.txt,corneria-compat.csv,corneria-view-*.rgb565}; do
        [[ ! -f "$f" ]] || mv "$f" "$out/$mode/prior-${f##*/}"
    done
    timeout 15 pspsh -e './corneria-world/starfox64.psp.prx' > "$out/$mode/launch.log" 2>&1
    rg 'Load/Start' "$out/$mode/launch.log"
    for i in {1..135}; do
        if [[ -s "$host/corneria-done.txt" ]]; then break; fi
        sleep 1
    done
    if [[ ! -s "$host/corneria-done.txt" ]]; then
        timeout 6 pspsh -e "scrshot host0:/corneria-world/stalled-$mode.bmp" > "$out/$mode/screenshot.log" 2>&1 || true
        exit 1
    fi
    mv "$host"/{corneria-run.csv,corneria-done.txt,corneria-view-*.rgb565} "$out/$mode/"
    if [[ -s "$host/corneria-compat.csv" ]]; then mv "$host/corneria-compat.csv" "$out/$mode/"; fi
    wc -l "$out/$mode/corneria-run.csv"
done
