#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
d=build/experiments/vme-agu
src=experiments/vme-agu
sdk=$(psp-config --pspsdk-path)
mkdir -p "$d/hostfs"
options=()
if [[ ${1:-} == envelope ]]; then
    python3 "$src/scalar.py"
    python3 "$src/workload.py" build/experiments/frame-pacing/captures/agu-census/{A,B}
    options=(-DENVELOPE -I"$d" -Wno-unused-parameter)
fi
psp-gcc -O2 "${options[@]}" -fno-strict-aliasing -G0 -Wall -Wextra -fwrapv -fno-builtin -fno-tree-loop-distribute-patterns -I"$sdk/include" \
    "$src/probe.c" src/psp/audio_me_kcall.S -specs="$sdk/lib/prxspecs" \
    -Wl,-q,-T"$sdk/lib/linkfile.prx",-zmax-page-size=128 "$sdk/lib/prxexports.o" \
    -L"$sdk/lib" -lme-core -lpspsdk -lpsppower -o "$d/probe.elf"
psp-fixup-imports "$d/probe.elf"
psp-prxgen "$d/probe.elf" "$d/hostfs/probe.prx"
psp-objdump -d "$d/probe.elf" > "$d/disassembly.txt"
cp build/psp/audio-optimisation/kcall.prx "$d/hostfs/"
sha256sum "$d/hostfs/"*.prx "$PSPDEV/psp/lib/libme-core.a" \
    "$PSPDEV/psp/include/me-core-mapper/vme-lib.h" "$src/"*.[ch] > "$d/sha256.txt"
cat "$d/sha256.txt"
