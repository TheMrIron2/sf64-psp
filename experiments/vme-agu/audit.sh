#!/usr/bin/env bash
set -euo pipefail
tool=${1:?VME2 checkout}
d=build/experiments/vme-agu
mkdir -p "$d"
test "$(git -C "$tool" rev-parse HEAD)" = 579784015203a16e72c3acc80192b1054e71ec67
test "$(git -C "$tool/me-core-mapper" rev-parse HEAD)" = 0197c99ea581d728188af30ccfd9bb5f7afe6280
python3 "$tool/vmegc.py" experiments/vme-agu/compare.vmeg.c -o "$d/generated.c"
psp-gcc -I"$tool" -I"$(psp-config --pspsdk-path)/include" -G0 -O2 -ffunction-sections \
    -nostdlib -Wl,--gc-sections,-e,audit "$d/generated.c" "$tool/me-core-mapper/vme-lib.c" "$tool/me-core-mapper/me-core-mapping.c" \
    -o "$d/audit.elf"
psp-objdump -d "$d/audit.elf" > "$d/audit.txt"
