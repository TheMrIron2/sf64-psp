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
cp "$build/native-package-report.json" "$out/"
git rev-parse HEAD > "$out/source-head.txt"

for mode in "$@"; do
    case "${mode%[0-3]}" in
        M|O|H) wait_seconds=120 ;;
        A) wait_seconds=250 ;;
        B) wait_seconds=75 ;;
        *) printf 'Unknown fixture %s\n' "$mode" >&2; exit 2 ;;
    esac
    arm=$out/$mode
    mkdir "$arm"
    timeout 5 "$shell" -e modlist > "$arm/modules.log"
    if rg -q 'Name: Star Fox 64' "$arm/modules.log"; then
        timeout 5 "$shell" -e reset > "$arm/reset.log" 2>&1 || true
        sleep 3
        timeout 5 "$shell" -e modlist > "$arm/modules.log"
    fi
    rg -q 'Name: USBHostFS' "$arm/modules.log"
    ! rg -q 'Name: Star Fox 64' "$arm/modules.log"

    printf '%s\n' version=2 graphics_backend=gu graphics_quality=fast ge_lighting=powered \
        ge_side_clip=off ge_persistent_vertices=on > "$app/sf64-settings.cfg"
    cp "$app/sf64-settings.cfg" "$arm/"
    printf '%s\n' "$mode" > "$host/frame-pacing-mode.txt"
    cp "$host/frame-pacing-mode.txt" "$arm/"
    for file in frame-pacing.bin frame-pacing.done; do
        if [[ -e "$host/$file" ]]; then mv "$host/$file" "$arm/prior-$file"; fi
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
    if [[ -f "$residency_log" ]]; then
        tail -n "+$((residency_lines + 1))" "$residency_log" > "$arm/native-residency.log"
    fi
    cat "$arm/frame-pacing.done"
done
