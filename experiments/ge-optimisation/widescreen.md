# Titania widescreen qualification

The manual 4:3 preview admitted no terrain rows in 16:9. Its producer
withheld the native pointer when the widescreen grid was active, and the
frontend independently rejected widescreen pools. The original, accepted
preview and its captures remain in their original directories.

The production path publishes complete GU strips from the terrain
producer. It retains the original two extended outer cells, including
their inherited normals, UVs and draw order after the core. Adjacent
native core groups share one strip. The fallback handles whole groups
with their original diagonals. The final row runs the full original
display list, restoring slots 0–31 and the four widescreen slots.
Existing row matrix identities and interpolation remain in use. The
scheduler owns the vertex pools through completion of the GE list.
The unchanged flat terrain underlay still uses its original draw lists.

The GE clips near intersections but drops triangles if any vertex lands
outside its 0–4096 screen-coordinate range. Its X/Y cull does not clip
partially visible primitives. The renderer projects each group's bounds
with the actual display-list projection and interpolated row matrix.
The GU backend computes each side limit as
`2 * (min(center, 4096 - center) - 32) / viewport_size`. The 32-pixel
reserve and additional clip-space margin allow for rounding. A centered
480 × 272 viewport yields 8.40 horizontally and 14.82 vertically.
Visibility rejection uses the visible viewport, and positive W, near,
far and side guard intersections retain compatibility. The framebuffer
contains the widescreen raster. Narrow viewports keep a viewport
scissor for guard-band draws. [Measured PSP GE vertex pipeline](https://www.ppsspp.org/docs/psp-hardware/gpu/ge-vertex-pipeline/)

## Preview audio incident

Read-only PSPLink snapshots of the existing preview found Titania in
16:9 with active mode Async (2), requested mode Off (0), an empty queue
and 1,104 submitted blocks in both snapshots. The last ME result and
retirement error were −2, with a pending job and the worker retired.
All eight previously written DMA blocks contained nonzero PCM. The
pending job prevents a completed handover in the audio thread, so the
snapshot explains silence despite the active Async label. The data do
not identify what stalled the ME. The production timeout and ownership
rules are unchanged. The new fixture samples PCM in successful output
blocks and records queue occupancy, service waits, starvation and
status independently. Raw preview snapshots are preserved locally
under `build/experiments/ge-optimisation/widescreen/preview-audio`.

## PSPLink commands

Use the active HostFS root and the PSPDEV environment. The diagnostic
includes the existing native campaign package and both backends.
The standalone release below uses the ordinary unified target.

```sh
export PSPLINK_HOSTFS=build/experiments/ge-optimisation/hostfs
export PACE_BUILD=build/experiments/ge-optimisation/widescreen/diagnostic
NATIVE_FRAME_PACING=1 NATIVE_GE_WIDE=1 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 \
  NATIVE_MANUAL_BUILD_DIR="$PACE_BUILD" bash experiments/native-bolse/build-manual.sh
bash experiments/frame-pacing/run.sh ge-wide-neutral R T
bash experiments/frame-pacing/run.sh ge-wide-steered X W
python3 experiments/ge-optimisation/report.py build/experiments/frame-pacing/captures/ge-wide-neutral
python3 experiments/ge-optimisation/report.py build/experiments/frame-pacing/captures/ge-wide-steered
make -j"$(nproc)" PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 \
  BUILD_DIR=build/experiments/ge-optimisation/widescreen/unified psp
```

`T` and `R` are neutral compatibility and native. `X` and `W` add
the alternating steering fixture. A suffix of 4 selects 4:3, 8 selects
original resolution, 16 selects Accurate, 32 selects PSPGL and 64
selects Audio Off. 128 adds a map transition and Titania re-entry after
the measured window, and 256 selects the later 1080–1639 window.
The default is 16:9, GU Fast, Async at 333/166 with a 60 Hz target.

## Neutral GU Fast result

Same unified PRX, same 280 fresh simulation signatures at ticks
800–1079. Counts and durations are per presentation unless noted.

| Metric | Compatibility | GE terrain |
| --- | ---: | ---: |
| Software swaps/s | 49.162 | 59.437 |
| Worst 30 swap intervals, swaps/s | 40.03 | 56.39 |
| Swap interval p95 / p99, ms | 26.151 / 26.752 | 20.702 / 21.864 |
| Missed presentation deadlines | 101 | 5 |
| Terrain frontend fresh / replay, ms | 8.217 / 8.163 | 1.746 / 1.691 |
| Full frontend fresh / replay, ms | 18.108 / 16.868 | 11.435 / 11.060 |
| Same-tick renderer saving fresh / replay, ms | — | 6.698 / 6.549 |
| Compatibility vertex loads | 936.0 | 45.7 |
| Native / culled / compatibility terrain cells | 0 / 0 / 442 | 361.6 / 59.3 / 21.1 |
| Final GE wait fresh / replay, ms | 0.086 / 0.091 | 0.086 / 0.082 |
| Native publication per fresh simulation, ms | — | 0.021 |
| ME wait and completion, ms | 2.712 | 2.704 |

The 40.03 swaps/s baseline window occurred at ticks 896–919, in the
range of the reported 42 FPS. Once terrain is native, scenery and
actors dominate the slowest window at 7.83 ms of frontend time.
Backdrop and HUD take 2.38 ms and effects and shots take 1.63 ms.
Native terrain itself takes about 1.85 ms including the remainder of
the Ground source span. The most expensive scenery and actors
presentations reach 9.09 ms. Both arms played 1,133 blocks during the
full 520–1079 capture. All 35 sampled output blocks in each arm
contained nonzero PCM, with zero output errors and zero queue
starvations. The rare longest swap remains around 33–34 ms.
Over the full 520–1079 capture the VBlank buffer observer saw 155
same-generation adjacent intervals in the compatibility arm and 34
with GE terrain. This is a hardware buffer-selection proxy. The swap
intervals above time the software side.

At tick 540 the captures match below the overlay. At ticks 925 and
1070, 1,207 and 978 of 125,760 pixels differ by more than one RGB565
unit in a channel. Exact transformed vertices are not required.
Match intended silhouettes, winding, texture phase, fog and depth.

## Steered GU Fast result

The alternating input reproduced the same tail on a different route.
At ticks 800–1079 the worst 30 swap intervals improved from 40.25 to
56.03 swaps/s. The run averaged 49.249 → 59.227 swaps/s and p99
improved from 27.155 to 22.340 ms. Missed presentation deadlines fell
from 100 to seven. Same-tick renderer savings were 6.589 ms fresh
and 6.524 ms on 177 common replays. All 280 common fresh simulation
signatures matched. Both arms had zero ME errors and queue
starvations. All 35 sampled blocks in each arm contained nonzero PCM.
The core and wings still use their original diagonal and winding.

## Steered GU Accurate result

The shared lighting preference originally kept all terrain on the
compatibility path in Accurate. The first pair verified that fallback.
The corrected pair uses the fitted directional-light path for
Titania terrain specifically. Other geometry still follows the
existing Accurate lighting policy.

| Ticks 800–1079 | Compatibility | GE terrain |
| --- | ---: | ---: |
| Software swaps/s | 40.789 | 53.950 |
| Worst 30 swap intervals, swaps/s | 35.33 | 44.94 |
| Swap interval p95 / p99, ms | 29.349 / 32.235 | 23.605 / 25.354 |
| Missed presentation deadlines | 179 | 56 |
| Terrain frontend fresh / replay, ms | 7.375 / 7.338 | 1.739 / 1.688 |
| Same-tick renderer saving fresh / replay, ms | — | 5.506 / 5.645 |
| ME wait and completion, ms | 2.731 | 2.734 |

All 280 fresh simulation signatures matched, and 91 replays paired.
The matched interpolation samples at ticks 925, 1060 and 1070
preserved the silhouette, occlusion, texture phase and visible fog.
At 1060 and 1070, one and 54 of 125,760 pixels below the overlay
differed by more than one RGB565 unit in any channel. At 925 the
count was 2,204, with the terrain seam and depth ordering intact.
The tick 1040 pair used different interpolation phases. Both arms
played 1,134 blocks with no output errors or queue starvation in
the timed fixture.

## Audio Off and display regressions

The steered Audio Off control reported mode 0, zero submitted and
played blocks, and an available idle ME. It saved 1.683 ms in the
frontend at 280 matched fresh ticks against steered Async
compatibility. Average swaps rose from 49.25 to 54.15/s, with a
worst 30-swap window of 44.09/s and 55 missed deadlines. The guard
and strips delivered a much larger improvement with Async active.

```sh
bash experiments/frame-pacing/run.sh ge-wide-audio-off X64
bash experiments/frame-pacing/run.sh ge-wide-regression R4 R8 R32 R128
bash experiments/frame-pacing/run.sh ge-wide-accurate-native X16 W16
bash experiments/frame-pacing/run.sh ge-wide-reentry-repeat R128
bash experiments/frame-pacing/run.sh ge-wide-reentry-repeat T128
bash tests/psp/run_frame_pacing.sh
cc -Wall -Wextra -Werror -Wno-pointer-to-int-cast \
  experiments/frame-pacing/test_ownership.c -o /tmp/sf64-wide-test-vsync-ownership
/tmp/sf64-wide-test-vsync-ownership
```

The 4:3 and original-resolution GU smoke runs completed the
560-tick fixture with native terrain and active Async audio.
The PSPGL arm ran the same fixture in 16:9 with compatibility terrain.
The host scheduler/interpolation suite passed with two and three
graphics task pools. The framebuffer ownership fixture passed.
The older host task-dispatch harness needs
`PspRenderer_LockTaskInputs` stubbed to compile the current extracted
source. It passed with a temporary in-memory harness stub.

Production retains 66,760 bytes across two task pools. Only dirtied
rows are repacked and written back. An old released pool remains
readable for replay until the scheduler can reuse it. The fallback
uses game vertices while the frontend still owns the original task
inputs. The GE reads the separate published vertices through its fence.

The forced map exit and Titania re-entry reached tick 600 with
197 successful native submissions in both native attempts. The
first native run had an inactive ME despite the active Async mode
label. Its compatibility control had an active worker. The repeat
native run still had an active worker, 4,224 bytes queued and no
reported ME error when sampled after re-entry. The repeat
compatibility run also had an active worker, 6,336 bytes queued
and no reported ME error. This records an intermittent audio
symptom. The earlier preview showed the same symptom while using
widescreen compatibility terrain.

The repeat used the same PRX as the successful Accurate comparison.
In GU Fast, all 280 fresh simulation signatures matched, and the
worst neutral window improved from 41.54 to 56.71 swaps/s. The
average was 51.51 → 59.65 swaps/s and missed presentation deadlines
fell from 79 to three.

## Unified release smoke

The production EBOOT, verified helper and GU Fast/Async settings are
in `build/experiments/ge-optimisation/widescreen/unified`. The quiet
ELF links both backends and the production terrain pools. The PSPLink
smoke used `pspsh -e 'host0:/wide-release/starfox64.psp.prx'` and
`pspsh -e 'scrshot host0:/wide-release/wide-release.bmp'`. The title
screen had the FPS overlay visible. Runtime reads confirmed 16:9,
GU Fast, active Async audio, 6,336 bytes queued and no ME error.
The release was left running on the Go. Campaign performance figures
above come from the instrumented build.

The later [actor study](../actor-geometry/README.md) found that the forced
fixture entry skipped the normal mission audio spec. Nonzero PCM in a
successful block could be an effectively silent DC offset. The corrected
fixture loads Titania's audio spec. Both the PCM waveform and manual listening
confirmed sound. The earlier preview's independent ME retirement remains open.
