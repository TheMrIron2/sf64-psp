# GE-first geometry on PSP Go

The 4:3 preview passed manual acceptance. Use the
[widescreen qualification](widescreen.md) for current performance
results and the production build.

## Recovered controls

Start at `877e649f`. The branch contains the native campaign before the
audio merges (`51ed6b08`) and the audio research cleanup (`d95a37a2`).
The older Titania and Zoness source is preserved locally at
`build/experiments/native-bolse/rejected-surface-source`. The
`dynamic-surface-validation`, `dynamic-surface-whole-row-validation` and
`zoness-ge-validation` siblings contain reports, matched captures and
fixture metadata. The native campaign's active build entry is
`experiments/native-bolse/build-manual.sh`.

| Workload | Historical physical PSP evidence | Consequence |
| --- | --- | --- |
| Titania | 6.612 ms sampled terrain within 17.904 ms frontend. Per-triangle admission moved frontend to 18.283 ms. The earlier whole-row bounds saw 9,148 boundary cases and 212 culls in 9,360 samples. | Prioritise a producer stream and cheaper conservative sub-row admission. |
| Zoness | 5.166 ms sampled water within 14.185 ms frontend. 46.9% colour reuse raised frontend to 14.415 ms. Large image differences at all three comparison ticks. | Reconsider producer topology and streams. A longer-lived colour cache has poor evidence. |
| Corneria | Existing ordered native runs and ground/clip experiment removed 0.970 ms overall and 1.264 ms in the arena tail. | Use as a reference for retained draw state and ordered mixed submission. |
| Bolse | Native instances and terrain already use persistent assets. | Use as a frame-time and audio reference. A fresh scope is needed to price remaining compatibility leaves. |

## Trial budget

Titania supplies 26 ordered rows, 832 core vertices and 780 core
triangles per terrain presentation. Widescreen adds 104 vertices and 104
triangles. Interior groups can bypass Fast3D vertex loads, software
transform, lighting, projection, clipping, and both compatibility
vertex streams. Terrain deformation and collision normals stay in the
producer. Its normal-update loop also publishes the dirtied row version.
Each task pool keeps resident copies and producer-built bounds. The
first use in a pool converts 27 rows. Subsequent simulations compare
the row versions and convert only changed rows. A replay issues no vertex
publication. Warm pool rebuild counts and bytes are measured separately
from production draw generation.

The first candidate uses the current 28-byte GU lit format. Two pools
cost about 55 KiB for 36 vertex slots per row, plus bounds and metadata.
A persistent index list is compared with a direct contiguous strip.
Both use the same positions, normals, texture coefficients and group
bounds. Start with a whole-row bound, subdivide into three five-cell
groups on crossings and send unresolved groups to compatibility.
Widescreen terrain retains the compatibility path.
The final row retains an ordinary load and draw to preserve outgoing
slots. Task completion protects pool storage through the GE fence.

## Rendering and lifetime

- `Ground_801B5244` initialises the ring and generates the compatibility
  topology. `Ground_801B58AC` updates the deformation, width, row depth and
  normals as the ring advances. The Fast3D row matrix is still recorded
  with the existing row identity and resolved by frame interpolation.
- Compatibility loads go through the shared n64psp packed T&L kernels.
  Those kernels write view and clip positions, projected positions, clip
  codes and colours. The frontend resolves texture coordinates and fog,
  clips intersections, culls faces and packs surviving triangles.
  Ordinary GU draws copy the resulting vertices again into list memory.
- Native campaign packets already bypass those stages for covered static
  assets, ground and instances. The ordered renderer binds persistent
  spans, checks geometry and inherited material, and handles boundary
  clipping in a bounded planner. GE lighting supports the fitted
  directional-light path, up to two effective N64 lights and four GE
  channels. The shared frontend owns N64 state and the native draws use
  the resolved projection, fog, material and UV coefficients.
- The trial uses only the opaque 4:3 row chain. A producer-owned marker
  identifies the immutable geometry for a task pool. Admission precedes
  submission and checks the matrix/load/pop structure and material,
  viewport, lighting and list space. Original matrices and interpolation
  remain in use. Every skipped compatibility slot is overwritten before
  a compatibility draw reads it. The original final row restores all
  core slots. Wider terrain, the large flat underlay and unsupported
  state go through compatibility.
- The scheduler already protects current and previous task pools from
  reuse until acknowledgement. The GE finish fence precedes that
  acknowledgement. It can therefore read the pool's published vertex
  stream after frontend input unlock. No extra inter-thread wait is
  introduced. The index list remains resident across tasks.

## Reproduction on WSL

Build with the PSPDEV environment on PATH. If the device is already
shared, `usbipd.exe attach --wsl --auto-attach --busid 5-10` keeps it
attached across PSPLink resets. Use the actual Type B bus ID.

```sh
mkdir -p build/experiments/ge-optimisation/hostfs
(cd build/experiments/ge-optimisation/hostfs && usbhostfs_pc -v)
```

From another shell, run the three arms without touching the analog stick.
The helper defaults to the existing matching `build/psp/unified/kcall.prx`.

```sh
NATIVE_FRAME_PACING=1 NATIVE_GE_TRIAL=1 PSP_FPS_OVERLAY=1 \
  NATIVE_MANUAL_BUILD_DIR=build/experiments/ge-optimisation/baseline \
  bash experiments/native-bolse/build-manual.sh
PSPLINK_HOSTFS=build/experiments/ge-optimisation/hostfs \
  PACE_BUILD=build/experiments/ge-optimisation/baseline \
  bash experiments/frame-pacing/run.sh ge-qualification I T S Z C
PSPLINK_HOSTFS=build/experiments/ge-optimisation/hostfs \
  PACE_BUILD=build/experiments/ge-optimisation/baseline \
  bash experiments/frame-pacing/run.sh ge-guard R T G
python3 experiments/ge-optimisation/report.py build/experiments/frame-pacing/captures/ge-qualification
```

The timing report defaults to ticks 800–1079 and splits fresh and replay.
Use arguments `520 1080` for the whole window. The fixture records no
timestamps per vertex or triangle. Terrain frontend is timed once per
run and includes compatibility work, classification and native
submission. Render and swap intervals include the rest of the workload.
The GE sync bracket is CPU time waiting at the finish fence. It cannot
measure GE work that overlaps frontend interpretation. The audio queue
samples are snapshots at dispatch, alongside the existing audio task,
ME wait and output-space timings.

The `G` arm uses the 4× guard volume with a viewport scissor. The `R`
arm also bounds each outer cell independently so its full lateral
extent does not penalise the body. It first tries the 13-cell body, then
uses the original split positions inside the body for boundary cases.
Both coalesce adjacent cells with the same classification.

## Initial same-binary comparison

Physical Go, native GU Fast, Async ME audio, 333 MHz CPU and 60 Hz
presentation target. The build requests a 166 MHz bus. All 280 common
fresh signatures matched for each candidate at ticks 800–1079. Interval
percentiles are software swap intervals.

| Mean per presentation except where marked | Compatibility | Indexed groups | Direct strips |
| --- | ---: | ---: | ---: |
| Terrain frontend, fresh / replay ms | 6.249 / 6.126 | 6.798 / 6.653 | 6.739 / 6.722 |
| Full frontend, fresh / replay ms | 15.579 / 14.500 | 16.144 / 14.941 | 15.975 / 14.890 |
| Full renderer, paired fresh / replay delta ms | — | +0.553 / +0.496 | +0.392 / +0.417 |
| Compatibility vertex loads | 832.0 | 584.5 | 584.5 |
| Compatibility output vertices | 1390.3 | 1031.8 | 1031.8 |
| Native cells / culled cells / total cells | 0 / 0 / 390 | 92.6 / 49.0 / 390 | 92.6 / 49.0 / 390 |
| Native draws / GE primitive inputs | 0 / 0 | 18.5 / 555.4 | 18.5 / 222.1 |
| Native publication mean per simulation ms | — | 0.019 | 0.016 |
| Mean ME wait and completion ms | 2.772 | 2.775 | 2.775 |
| Software swaps/s | 55.025 | 54.375 | 54.502 |

The producer emitted about 122 bytes per simulation on average after
warm-up, with no replay publication. The linked pools occupy 54,664
bytes and indices occupy 180 bytes. Direct strips send 60% fewer
primitive inputs than indexed triangles for the same coverage. They also
use the same 28-byte producer layout and still visit about 18.5 draw
calls per presentation. Both arms spend more CPU time on terrain
despite eliminating compatibility loads and output. Only 23.7% of
the cells were admitted to the GE under this boundary rule. About
63.7% remained in compatibility, including the slot restoration.

Tick 540 matched below the overlay in both arms. At ticks 925 and
1070, most changed pixels were within one RGB565 unit per channel.
The indexed arm had 1,080 and 499 pixels beyond that threshold. Direct
strips had 1,720 and 712. The embedded FPS overlay was verified in the
hardware framebuffers.

## Guard-band and outer-cell comparison

The early arms mostly admitted the middle five cells of each row. PSP
GE hardware tests describe a near clipper and a side cull, with
triangles discarded if any vertex lands outside the finite screen
range. A 4× guard volume fits this viewport's screen range. A viewport
scissor prevents admitted 4:3 geometry from reaching the pillarbox.
The trial still gives unresolved near, far and extreme side crossings to
compatibility. The [PSP GE vertex pipeline notes](https://www.ppsspp.org/docs/psp-hardware/gpu/ge-vertex-pipeline/)
document the hardware bounds.

| Ticks 800–1079, native GU | Compatibility | Guarded strips | Guarded strips with separate outer cells |
| --- | ---: | ---: | ---: |
| Terrain frontend, fresh / replay ms | 6.226 / 6.113 | 2.407 / 2.327 | 1.490 / 1.389 |
| Full frontend, fresh / replay ms | 15.314 / 14.293 | 11.427 / 10.979 | 10.529 / 10.122 |
| Full renderer, paired fresh / replay delta ms | — | −3.947 / −3.869 | −4.835 / −4.809 |
| Compatibility vertex loads | 832.0 | 166.5 | 53.1 |
| Native cells | 0 | 269.9 | 307.6 |
| Native primitive inputs | 0 | 585.1 | 660.4 |
| Software swaps/s | 55.186 | 59.217 | 59.755 |

The outer-cell arm was faster despite sending more work to the GE.
It left 23.8 of 390 cells in compatibility, including the final 15,
and cut compatibility output from about 1,390 to 33.5 vertices per
presentation. The final GE wait did not increase in the paired sample.
Each arm matched all 280 common fresh simulation signatures. At tick
540 the frame matched below the overlay. At ticks 925 and 1070 the
outer-cell arm differed beyond one RGB565 unit per channel at 436 and
645 of 125,760 pixels. These captures cover a moving neutral route and
preserve the original depth and UV layout at the sampled views.

## Current reference workload ranking

1. **Titania terrain.** The current outer-cell path eliminates about
   4.8 ms of renderer wall time in the selected window. Remaining
   compatibility loads are concentrated at the boundary and final row.
2. **Zoness water.** Historical isolated water frontend of 5.166 ms.
   The current neutral window averages 10.098 ms frontend and already
   reaches 59.92 swaps/s. Measure the heavier water windows. Use
   simulation-owned positions and normals with immutable topology.
   Price cull windows, changing edge positions, scroll, lighting and
   transparency as part of the change.
3. **Ordered static runs and boundary spans.** Corneria's historical
   arena comparison saved 0.970 ms overall and 1.264 ms in its tail.
   The current neutral window averages 4.117 ms frontend and Bolse
   averages 5.805 ms in its separate reference. Census misses in heavy
   windows before extending the retained set. Keep slot consumers and
   material order explicit.
4. **Lit compatibility leaves and generated UVs or particles.** Price
   exclusive per-source workload and surviving copies first. The
   current captures do not identify a surface-sized eliminable scope
   in these domains.

## Unified steering qualification and preview

```sh
NATIVE_FRAME_PACING=1 NATIVE_GE_TRIAL=1 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 \
  NATIVE_MANUAL_BUILD_DIR=build/experiments/ge-optimisation/unified-trial \
  bash experiments/native-bolse/build-manual.sh
PSPLINK_HOSTFS=build/experiments/ge-optimisation/hostfs \
  PACE_BUILD=build/experiments/ge-optimisation/unified-trial \
  bash experiments/frame-pacing/run.sh ge-steering X W
python3 experiments/ge-optimisation/report.py build/experiments/frame-pacing/captures/ge-steering
NATIVE_GE_PREVIEW=1 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 \
  NATIVE_MANUAL_BUILD_DIR=build/experiments/ge-optimisation/unified-terrain-preview \
  bash experiments/native-bolse/build-manual.sh
make -j"$(nproc)" PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 \
  BUILD_DIR=build/experiments/ge-optimisation/unified-overlay psp
```

The two steering arms alternate analog angles beginning at tick 800 on
the same unified binary. Both reported 333/166, devkit 06060110,
60 Hz target and active Async ME audio. They shared all 280 fresh
simulation signatures. The guard-and-outer-cell path saved 4.778 ms
of paired full renderer time fresh and 4.544 ms on 236 matched
replays. Swaps rose from 55.409 to 59.758/s and p99 swap interval
fell from 24.570 to 21.563 ms. Mean audio wait and completion was
2.783 → 2.775 ms. Every ME completion in this window succeeded.
The dispatch sample saw two or three 2,112-byte blocks in both arms.
This measures CPU audio wait and sampled queue occupancy. It does not
isolate worker service or continuous output underruns.

The capture at tick 540 matched below the overlay in both fresh and
replayed frames. At 925 the fresh and replay comparisons had 2,029
and 2,252 pixels beyond one RGB565 unit per channel. At 1070 the
fresh pair had 20 such pixels. The sampled steering frames show
continuous terrain at screen edges and matching terrain/actor
occlusion. Level startup, motion and repeated PSPLink resets were
exercised. A complete mission through normal progression, audio by
ear and an Accurate visual qualification remain manual checks.

Keep the guarded outer-cell path in the quiet native-campaign preview
for acceptance. That build starts at 4:3 and 60 Hz with the FPS overlay,
and uses the candidate only in GU Fast with powered lighting. It includes
both rendering backends. Place its EBOOT, matching helper and settings
together. The settings select Async audio. The quiet binary has no
steering fixture, timing capture or terrain counters. Archive the
earlier indexed and narrow-strip runs with their captures after this
research is committed.

The quiet preview and its settings are staged in
`build/experiments/ge-optimisation/unified-terrain-preview`. The
PSPLink launch loaded the game and matching `kcall` module, and
`preview.png` shows the enabled FPS overlay. The game was left
running on the Go. The quiet smoke reached the title sequence.
For manual acceptance, play Titania through a mission transition and
re-entry, check the edge and near-plane crossings while steering,
and compare terrain seams, motion and sound in 4:3 and widescreen.
