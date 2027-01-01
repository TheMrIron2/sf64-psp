#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
root=build/experiments/native-bolse
host=build/experiments/reunion/hostfs/native-bolse
label=${1:?supply a fresh capture label}
mode=${2:?supply a mode}
[[ $label =~ ^[a-zA-Z0-9_-]+$ && $mode =~ ^[acni]$ ]]
out="$root/captures/$label"
mkdir -p "$root/captures"
mkdir "$out"
mkdir -p "$host"
timeout 3 pspsh -e modlist > "$out/modules.log" 2>&1 || true
if rg -q 'Name: Star Fox 64' "$out/modules.log"; then
    timeout 4 pspsh -e reset > "$out/reset.log" 2>&1 || true
    sleep 2
fi
if command -v usbipd.exe >/dev/null; then
    bus=$(usbipd.exe list | tr -d '\r' | awk '$2=="054c:01c9" && $NF=="Shared" {print $1}')
    if [[ -n $bus ]]; then usbipd.exe attach --wsl --busid "$bus"; fi
fi
for i in {1..10}; do
    timeout 3 pspsh -e modlist > "$out/modules.log" 2>&1 || true
    if rg -q 'Name: USBHostFS' "$out/modules.log" && ! rg -q 'Name: Star Fox 64' "$out/modules.log"; then break; fi
    sleep 1
done
rg -q 'Name: USBHostFS' "$out/modules.log"
! rg -q 'Name: Star Fox 64' "$out/modules.log" || exit 1
shopt -s nullglob
for f in "$host"/{frames.csv,done,isolated.csv,audit.txt,view-*.rgb565}; do
    if [[ -f $f ]]; then mv "$f" "$out/prior-${f##*/}"; fi
done
cp "$root/bench/starfox64.psp.prx" "$host/"
cp build/psp/unified/kcall.prx "$host/"
printf '%s\n' version=2 graphics_backend=gu graphics_quality=fast > "$host/sf64-settings.cfg"
printf '%s\n' "$mode" > "$host/mode.txt"
timeout 16 pspsh -e './native-bolse/starfox64.psp.prx' > "$out/launch.log" 2>&1
rg 'Load/Start' "$out/launch.log"
for i in {1..25}; do
    if [[ -s "$host/done" ]]; then break; fi
    sleep 3
done
[[ -s "$host/done" ]]
mv "$host"/{done,frames.csv,view-*.rgb565} "$out/"
if [[ -s "$host/audit.txt" ]]; then mv "$host/audit.txt" "$out/"; fi
if [[ -s "$host/isolated.csv" ]]; then mv "$host/isolated.csv" "$out/"; fi
wc -l "$out/frames.csv"
