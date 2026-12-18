#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."

out=build/experiments/me-hierarchy
clock=${2:?Specify 222 or 333}
capture=$out/captures/${1:?Specify a fresh label}
[[ $clock == 222 || $clock == 333 ]]
mkdir -p "$out/captures"
mkdir "$capture"

psp() {
    timeout 6 pspsh -h "$out/pspsh.hist" -e "$1"
}

modules() {
    for attempt in {1..10}; do
        if [[ -n ${PSP_BUSID:-} ]] && ! lsusb -d 054c:01c9 >/dev/null; then
            usbipd.exe attach --wsl --busid "$PSP_BUSID" >> "$capture/attach.log" 2>&1 || true
        fi
        if psp modlist > "$capture/modules.log" 2>&1 && rg -q 'Name: USBHostFS' "$capture/modules.log"; then
            return
        fi
        sleep 1
    done
    return 1
}

modules
workers='Name: (ME Memory Hierarchy|ME Local Memory Probe|Star Fox 64|kcall)'
if rg -q "$workers" "$capture/modules.log"; then
    psp reset > "$capture/reset.log" 2>&1 || true
    sleep 3
    modules
fi
if rg -q "$workers" "$capture/modules.log"; then
    printf 'A custom ME worker module is still loaded\n' >&2
    exit 1
fi

csv=$out/hostfs/me-hierarchy.csv
if [[ -f $csv ]]; then mv "$csv" "$capture/prior.csv"; fi
cp "$out/sha256.txt" "$capture/"
psp "./me-hierarchy.prx $clock" > "$capture/launch.log" 2>&1
rg 'Load/Start' "$capture/launch.log"
for attempt in {1..25}; do
    if [[ -s $csv ]] && rg -q '^# complete ' "$csv"; then
        cp "$csv" "$capture/result.csv"
        head -1 "$capture/result.csv"
        tail -1 "$capture/result.csv"
        rg -q "cpu=$clock bus=$((clock/2)) .*status=3 errors=0$" "$capture/result.csv"
        rg -q '^# complete count=224$' "$capture/result.csv"
        exit 0
    fi
    sleep 1
done
printf 'No complete capture at %s\n' "$csv" >&2
exit 1
