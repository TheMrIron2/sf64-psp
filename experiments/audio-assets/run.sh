#!/usr/bin/env bash
# Run only with a fresh USBHostFS session or a completed game capture
set -euo pipefail
cd "$(dirname "$0")/../.."
d=build/experiments/audio-assets
export PSPLINK_HOSTFS=$PWD/$d/qualification PACE_BUILD=$d/$1
shift
for spec in "$@"; do
    IFS=: read -r label scene selector budget flags <<< "$spec"
    target=build/experiments/frame-pacing/captures/"$label"/"$scene"
    test ! -e "$target"
    modules=$(timeout 5 pspsh -e modlist)
    grep -q 'Name: USBHostFS' <<< "$modules"
    if grep -q 'Name: Star Fox 64' <<< "$modules"; then
        timeout 5 pspsh -e reset || true
        sleep 4
        devices=$(usbipd.exe list | tr -d '\r')
        echo "$devices" | grep 'PSP Type B'
        bus=$(awk '/054c:01c9.*PSP Type B.*Shared/ {print $1}' <<< "$devices")
        if [[ -n $bus ]]; then
            [[ $bus =~ ^[0-9]+-[0-9]+$ ]]
            usbipd.exe attach --wsl --busid "$bus"
            sleep 2
        fi
    fi
    lsusb | grep 054c:01c9
    modules=$(timeout 5 pspsh -e modlist)
    grep -q 'Name: USBHostFS' <<< "$modules"
    if grep -Ei 'Name: (Star Fox 64|kcall|probe)' <<< "$modules"; then exit 1; fi
    timeout 5 pspsh -e 'meminfo 2' > "$PSPLINK_HOSTFS/memory.txt"
    echo "$selector 0" > "$PSPLINK_HOSTFS/agu-trial.txt"
    echo "${budget:-0} ${flags:-0}" > "$PSPLINK_HOSTFS/pcm-mode.txt"
    bash experiments/frame-pacing/run.sh "$label" "$scene"
    cp "$PSPLINK_HOSTFS"/{memory,agu-trial,pcm-mode}.txt "$target/"
    if [[ $PACE_BUILD == */campaign* || $PACE_BUILD == */census* ]]; then
        mv "$PSPLINK_HOSTFS"/{commands,samples}.bin "$target/"
    fi
    python3 experiments/audio-assets/guard.py "$target"
done
