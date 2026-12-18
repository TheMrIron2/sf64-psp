#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."

src=experiments/me-hierarchy
out=build/experiments/me-hierarchy
sdk=$(psp-config --pspsdk-path)
mkdir -p "$out/hostfs"
psp-gcc -O2 -G0 -Wall -Wextra -Werror -fno-builtin -fno-tree-loop-distribute-patterns -I"$sdk/include" \
    "$src/probe.c" src/psp/audio_me_kcall.S -specs="$sdk/lib/prxspecs" \
    -Wl,-q,-T"$sdk/lib/linkfile.prx",-zmax-page-size=128 "$sdk/lib/prxexports.o" \
    -L"$sdk/lib" -lme-core -lpspsdk -lpsppower -o "$out/probe.elf"
psp-fixup-imports "$out/probe.elf"
psp-prxgen "$out/probe.elf" "$out/hostfs/me-hierarchy.prx"
psp-objdump -d "$out/probe.elf" > "$out/probe.dis"
cp "${PSP_KCALL:-build/psp/unified/kcall.prx}" "$out/hostfs/kcall.prx"
sha256sum "$out/hostfs/"*.prx "$sdk/../lib/libme-core.a" "$src/probe.c" > "$out/sha256.txt"
