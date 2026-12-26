#!/usr/bin/env bash
# LABEL then arms as SCENEFLAGS FIRST LAST LEVEL joined by commas with later fields optional
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
host=${PSPLINK_HOSTFS:-build/experiments/parallel/hostfs}
build=${PACE_BUILD:-build/experiments/locked-60/trial}
bus=${PSP_BUSID:-8-2}
out=build/experiments/frame-pacing/captures/$1; shift
app=$host/frame-pacing
mkdir -p "$out" "$app"
cp "$build/starfox64.psp.prx" "$build/sampler.prx" build/psp/unified/kcall.prx "$app/"
sha256sum "$build/starfox64.psp.prx" > "$out/sha256.txt"
cp "$build/starfox64.psp.elf" "$out/"

ready() {
    for _ in {1..12}; do
        usbipd.exe list | grep "^$bus" | grep -q Shared && timeout 20 usbipd.exe attach --wsl --busid "$bus" || true
        if timeout 3 pspsh -e modlist > "$1" 2>&1 && grep -q USBHostFS "$1"; then return 0; fi
        sleep 1
    done
    return 1
}

for arg in "$@"; do
    IFS=, read -r flags first last level start <<< "${arg:1}"
    scene=${arg:0:1}
    arm=$out/$scene$flags${first:+-$first}${level:+-L$level}${start:+-S$start}
    mkdir "$arm"
    ready "$arm/modules.log" || { echo "PSP not responding"; exit 1; }
    if grep -q 'Star Fox 64' "$arm/modules.log"; then
        timeout 5 pspsh -e reset > /dev/null 2>&1 || true
        sleep 2
        ready "$arm/modules.log"
    fi
    quality=fast; (( flags & 16 )) && quality=accurate
    backend=gu; (( flags & 32 )) && backend=pspgl
    printf '%s\n' version=2 "graphics_backend=$backend" "graphics_quality=$quality" audio_mode=async \
        ge_lighting=powered ge_side_clip=off ge_persistent_vertices=on > "$app/sf64-settings.cfg"
    echo "$scene$flags ${first:-} ${last:-} ${level:-} ${start:-}" > "$host/frame-pacing-mode.txt"
    rm -f "$host"/{frame-pacing.bin,frame-pacing.done,samples.bin,scan.bin,stream.bin} "$host"/ge-view-*.rgb565
    timeout 15 pspsh -e './frame-pacing/starfox64.psp.prx' > "$arm/launch.log" 2>&1
    for ((i = 0; i < ${PACE_TIMEOUT:-260}; i++)); do
        [[ -s $host/frame-pacing.done ]] && break
        sleep 1
    done
    [[ -s $host/frame-pacing.done ]] || { echo "$arg timed out"; continue; }
    sleep 1
    for f in "$host"/{frame-pacing.bin,frame-pacing.done,samples.bin,scan.bin,stream.bin} "$host"/ge-view-*.rgb565; do
        [[ -e $f ]] && mv "$f" "$arm/"
    done
    echo "$arm $(grep -E '^(lit_[0-9]|list_[a-z]*|mesh_refused|run_[a-z]*|placed_draws|edram_used|chain_[0-9]|samples|sampler|end_tick|starvations|audio_errors)' "$arm/frame-pacing.done" | tr '\n' ' ')"
done
