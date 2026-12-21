# Native effects diagnostics

See [results and integration limits](../../docs/native-effects-presentation.md).
Run from the root with a working US asset build and PSPDEV. The generators
patch copies made by the actor harness. Rerun the generator before each
build. Use distinct build directories for new variants. The first run
reused the census directory for the Macbeth trial, forcing the three
production objects back into the image after saving the census.

## Builds used for capture

```bash
set -e
d=build/experiments/native-fx; python3 experiments/native-fx/prepare.py "$d" && make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/native-fx/census.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/census.log" 2>&1
d=build/experiments/native-fx
mkdir -p "$d/census"
cp "$d"/{EBOOT.PBP,starfox64.psp.prx,starfox64.psp.elf} "$d/census/"
d=build/experiments/native-fx; python3 experiments/native-fx/trial.py "$d" && make -f Makefile -f experiments/actor-geometry/actor.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" -W src/engine/fox_hud.c -W src/engine/fox_beam.c -W src/engine/fox_radio.c psp > "$d/trial.log" 2>&1
d=build/experiments/native-aq; python3 experiments/native-fx/aquas.py "$d" && make -f Makefile -f experiments/actor-geometry/actor.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/aq.log" 2>&1
d=build/experiments/native-ground; python3 experiments/native-fx/ground.py "$d" && make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/native-fx/ground.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
d=build/experiments/native-detail; python3 experiments/native-fx/detail.py "$d" && make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/native-fx/census.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/census.log" 2>&1
```

PRX SHA-256 prefixes in that order were `1958ec5f377b`, `5dff9ea208fe`,
`11a59dc303ae`, `c606fdf9e5f7` and `0ca09b6ac350`. For the guard
use the [separate build](../parallel/README.md#macbeth-aspect-and-clipping-controls)
with prefix `9bc675112893`. Bit 20 selects the alternative only within
each respective trial image. Bit 21 enables independent side rejection
in the ground image. Leave both clear on census images. The Aquas
hardware fixture takes about 200 seconds per launch.

## PSPLink

Use a running HostFS in the directory below or start `usbhostfs_pc`
there. Verify the USB bus with `usbipd.exe list` first and replace
`8-2` as needed. The local runner retains the census CSV and reconnects
after resets. Give reruns new labels and check the host root for stale
files before starting. The runner replaces the fixture copy in HostFS.

```bash
set -e
d=build/experiments/native-fx
sed -e '3c cd "$(git rev-parse --show-toplevel)"' \
    -e '63a\        if usbipd.exe list | grep -Eq "^8-2 +054c:01c9 .*Shared"; then usbipd.exe attach --wsl --busid 8-2; fi' \
    -e '/^    mv .*frame-pacing.bin.*frame-pacing.done/a\    if [[ -f "$host/census.csv" ]]; then mv "$host/census.csv" "$arm/"; fi' \
    experiments/frame-pacing/run.sh > "$d/run.sh"
export PSPLINK_HOSTFS=build/experiments/parallel/hostfs
PACE_BUILD="$d/census" PACE_FIRST=732 PACE_LAST=758 bash "$d/run.sh" fx-census K1090560000 A1090551808
export PACE_BUILD="$d"
PACE_FIRST=540 PACE_LAST=1100 bash "$PACE_BUILD/run.sh" fx-time K1090560000 K1091608576 && PACE_FIRST=724 PACE_LAST=766 bash "$PACE_BUILD/run.sh" fx-view K17866752 K16818176
PACE_BUILD=build/experiments/parallel/guard bash build/experiments/native-fx/run.sh fx-guard B16809988 B17858564
PACE_BUILD=build/experiments/native-aq bash build/experiments/native-fx/run.sh fx-aq A17858560 A16809984
export PACE_BUILD=build/experiments/native-ground; PACE_FIRST=24 PACE_LAST=116 bash build/experiments/native-fx/run.sh fx-pan K16818176 K18915328 && PACE_FIRST=724 PACE_LAST=766 bash build/experiments/native-fx/run.sh fx-tiles K18915328
PACE_BUILD=build/experiments/native-ground PACE_FIRST=724 PACE_LAST=766 bash build/experiments/native-fx/run.sh fx-tiles-resume K16818176
PACE_BUILD=build/experiments/native-detail PACE_FIRST=732 PACE_LAST=758 bash build/experiments/native-fx/run.sh fx-detail K1090560000 A1090551808
```

## Analysis

```bash
c=build/experiments/frame-pacing/captures
python3 experiments/native-fx/report.py "$c"/fx-{census,detail}/{K,A}*/
python3 experiments/parallel/analyze.py "$c"/fx-{time/K*,aq/A*,guard/B*}
python3 experiments/parallel/macbeth.py "$c"/fx-time/K*
python3 experiments/native-fx/paired.py "$c"/fx-aq/A*
python3 experiments/native-fx/tiles.py "$c"/fx-{pan/K*,tiles/K18915328,tiles-resume/K16818176}
for pair in fx-view/K fx-aq/A fx-guard/B parallel-guard/K fx-pan/K; do
    python3 experiments/native-fx/images.py "$c"/"$pair"*
done
python3 experiments/native-fx/images.py "$c"/fx-{tiles-resume/K16818176,tiles/K18915328}
python3 experiments/native-fx/paired.py "$c"/fx-pan/K*
python3 experiments/native-fx/paired.py "$c"/fx-{tiles-resume/K16818176,tiles/K18915328}
```

The phase-aware comparison checks signatures and interpolation for
Fresh captures. Use the channel severity report only after confirming
the pair matches. The paired traversal summary excludes ticks with
framebuffer copies on either side. Use the full traces for cadence.
Keep the binary captures in the ignored build tree.

The first census uses one callback per marker. The detailed version
joins adjacent effect IDs and groups the existing smoke pass so GU
batches survive. In the detailed data, runs count source regions and
instances count recording calls on the simulation thread. Recording
can cross a capture boundary. Generated commands exclude markers.
Producer scopes include object setup and draw callbacks, with the
effect identity and audio position update included. The GU counts
attribute calls when submitted, so deferred flushes can cross scopes.
The list delta includes inline data and omits spans crossing a detected
buffer switch. Texture finds and creates measure calls through the GU
backend. A hit in a retained material cache can avoid both. There are
no physical bus byte or texture upload duration measurements.

## Follow-up builds and hardware comparisons

The baseline generator strips the integrated Macbeth changes in the
diagnostic copies. The guarded image uses the production code with
a bit 20 gate. These commands produced PRX prefixes b42adea1ce55,
f1e1d9a32ae6, 6301d1310c4c, d6910784bc65 and 0f1f7f19b724 in order.
Hashes identify the local captures. Relinking with another compiler,
source revision or build path may change them.

```bash
d=build/experiments/native-debris; python3 experiments/native-fx/debris.py "$d" && make -f Makefile -f experiments/actor-geometry/actor.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
d=build/experiments/native-hud; python3 experiments/native-fx/hud.py "$d" && make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/native-fx/census.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
d=build/experiments/native-guarded; python3 experiments/native-fx/guarded.py "$d" && make -f Makefile -f experiments/actor-geometry/actor.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
d=build/experiments/native-chain; python3 experiments/native-fx/sculpin.py "$d" && make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/native-fx/sculpin.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
d=build/experiments/native-viewport; python3 experiments/native-fx/viewport.py "$d" && make -f Makefile -f experiments/actor-geometry/actor.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
```

Reuse the runner generated above. The original ground comparison
was interrupted between arms. The separate resume directory holds
the successful control. The rejected fx-sculpin build used the
incorrect sibling order. Its local source and PRX remain in
build/experiments/native-sculpin. Use fx-chain for analysis.

```bash
sed '/^    if .*census.csv/a\    if [[ -f "$host/hud.csv" ]]; then mv "$host/hud.csv" "$arm/"; fi' build/experiments/native-fx/run.sh > build/experiments/native-fx/hud.sh
export PSPLINK_HOSTFS=build/experiments/parallel/hostfs
export PACE_BUILD=build/experiments/native-debris; PACE_FIRST=540 PACE_LAST=1100 bash build/experiments/native-fx/run.sh fx-debris K1091608576 K1090560000 && PACE_FIRST=724 PACE_LAST=766 bash build/experiments/native-fx/run.sh fx-phase K8429568 K9478144 K9478164 K8429588
PACE_BUILD=build/experiments/native-hud PACE_FIRST=540 PACE_LAST=1100 bash build/experiments/native-fx/hud.sh fx-hud K1090560000 B1090551808
export PACE_BUILD=build/experiments/native-guarded; PACE_FIRST=540 PACE_LAST=1100 bash build/experiments/native-fx/run.sh fx-final K1090560000 K1091608576 && PACE_FIRST=724 PACE_LAST=766 bash build/experiments/native-fx/run.sh fx-final-view K17866752 K16818176
PACE_BUILD=build/experiments/native-chain bash build/experiments/native-fx/run.sh fx-chain A26247168 A25198592
PACE_BUILD=build/experiments/native-viewport PACE_FIRST=540 PACE_LAST=1100 bash build/experiments/native-fx/run.sh fx-light K40964 K1089540 K3186692
```

The phase series uses bit 23. Aquas can present multiple Replays of
one tick. The capture writer saves the first five in its window and
the last same-tick file wins. The reader reconstructs that selection.
For fx-light bit 20 admits the effective viewport, and bit 21 asks for
CPU lighting on the newly eligible meshes. This is separate from the
clock and aspect controls.

```bash
c=build/experiments/frame-pacing/captures
for run in fx-debris fx-final; do
    python3 experiments/parallel/macbeth.py "$c"/"$run"/K*
    python3 experiments/parallel/analyze.py "$c"/"$run"/K*
done
python3 experiments/native-fx/images.py "$c"/fx-phase/K{8429568,9478144}
python3 experiments/native-fx/images.py "$c"/fx-phase/K{8429588,9478164}
python3 experiments/native-fx/images.py "$c"/fx-final-view/K*
python3 experiments/native-fx/report.py "$c"/fx-hud/{K,B}*/
cat "$c"/fx-hud/{K,B}*/hud.csv
python3 experiments/native-fx/paired.py "$c"/fx-chain/A*
python3 experiments/native-fx/images.py "$c"/fx-chain/A*
python3 experiments/parallel/analyze.py "$c"/fx-chain/A*
python3 experiments/native-fx/edges.py "$c"/parallel-guard/K*
python3 experiments/native-fx/edges.py "$c"/fx-light/K{40964,1089540,3186692}
python3 experiments/native-fx/images.py "$c"/fx-light/K{40964,1089540}
python3 experiments/native-fx/images.py "$c"/fx-light/K{40964,3186692}
```

The HUD CSV rows in order cover radio, HUD_Draw, boost, bombs,
score group, lives, score, shield gauge, ring draw and the entire
single-view tail. Only adjacent tasks enter the change count.
The comparison converts local matrix pointers to offsets and checks
the matrix pool contents separately. The nested timings include
diagnostic overhead. The whole tail has no timer.

## Quiet HUD comparison

The original fx-quiet control did not finish. Use the fresh label
fx-quiet-repeat for the matched analysis. The hardware commands below
also describe pending work. See the [resume procedure](#resuming-the-hardware-queue).

The image with PRX prefix 182d64d31ceb includes the guarded Macbeth
path in both arms. Bit 20 enables comparison of the HUD tail in the
producer and permits reuse in the renderer. The GE call remains in
the original location. Spike event 122 marks a reuse across generations.

```bash
d=build/experiments/native-quiet; python3 experiments/native-fx/quiet.py "$d" && make -f Makefile -f experiments/actor-geometry/actor.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
export PSPLINK_HOSTFS=build/experiments/parallel/hostfs
export PACE_BUILD=build/experiments/native-quiet; PACE_FIRST=540 PACE_LAST=1100 bash build/experiments/native-fx/run.sh fx-quiet-repeat K1090560000 K1091608576 && PACE_FIRST=848 PACE_LAST=1100 bash build/experiments/native-fx/run.sh fx-quiet-view K8429568 K9478144
c=build/experiments/frame-pacing/captures
python3 experiments/parallel/analyze.py "$c"/fx-quiet/K1091608576
python3 experiments/native-fx/reuse.py "$c"/fx-quiet/K1091608576
python3 experiments/parallel/analyze.py "$c"/fx-quiet-repeat/K*
python3 experiments/native-fx/paired.py "$c"/fx-quiet-repeat/K*
python3 experiments/native-fx/images.py "$c"/fx-quiet-view/K*
```

## Verification

```bash
make -j12 psp > build/experiments/native-fx/production.log 2>&1
sh tests/psp/run_frame_pacing.sh && python3 experiments/frame-pacing/test_scanout.py
python3 tests/psp/test_retained_generator.py
python3 experiments/native-fx/test_bounds.py
python3 experiments/native-fx/test_sculpin.py
python3 experiments/native-fx/test_debris.py
git diff --check
```

The following existing host checks were attempted separately.

```bash
python3 tests/psp/test_retained_projection.py
d=build/experiments/native-fx
ASAN_OPTIONS=detect_leaks=0 python3 tests/psp/test_retained_renderer.py --build-dir build/psp/unified --all-registered --output "$d/host" > "$d/renderer.log" 2>&1 && ASAN_OPTIONS=detect_leaks=0 python3 tests/psp/test_retained_projection.py --fixture "$d/host" --output "$d/projection" > "$d/projection.log" 2>&1
ASAN_OPTIONS=detect_leaks=0 python3 tests/psp/test_overlay_gu.py > build/experiments/native-fx/overlay.log 2>&1
```

The renderer fixture has old GU allocation, mesh and dispatch
signatures. The projection fixture could not be generated. The overlay
fixture lacks current platform and network stubs. Keep these failures
separate from the physical comparisons.

## Train comparison

```bash
d=build/experiments/native-train; python3 experiments/native-fx/train.py "$d" && make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/native-fx/train.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
python3 experiments/native-fx/test_train.py
export PSPLINK_HOSTFS=build/experiments/parallel/hostfs
export PACE_BUILD=build/experiments/native-train; PACE_FIRST=540 PACE_LAST=1100 bash build/experiments/native-fx/run.sh fx-train K1090560000 K1091608576 && PACE_FIRST=724 PACE_LAST=766 bash build/experiments/native-fx/run.sh fx-train-view K9478144 K8429568 K8429588 K9478164
c=build/experiments/frame-pacing/captures
python3 experiments/parallel/analyze.py "$c"/fx-train/K*
python3 experiments/parallel/macbeth.py "$c"/fx-train/K*
python3 experiments/native-fx/paired.py "$c"/fx-train/K*
python3 experiments/native-fx/images.py "$c"/fx-train-view/K{8429568,9478144}
python3 experiments/native-fx/images.py "$c"/fx-train-view/K{8429588,9478164}
python3 experiments/native-fx/reuse.py "$c"/fx-quiet-repeat/K*
python3 experiments/native-fx/reuse.py "$c"/fx-quiet-view/K*
```

## Repeating the Aquas controls after integration

For historical Aquas builds made with prepare.py, detail.py or aquas.py
add `-f experiments/native-fx/sculpin.mk` after actor.mk to compile the
generated pre-integration fox_aq.c. Its SHA-256 starts with a7ba4986c8a6.
The chain generator replaces this copy with the toggleable traversal.
The train image used PRX prefix 3173bff2575b.

```bash
export PSPLINK_HOSTFS=build/experiments/parallel/hostfs
PACE_BUILD=build/experiments/native-chain bash build/experiments/native-fx/run.sh fx-chain-time A1090551808 A1091600384
c=build/experiments/frame-pacing/captures
python3 experiments/native-fx/paired.py "$c"/fx-chain-time/A*
python3 experiments/parallel/analyze.py "$c"/fx-chain-time/A*
make -j12 psp > build/experiments/native-fx/chain-production.log 2>&1
```

## Resuming the hardware queue

The remaining runs are deliberately separate from production. Run
from the repository root with PSPLink and the runner generated above.
Check the USB identifier before attaching. When using the original
HostFS directory, start the server there in a separate shell if it
is no longer running. Keep the existing capture directories.

```bash
d=build/experiments/native-rings; python3 experiments/native-fx/rings.py "$d" && make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/native-fx/rings.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
python3 experiments/native-fx/test_rings.py
bash -n experiments/native-fx/resume.sh
usbipd.exe list
usbipd.exe attach --wsl --busid 8-2
(cd build/experiments/parallel/hostfs && usbhostfs_pc)
```

In the capture shell run the following. The queue checks the PRX
hash when continuing a pair and stops if a partial arm already
occupies its destination. The local rings PRX starts with d8424a07b7bc.

```bash
export PSPLINK_HOSTFS=build/experiments/parallel/hostfs
bash experiments/native-fx/resume.sh
c=build/experiments/frame-pacing/captures
python3 experiments/native-fx/paired.py "$c"/fx-rings/K*
python3 experiments/parallel/analyze.py "$c"/fx-rings/K*
python3 experiments/native-fx/images.py "$c"/fx-rings-view/K{8429568,9478144}
python3 experiments/native-fx/images.py "$c"/fx-rings-view/K{8429588,9478164}
```

For the release selection check, the two manifests from the initial
unified build were saved before integration. Use the same build
settings when repeating the check on a new branch.

```bash
# Before integration
d=build/experiments/native-fx
cp build/psp/unified/{retained_assets.json,native_assets.json} "$d"/
# After integration
python3 experiments/native-fx/coverage.py build/experiments/native-fx build/psp/unified
```
