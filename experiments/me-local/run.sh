#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."

out=build/experiments/me-local
host=$out/hostfs
capture=$out/captures/${1:?Specify a fresh capture label}
config=${2:?Specify cpu,local,vme}
[[ $config =~ ^(222|333),[01],[01]$ ]]
IFS=, read -r clock local vme <<< "$config"
bus=$((clock / 2))
rows=0
if ((local)); then rows=84; fi
mkdir -p "$out/captures"
mkdir "$capture"

psp() {
    timeout 6 pspsh -h "$out/pspsh.hist" -e "$1"
}

modules() {
    local attempt
    for ((attempt=0; attempt<12; attempt++)); do
        if psp modlist > "$capture/modules.log" 2>&1 && rg -q 'Name: USBHostFS' "$capture/modules.log"; then
            return
        fi
        if [[ -n ${PSP_BUSID:-} ]] && ! lsusb -d 054c:01c9 >/dev/null; then
            usbipd.exe attach --wsl --busid "$PSP_BUSID" >> "$capture/attach.log" 2>&1 || true
        fi
        sleep 1
    done
    return 1
}

modules
if rg -q 'Name: (ME Local Memory Probe|Star Fox 64|kcall)' "$capture/modules.log"; then
    psp reset > "$capture/reset.log" 2>&1 || true
    sleep 3
    modules
fi
if rg -q 'Name: (ME Local Memory Probe|Star Fox 64|kcall)' "$capture/modules.log"; then
    printf 'A custom ME worker module is still loaded\n' >&2
    exit 1
fi
if [[ -f $host/me-local.csv ]]; then mv "$host/me-local.csv" "$capture/prior.csv"; fi
cp "$out/sha256.txt" "$capture/"
printf '%s\n' "$config" > "$capture/config.txt"
psp "./me-local.prx $config" > "$capture/launch.log" 2>&1
rg 'Load/Start' "$capture/launch.log"
for ((attempt=0; attempt<30; attempt++)); do
    if [[ -s $host/me-local.csv ]] && rg -q '^# complete ' "$host/me-local.csv"; then
        cp "$host/me-local.csv" "$capture/result.csv"
        head -1 "$capture/result.csv"
        tail -1 "$capture/result.csv"
        rg -q "cpu=$clock bus=$bus clock=0 " "$capture/result.csv"
        rg -q "vme=$vme boot=1 " "$capture/result.csv"
        rg -q 'boot=1 errors=0 terminal=6$' "$capture/result.csv"
        rg -q "^# complete count=$rows faults=0$" "$capture/result.csv"
        exit 0
    fi
    sleep 1
done
printf 'No complete capture at %s\n' "$host/me-local.csv" >&2
exit 1
