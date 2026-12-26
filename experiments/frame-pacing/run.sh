#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."

host=${PSPLINK_HOSTFS:?Set PSPLINK_HOSTFS to the active HostFS root}
shell=${PSPSH:-pspsh}
build=${PACE_BUILD:-build/experiments/frame-pacing/diagnostic}
out=build/experiments/frame-pacing/captures/${1:?Specify a capture label}
shift
(( $# > 0 ))

app=$host/frame-pacing
mkdir -p "$out" "$app"
cp "$build/starfox64.psp.prx" "$build/EBOOT.PBP" "$app/"
cp "${PSP_KCALL:-build/psp/unified/kcall.prx}" "$app/"
(
    cd "$app"
    sha256sum EBOOT.PBP starfox64.psp.prx kcall.prx
) > "$out/sha256.txt"
if [[ -f "$build/native-package-report.json" ]]; then cp "$build/native-package-report.json" "$out/"; fi
git rev-parse HEAD > "$out/source-head.txt"
if [[ -x ${PSPDEV:-}/bin/psp-nm ]]; then
    "$PSPDEV/bin/psp-nm" -S -n --defined-only "$build/starfox64.psp.elf" > "$out/symbols.nm"
fi

modules() {
    local log=$1
    local attempt
    for ((attempt=0; attempt<8; attempt++)); do
        if timeout 3 "$shell" -e modlist > "$log" && rg -q 'Name: USBHostFS' "$log"; then
            return 0
        fi
        sleep 1
    done
    return 1
}

for mode in "$@"; do
    scene=${mode%%[0-9]*}
    flags=${mode#"$scene"}
    flags=${flags:-0}
    case "$scene" in
        M|O|H) wait_seconds=120 ;;
        A) wait_seconds=250 ;;
        D|J|K) wait_seconds=${PACE_TIMEOUT:-240} ;;
        B|T|I|S|G|R|X|W|Y|Z|C) wait_seconds=${PACE_TIMEOUT:-120} ;;
        *) printf 'Unknown fixture %s\n' "$mode" >&2; exit 2 ;;
    esac
    if [[ $scene == D || $scene == J || $scene == K ]]; then
        first=${PACE_FIRST:-2400}
        last=${PACE_LAST:-2960}
        if [[ ! $first =~ ^[1-9][0-9]*$ || ! $last =~ ^[1-9][0-9]*$ ]] ||
           ((last <= first || (!(flags & 2048) && last - first > 560))); then
            printf 'Invalid capture window %s to %s for %s\n' "$first" "$last" "$mode" >&2
            exit 2
        fi
    fi
    arm=$out/$mode
    mkdir "$arm"
    modules "$arm/modules.log"
    if rg -q 'Name: Star Fox 64' "$arm/modules.log"; then
        timeout 5 "$shell" -e reset > "$arm/reset.log" 2>&1 || true
        sleep 2
        modules "$arm/modules.log"
    fi
    rg -q 'Name: USBHostFS' "$arm/modules.log"
    ! rg -q 'Name: Star Fox 64' "$arm/modules.log"

    backend=gu quality=fast audio=async
    if ((flags & 16)); then quality=accurate; fi
    if ((flags & 32)); then backend=pspgl; fi
    if ((flags & 64)); then audio=off; fi
    printf '%s\n' version=2 "graphics_backend=$backend" "graphics_quality=$quality" "audio_mode=$audio" ge_lighting=powered \
        ge_side_clip=off ge_persistent_vertices=on > "$app/sf64-settings.cfg"
    cp "$app/sf64-settings.cfg" "$arm/"
    if [[ $scene == D || $scene == J || $scene == K ]]; then
        printf '%s%s %s %s\n' "$scene" "$flags" "$first" "$last" > "$host/frame-pacing-mode.txt"
    else
        printf '%s\n' "$mode" > "$host/frame-pacing-mode.txt"
    fi
    cp "$host/frame-pacing-mode.txt" "$arm/"
    for file in frame-pacing.bin frame-pacing.done ge-reentry.done actor-geometry.csv; do
        if [[ -e "$host/$file" ]]; then mv "$host/$file" "$arm/prior-$file"; fi
    done
    for file in "$host"/ge-view-*.rgb565; do
        if [[ -f "$file" ]]; then mv "$file" "$arm/prior-${file##*/}"; fi
    done

    residency_log="$app/native-residency.log"
    residency_lines=0
    if [[ -f "$residency_log" ]]; then residency_lines=$(wc -l < "$residency_log"); fi
    timeout 15 "$shell" -e './frame-pacing/starfox64.psp.prx' > "$arm/launch.log" 2>&1
    rg 'Load/Start' "$arm/launch.log"
    for ((elapsed=0; elapsed<wait_seconds; elapsed+=2)); do
        if [[ -s "$host/frame-pacing.done" ]]; then break; fi
        sleep 2
    done
    [[ -s "$host/frame-pacing.done" ]]
    mv "$host/frame-pacing.bin" "$host/frame-pacing.done" "$host/frame-pacing-mode.txt" "$arm/"
    if [[ -f "$host/actor-geometry.csv" ]]; then mv "$host/actor-geometry.csv" "$arm/"; fi
    for file in "$host"/ge-view-*.rgb565; do
        if [[ -f "$file" ]]; then mv "$file" "$arm/"; fi
    done
    if [[ -f "$residency_log" ]]; then
        tail -n "+$((residency_lines + 1))" "$residency_log" > "$arm/native-residency.log"
    fi
    cat "$arm/frame-pacing.done"
    if ((flags & 128)); then
        for ((elapsed=0; elapsed<wait_seconds; elapsed+=2)); do
            if [[ -s "$host/ge-reentry.done" ]]; then break; fi
            sleep 2
        done
        mv "$host/ge-reentry.done" "$arm/"
        cat "$arm/ge-reentry.done"
    fi
done
