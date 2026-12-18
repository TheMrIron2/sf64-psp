#!/usr/bin/env bash
set -euo pipefail

if [[ -n ${PSP_BUSID:-} ]] && ! lsusb -d 054c:01c9 >/dev/null; then
    usbipd.exe attach --wsl --busid "$PSP_BUSID" >&2
fi
exec pspsh -h build/experiments/me-mixer/pspsh.hist "$@"
