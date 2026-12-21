# Parallel rendering diagnostics

See the [hardware results and safety limits](../../docs/parallel-rendering.md).
Run from the root with a working PSP SDK, packaged US assets and Bash.
These are one-shot PSPLink fixtures. Keep them separate from release
binaries. Do not suspend or switch audio modes during a diagnostic.
A late ME completion can strand storage until the worker has been stopped.

## Build and validate

The generator first applies the actor and pacing harness, then patches
exactly one copy of each required source fragment. Run it before every
build, including after edits to included files. Use separate build trees
for new studies. Here are the build commands and paths used on this branch.
The first three layouts shared an output tree with the binary and symbols
saved between builds. Force a new production background object when
leaving the water variant.

```bash
set -e
d=build/experiments/parallel
mkdir -p "$d"/{maps,probe,water,hostfs}
make -j12 psp
ASAN_OPTIONS=detect_leaks=0 python3 experiments/parallel/test_batch.py
ASAN_OPTIONS=detect_leaks=0 python3 experiments/parallel/test_water.py
sh tests/psp/run_frame_pacing.sh
python3 experiments/frame-pacing/test_scanout.py
cc -std=c11 -O2 -Wall -Wextra -Werror -Wno-pointer-to-int-cast experiments/frame-pacing/test_ownership.c -o /tmp/sf64-parallel-ownership
/tmp/sf64-parallel-ownership
python3 tests/psp/test_audio_modes.py > "$d/modes.log" 2>&1

python3 experiments/parallel/prepare.py "$d"
make -f Makefile -f experiments/actor-geometry/actor.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
cp "$d"/{EBOOT.PBP,starfox64.psp.prx,starfox64.psp.elf,build.log} "$d/maps/"

python3 experiments/parallel/prepare.py "$d" --water
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/parallel/water.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/water.log" 2>&1
cp "$d"/{EBOOT.PBP,starfox64.psp.prx,starfox64.psp.elf,water.log} "$d/water/"

python3 experiments/parallel/prepare.py "$d" --probe
make -W src/engine/fox_bg.c -f Makefile -f experiments/actor-geometry/actor.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/probe.log" 2>&1
cp "$d"/{EBOOT.PBP,starfox64.psp.prx,starfox64.psp.elf,probe.log} "$d/probe/"

python3 experiments/parallel/prepare.py "$d/period" --period
make -f Makefile -f experiments/actor-geometry/actor.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d/period" psp > "$d/period.log" 2>&1

python3 experiments/parallel/prepare.py "$d/stall" --probe
make -f Makefile -f experiments/parallel/stall.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d/stall" psp > "$d/stall.log" 2>&1
sha256sum "$d"/{maps,water,probe,period,stall}/starfox64.psp.prx
```

PRX SHA-256 prefixes for the captures were `fe790cbe4caf` (transforms),
`4962d15456e2` (water), `dfb09aa74837` (sampling and backoff),
`2727470a4298` (live period) and `598cd93971c6` (alias control).
The first Bolse validation used `a2f12cd9569f` before Count initialization.
Use the timed transforms build to repeat validation. LeakSanitizer cannot
run under ptrace here. Both host programs use address and UB sanitizers.

## Hardware

Connect the shared PSP Type B device with PSPLink active. Check the bus
ID before attaching. In this session the WSL setup was

```bash
usbipd.exe list
usbipd.exe attach --wsl --busid 7-2
lsusb
cd build/experiments/parallel/hostfs
usbhostfs_pc > ../usb.log 2>&1
```

Run the rest from the repository root in another shell. The commands
below use a local copy of [run.sh](../frame-pacing/run.sh) to reattach
this specific device after a PSPLink reset. On a stable connection use
the tracked script directly. The runner resets a running game between
arms. Use fresh capture labels on reruns. Keep logs, binaries and
framebuffers under the ignored build tree.

```bash
d=build/experiments/parallel
sed -e '3c cd "$(git rev-parse --show-toplevel)"' \
    -e '63a\        if usbipd.exe list | grep -Eq "^7-2 +054c:01c9 .*Shared"; then usbipd.exe attach --wsl --busid 7-2; fi' \
    experiments/frame-pacing/run.sh > "$d/run.sh"
export PSPLINK_HOSTFS="$d/hostfs"
pspsh -e modlist
PACE_BUILD="$d/maps" bash "$d/run.sh" parallel-check B1090748416
PACE_BUILD="$d/maps" bash "$d/run.sh" parallel-b B1090682880 B1090551808 B1090617344
PACE_BUILD="$d/maps" PACE_FIRST=540 PACE_LAST=1100 bash "$d/run.sh" parallel-k K1090560000 K1090625536 K1090691072
PACE_BUILD="$d/water" bash "$d/run.sh" parallel-z-check Z17006592 Z16809984
PACE_BUILD="$d/water" bash "$d/run.sh" parallel-z Z1090551808 Z1090617344 Z1090682880
PACE_BUILD="$d/maps" bash "$d/run.sh" parallel-a A1090682880
PACE_BUILD="$d/water" bash "$d/run.sh" parallel-z-ba Z1090682880 Z1090551808
PACE_BUILD="$d/probe" PACE_FIRST=700 PACE_LAST=820 bash "$d/run.sh" parallel-ge K1091739648 K1090560000 K1091084288
PACE_BUILD="$d/water" bash "$d/run.sh" parallel-controls Z1073774592 Z1073905664 Z17006612
PACE_BUILD="$d/period" PACE_FIRST=3250 PACE_LAST=3800 bash "$d/run.sh" parallel-period D1090691072 A1090682880
```

The PC restarted during Aquas. The complete Titania arm stayed in
`parallel-period`. The incomplete Aquas directory is excluded. On a
fresh reproduction finish the period command above, keep using your
original runner for the two stall arms and skip the duplicate Aquas run.
The actual reconnection and remaining commands were

```bash
usbipd.exe list
usbipd.exe attach --wsl --busid 8-2 && lsusb && cd build/experiments/parallel/hostfs && usbhostfs_pc > ../usb-restart.log 2>&1
```

In another shell from the root

```bash
d=build/experiments/parallel
sed 's/7-2/8-2/g' "$d/run.sh" > "$d/restart.sh"
export PSPLINK_HOSTFS="$d/hostfs"
PACE_BUILD="$d/stall" PACE_FIRST=700 PACE_LAST=820 bash "$d/restart.sh" parallel-stall K1093836800 K1091739648
PACE_BUILD="$d/period" bash "$d/restart.sh" parallel-resume A1090682880
pspsh -e reset
```

Bits 16–17 select the original producer, inline, ME or ME plus validation
in that order. Bit 18 records every custom stall update and can exhaust
the trace. The probe adds bit 19 for long polling backoff and bit 20 for
periodic GE list queries. In the stall build bit 21 selects the physical
alias at the SDK stall update. List data and write pointers are unchanged.
The period build replaces the fixed audio admission period for transforms.
The usual actor fixture bits control seeding, timing-only capture, clock,
aspect and quality. This study uses GU. Keep the options fixed for a run.

## Read the captures

```bash
d=build/experiments/parallel
c=build/experiments/frame-pacing/captures
python3 experiments/parallel/analyze.py "$c"/parallel-check/B*
python3 experiments/parallel/analyze.py "$c"/parallel-b/B*
python3 experiments/parallel/analyze.py "$c"/parallel-k/K*
python3 experiments/parallel/analyze.py "$c"/parallel-z/Z*
python3 experiments/parallel/analyze.py "$c"/parallel-z-ba/Z*
python3 experiments/parallel/pairs.py "$c"/parallel-z/Z{1090551808,1090682880} "$c"/parallel-z-ba/Z{1090682880,1090551808}
python3 experiments/parallel/analyze.py "$c"/parallel-z-check/Z17006592
python3 experiments/actor-geometry/report.py "$c"/parallel-z-check/Z*/ --leaves 0 --compare --images
python3 experiments/parallel/analyze.py "$c"/parallel-ge/K*
python3 experiments/parallel/analyze.py "$c"/parallel-controls/Z107*
python3 experiments/parallel/analyze.py "$c"/parallel-controls/Z17006612
python3 experiments/parallel/analyze.py "$c"/parallel-a/A*
python3 experiments/parallel/analyze.py "$c"/parallel-period/D* "$c"/parallel-resume/A*
python3 experiments/parallel/analyze.py "$c"/w222-final/D1090560000
python3 experiments/parallel/analyze.py "$c"/parallel-stall/K*
python3 experiments/parallel/analyze.py "$c/parallel-z/Z1090682880" --timeline "$d/zoness.svg"
python3 experiments/parallel/analyze.py "$c/parallel-stall/K1093836800" --timeline "$d/macbeth.svg"
```

The analyzer reuses the pacing checks. A partial previous render can end
just after recording starts. Only that leading fragment is excluded.
Rows 30, 31, 32 and 36 carry producer duration, ME Count, acquisition
and result by sequence. See [the status enum](batch.h). Row 24 adds
audio Count and the VME context flag. Spike types 120–123 describe
publication, sampled driver state and GU entry and exit. Other studies
use these event numbers differently. A zero timing field in older
captures supplies no worker clock or VME evidence. Use the paired
report only with one PRX and the same scene, settings and capture range.

## Macbeth aspect and clipping controls

Both builds use the water hook layout with the original producers.
Bit 21 in `--macbeth` removes the four side ground calls only on Macbeth
during capture. This deliberately risks missing pixels. Bit 20 in
`--guard` asks the existing GU side test about the effective full
viewport on a perspective draw when a centered policy maps to full.
Scissor and subviewport checks still apply. The actual viewport stays
unchanged. The two options are specific to their respective images.
PRX prefixes are `0d1e9bc7df8c` and `9bc675112893`.

```bash
set -e
d=build/experiments/parallel
python3 experiments/parallel/prepare.py "$d" --macbeth
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/parallel/water.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/macbeth.log" 2>&1
mkdir -p "$d/macbeth"
cp "$d"/{EBOOT.PBP,starfox64.psp.prx,starfox64.psp.elf,macbeth.log} "$d/macbeth/"
sha256sum "$d/macbeth/starfox64.psp.prx"
python3 experiments/parallel/prepare.py "$d" --guard
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/parallel/water.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/guard.log" 2>&1
mkdir -p "$d/guard"
cp "$d"/{EBOOT.PBP,starfox64.psp.prx,starfox64.psp.elf,guard.log} "$d/guard/"
sha256sum "$d/guard/starfox64.psp.prx"
set -e
d=build/experiments/parallel
export PSPLINK_HOSTFS="$d/hostfs" PACE_BUILD="$d/macbeth"
PACE_FIRST=540 PACE_LAST=1100 bash "$d/restart.sh" parallel-ma K1090560004 K1090560000 K1092657152
PACE_FIRST=724 PACE_LAST=766 bash "$d/restart.sh" parallel-ma-audit K16818688 K18915840 K16818692
d=build/experiments/parallel
export PSPLINK_HOSTFS="$d/hostfs" PACE_BUILD="$d/guard"
PACE_FIRST=540 PACE_LAST=1100 bash "$d/restart.sh" parallel-guard K17866756 K16818180
c=build/experiments/frame-pacing/captures
python3 experiments/parallel/analyze.py "$c"/parallel-ma/K*
python3 experiments/parallel/macbeth.py "$c"/parallel-ma/K109056000{0,4}
python3 experiments/parallel/macbeth.py "$c"/parallel-ma/K{1090560000,1092657152}
python3 experiments/parallel/macbeth.py "$c"/parallel-ma-audit/K*
python3 experiments/actor-geometry/report.py "$c"/parallel-ma-audit/K{16818688,18915840} --leaves 0 --compare --images
python3 experiments/parallel/analyze.py "$c"/parallel-guard/K*
python3 experiments/parallel/macbeth.py "$c"/parallel-guard/K*
python3 experiments/actor-geometry/report.py "$c"/parallel-guard/K* --leaves 0 --compare --images
```

The opening camera uses the same standard and omitted-side arms at
ticks 24–115 with timing-only mode disabled. The initial attempt on the
Macbeth binary recorded title ticks 110–113 followed by level tick zero.
The replacement waits for the level counter reset before arming.
Exclude the two short title fragments from all analysis. Run the border and
difference checks on each pair separately.

```bash
set -e
d=build/experiments/parallel
python3 experiments/parallel/prepare.py "$d" --intro
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/parallel/water.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/intro.log" 2>&1
mkdir -p "$d/intro"
cp "$d"/{EBOOT.PBP,starfox64.psp.prx,starfox64.psp.elf,intro.log} "$d/intro/"
sha256sum "$d/intro/starfox64.psp.prx"
d=build/experiments/parallel
PSPLINK_HOSTFS="$d/hostfs" PACE_BUILD="$d/intro" PACE_FIRST=24 PACE_LAST=116 bash "$d/restart.sh" parallel-opening K16818176 K18915328
c=build/experiments/frame-pacing/captures
python3 experiments/parallel/pixels.py "$c"/parallel-opening/K*
python3 experiments/parallel/pixels.py "$c"/parallel-ma-audit/K{16818688,18915840}
python3 experiments/parallel/pixels.py "$c"/parallel-guard/K*
python3 experiments/parallel/macbeth.py "$c"/parallel-k/K1090560000
files=("$c"/parallel-{a,b,check,controls,ge,guard,k,ma,ma-audit,opening,period,resume,stall,z,z-ba,z-check}/*/frame-pacing.done)
python3 experiments/parallel/analyze.py "${files[@]%/*}" > "$d/all.txt"
```
