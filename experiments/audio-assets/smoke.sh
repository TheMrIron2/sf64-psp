#!/usr/bin/env bash
# Run after the last successful capture with HostFS serving qualification
set -euo pipefail
cd "$(dirname "$0")/../.."
campaign=audio-assets
host=qualification
if [[ ${1:-} == --resampling ]]; then
    campaign=audio-resampling
    host=hostfs
fi
d=build/experiments/$campaign
(cd "build/psp/$campaign" && sha256sum -c sha256.txt)
for backend in pspgl gu; do
    mode=sync
    if [[ $backend == gu ]]; then mode=async; fi
    name=release-$backend
    app=$d/$host/$name
    test ! -e "$app"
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
    mkdir "$app"
    cp "build/psp/$campaign"/{EBOOT.PBP,kcall.prx} "$d/quiet/starfox64.psp.prx" "$app/"
    printf '%s\n' version=2 graphics_backend=$backend graphics_quality=fast audio_mode=$mode > "$app/sf64-settings.cfg"
    timeout 15 pspsh -e "./$name/starfox64.psp.prx" > "$app/launch.log" 2>&1
    grep 'Load/Start' "$app/launch.log"
    sleep 12
    timeout 5 pspsh -e modlist > "$app/modules.log"
    grep 'Name: Star Fox 64' "$app/modules.log"
    grep 'Name: kcall' "$app/modules.log"
    for pass in 1 2; do
        timeout 5 pspsh -e 'thinfo @sf64_audio_output' > "$app/output-$pass.log"
        grep 'ReleaseCount:' "$app/output-$pass.log"
        if [[ $pass == 1 ]]; then sleep 2; fi
    done
    awk '/ReleaseCount:/ { if (++n == 1) first=$2+0; last=$2+0 }
         END { exit !(n == 2 && last > first) }' "$app"/output-{1,2}.log
    timeout 10 pspsh -e "scrshot host0:/$name/intro.bmp"
    test -s "$app/intro.bmp"
done
