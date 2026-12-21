# Native effects and presentation at 222 MHz

The starting point is `ge-optimisation` at `33897614`, including the
local parallel research and the user's existing debug configuration.
The [presentation design](presentation.md) and [audio memory work](memory-architecture.md)
stay unchanged. See the [build commands and capture procedure](../experiments/native-fx/).
The GU Macbeth run and PSP Sculpin chain are integrated. The diagnostic switches stay in generated copies. All timings below are
from PSPLink on the physical PSP, GU Fast, Async ME audio, 222/111 MHz,
480 × 272 unless specified. The diagnostic images have different code
layouts. Compare arms within each image.

## Which simple elements cost time?

The first census brackets individual effect callbacks and shot draws in
the recorded list, and splits the two HUD regions. Durations are elapsed
microseconds per presentation, including preemption. The following tables
use milliseconds. Macbeth covers ticks 732–757 and Aquas covers 3740–3890
inclusive. Aquas uses the harness endpoint 3891, one tick beyond the
suggested window. There were 26 Fresh and 9 Replay samples for Macbeth,
151 and 96 for Aquas. A surviving Replay can have a different mix of
objects. The per-effect diagnostic breaks adjacent batches, especially
339 and 340. Use it for ranking and the independent trials for gains.

| Stage and source | Fresh visits | Logical commands | Matrices | Fresh ms | Replay ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Macbeth actors as a group | 1 | 3176 | 79.8 | 5.614 | 4.598 |
| Macbeth scenery | 2 | 984 | 20.1 | 4.249 | 3.128 |
| Macbeth 357 debris | 23.69 | 829 | 47.4 | 1.629 | 1.626 |
| Macbeth 389 electric arc | 5.46 | 392 | 39.8 | 0.932 | 1.111 |
| Macbeth 339 and 340 fire and smoke | 4.23 | 4.23 | 0 | 0.308 | 0.287 |
| Macbeth 353 enemy laser | 0.81 | 28 | 0.81 | 0.184 | 0.208 |
| Macbeth 386 and 390 | 2.46 | 2.46 | 2.46 | 0.024 | 0.013 |
| Aquas actors as a group | 1 | 5506 | 117.1 | 11.244 | 8.663 |
| Aquas scenery | 2 | 245 | 9.7 | 1.459 | 1.585 |
| Aquas 366 bubble | 37.61 | 1354 | 75.2 | 2.064 | 1.951 |
| Aquas 364 brown smoke | 22.30 | 334 | 44.6 | 1.719 | 1.052 |
| Aquas 389 electric arc | 3.81 | 266 | 27.2 | 0.685 | 0.760 |
| Aquas 373 and 390 | 4.19 | 4.19 | 4.19 | 0.042 | 0.056 |

Visits count marker spans. Effect IDs count active draw callbacks.
Logical command counts include commands credited by retained, setup and
HUD shortcuts. A zero vertex load count can mean a retained draw.
The only tagged player shots were type 0, two Fresh instances in each
mission. The shots scope also includes surrounding work in fox_display.
The native Aquas orb emitter is for 346, absent here. Bolse base arcs
use a different asset from the repeated 389 segments. Macbeth debris
already submits retained six-triangle meshes sharing a texture.

| Fresh region | Macbeth ms | Aquas ms |
| --- | ---: | ---: |
| Backdrop | 0.481 | 0.004 |
| World indicators through end of view | 0.212 | 0.025 |
| Score, shield and gold rings | 0.782 | 0.830 |
| Lives | 0.207 | 0.245 |
| Boost and bombs | 0.289 | 0.281 |
| Portrait and box excluding text | 0.314 | 0.278 |
| Radio message text | 0.568 | 0.124 |
| Other radio | 0.064 | 0.325 |
| Other HUD | 0.105 | 0.128 |
| Overlay tail including sublist boundaries | 0.174 | 0.295 |

Neither mission emitted a starfield marker. Radar had zero commands.
The score group accounted for 185 logical commands and seven matrices
per Fresh in both. The glyph atlas still has 279 commands per Macbeth
message draw. The sublist skips these inner scopes completely on sampled
Replays. The tail cost 0.128 ms on Macbeth Replay and 0.067 on Aquas.
The case for another Replay HUD cache is weak. On Fresh, examine the
score group and direct glyph emission before starfield work. Preserve
the logical font palette and tile exit state. Avoid reusing a handle
across a texture eviction.

## Macbeth retained debris

[The producer trial](../experiments/native-fx/trial.py) uses the existing
transform without its first matrix store for on-rails 357 and 389 on
Macbeth. Both immediately set scale before geometry. It folds adjacent
four-command default debris records into a single setup 29 run ending in
setup 64. Both setups specify the same state fields. The two leaves
change texture state and vertices only. Any other effect ends the run.
No mesh sorting, vertex copying or new buffer lifetime is involved.
This version is superseded by the explicit run below. The integrated
version never edits previously emitted commands.

| 540–1099, one PRX, control then trial | Control | Trial |
| --- | ---: | ---: |
| Distinct selections/s | 56.29 | 56.94 |
| Repeats / 1118 | 68 | 56 |
| Worst 30 selections/s | 39.96 | 40.87 |
| Simulation / list generation ms | 5.299 / 2.898 | 5.236 / 2.844 |
| Matched Fresh traversal / effects ms | 15.415 / 1.375 | 15.272 / 1.166 |
| Matched Replay traversal / effects ms | 11.176 / 1.025 | 11.020 / 0.880 |
| Matched simulation start to Fresh ready ms | 21.260 | 21.050 |
| Matched GE wait Fresh / Replay ms | 0.173 / 0.175 | 0.174 / 0.174 |
| Poll to first selection p99 ms | 40.933 | 41.129 |

The matched set contains 557 Fresh and 457 Replay presentations. Within
the burst, 25 matched Fresh effects scopes fell from 3.565 to 3.027 ms.
The full Fresh path fell from 26.187 to 25.267 ms, including variation
in unrelated actors. Only seven Replay pairs survived, with effects at
2.350 and 2.192 ms. The timing runs had zero simulation and submission
misses. Separate Fresh images at 732, 745 and 756 matched exactly below
the ten overlay rows, including player signature and interpolation phase.
The historical 57.58/s measurement used another layout. The within-image
gain does not establish an improvement over that build.

## Aquas triangle stream

[The emitter](../experiments/native-fx/aquas.py) writes a tag and alpha
in the scaled matrix command. The address remains in the same task's
matrix pool. Each record occupies eight bytes. The two original meshes
have identical triangle positions and UVs. They use different textures
and combiners. [The frontend](../experiments/native-fx/aquas.inc.c)
preserves order and splits on every material change, with at most 64
records per reservation. It resolves interpolation and checks bounds
against the current presentation, then emits three view-space vertices
per accepted triangle. The GE applies projection. The original texture
prefix supplies conversion, wrapping, filtering and blend inputs.
The last matrix and colour are restored and bubbles return to setup 64.
A singleton, a boundary crossing or failed reservation can use the
original mesh. The two materials stay separate. No pointer to a previous
GE vertex allocation survives a presentation.

The experimental fast path assumes these two fixed US leaves. It does
not reconstruct the final software vertex slots on a successful batch.
Check consumers, guard source changes, audit matrix matching and verify
depth and coverage at the edges before integration. Keep the compatibility
path for other cameras, backends and controller debug overrides.

| Aquas, trial then control | Control | Trial |
| --- | ---: | ---: |
| Distinct selections/s | 34.52 | 35.51 |
| Repeats | 190 / 448 | 183 / 449 |
| Worst 30 selections/s | 26.84 | 28.54 |
| Missed presentation deadlines | 193 | 185 |
| Simulation / list generation ms | 14.533 / 7.516 | 14.417 / 7.308 |
| Matched Fresh traversal / effects ms | 21.033 / 4.219 | 20.609 / 3.756 |
| Matched Replay traversal / effects ms | 15.460 / 3.611 | 15.508 / 3.457 |
| Matched start to Fresh ready ms | 36.481 | 35.838 |
| Matched GE wait Fresh / Replay ms | 0.159 / 0.167 | 0.234 / 0.323 |
| Poll to first selection p99 ms | 73.339 | 69.659 |

There were 126 matched Fresh and 86 matched Replay samples after
excluding the three capture ticks. The full runs include the copies.
The effect improvement on Replay was absorbed elsewhere. Measuring
effects alone would have overstated the gain. At 3750, 3800 and 3875,
618, 1276 and 30 scene pixels changed. Only 2, 19 and 5 respectively
exceeded two on the common channel scale. One pixel exceeded eight.
This is small enough to pursue, but cadence and interpolation still
need verification without framebuffer copies. Both runs had zero
simulation and submission misses with at least 33 ms of queued audio.

## Widescreen and 4:3

The shared ground helper adds left and right calls to each of two
Macbeth rows. Aquas can also use six floor tiles and nine water tiles
instead of two each, including a third row at z = −9000. The water and
floor switches are independent. Zoness uses a different mirrored
layout. Do not extrapolate one camera's safe omissions to another.
[Prior removal captures](parallel-rendering.md) show lost coverage on
the opening pan and at the gameplay horizon.

The independent 4:3 trial uses the original guard PRX. The only change
is side eligibility for a perspective centered policy that GU maps to
the full game viewport. This admits some retained meshes instead of
CPU clipping and lighting. It leaves the actual viewport alone.
Rechecking Macbeth's saved RGB565 pairs showed 3,313, 2,258 and 1,399
changed pixels at 548, 820 and 1090. Respectively 9, 53 and 85 exceeded
a difference of two on a common 0–63 channel scale. At 820 and 1090
seven pixels each exceeded eight, with maxima 46 and 22. The broad
differences are consistent with quantisation. The outliers require
isolating coverage, lighting and depth. Black borders alone cannot
qualify the change.

On a new Bolse pair at 222/111, 4:3 Fast, ticks 878, 889 and 895
matched exactly. Exclude 870 and 899 because the interpolation samples
differed. All ten images had black borders below the overlay.
Selections were 56.24 and 56.36/s with 37/600 and 36/602 repeats.
These are capture runs. Keep the guard independent and experimental.

### Isolating the 4:3 lighting change

The [three-arm control](../experiments/native-fx/viewport.py) at
333/166 MHz reproduced the same three Macbeth difference counts and
maxima. Arm three forces CPU lighting only on newly admitted lit
meshes. It leaves them on the retained path. All three signatures
and phases matched and borders were black.

| Tick | Changed with GE lighting | Changed with CPU lighting | Delta above 8, GE / CPU |
| --- | ---: | ---: | ---: |
| 548 | 3313 | 1267 | 0 / 0 |
| 820 | 2258 | 1866 | 7 / 16 |
| 1090 | 1399 | 1137 | 7 / 6 |

Four of seven large GE differences at 820, and three at 1090,
kept the exact same trial colour after switching lighting. At each
tick four of seven had a mutual colour match within two units in
the other image's 3 × 3 neighbourhood. The largest differences
cluster near the left edge, including x = 59. Lighting contributes
to the broad change and cannot explain all the outliers. The
compatibility path inserts vertices at clip planes and interpolates
varyings there. The wider retained acceptance sends the original
triangles to GU. Distinguishing edge coverage from depth needs a
per-draw colour and depth comparison. Keep the guard out of production.

Across 557 Fresh and 553 Replay pairs the corresponding mean
traversal times were 12.072 / 9.922 ms with the original guard,
9.381 / 7.302 with the effective viewport, and 9.949 / 7.854 with
CPU lighting on the new admissions. Most of the saving survived
the lighting control.

## Related implementations

The [Daedalus PSP renderer](https://github.com/DaedalusX64/daedalus/blob/580c0c409358db332149fc2903c610449434f8fc/Source/SysPSP/HLEGraphics/RendererPSP.cpp#L726-L747)
uses two vertices for axis-aligned screen sprites. A projected particle
with perspective clipping needs a separate treatment.
[OOT's GU submission](https://github.com/z2442/oot-PSP/blob/feb5c6ad123550c0c5b997433a3e624e589ae2da/src/port/psp/gfx/gfx_scegu.c#L42-L46)
scopes batching to backend-owned traffic.
[The Dreamcast port](https://github.com/jnmartin84/sf64-dc/blob/4ed5c8d553f056d088e9c7b26148323f2f50af03/src/gfx/gfx_pvr.c#L155-L180)
separates punch-through and translucent work into bounded buffers.
Keep the PSP's original effect order within and between materials.
[RE4's GX glue](https://github.com/bruder-grimm/re4_psp/blob/dfdac86fd864e84cd9be7631a86d62beb3f62453/port/glue/gx.c#L26-L80)
tracks deferred submission and cache traffic. The reusable part for
n64psp could be a bounded triangle writer with a matrix and UV transform.
Effect IDs, material transitions and task ownership belong here.

## Ground coverage trial

[The bounds trial](../experiments/native-fx/ground.py) tags only the
four side calls and tests each against the actual presentation matrices
using the retained classifier. Inflate the source half extents from
4000, 0, 6000 to 4001, 1, 6001. Keep all uncertain cases. A host check
using independent double precision corner distances confirmed a shared
outside plane for every rejection in 100,000 generated views.

At ticks 24–115, all 92 Fresh and 89 Replay samples rejected both
negative-Z sides and the positive-Z right side. At 724–765 all 42 Fresh
and 20 Replay samples rejected both positive-Z sides. This reversal
matters for fixed policies. Frames 32, 70, 106, 732 and 756 matched
exactly below the overlay. Tick 745 had different interpolation phases.
The interrupted gameplay control was rerun with the same PRX hash.
Mean matched ground time in microseconds, excluding capture ticks

| Window | Fresh control → test | Replay control → test |
| --- | ---: | ---: |
| Pan | 868 → 839 (89) | 859 → 823 (89) |
| Gameplay | 1153 → 976 (35) | 1179 → 1283 (15) |

Keep the test out of production. The bounds calculation overlaps work
already done when rejecting a six-vertex mesh. The small and inconsistent
net saving does not justify a new list tag or the assumption that later
triangles never read the skipped vertex slots.

## Detailed recording and submission census

The second diagnostic preserves adjacent effect runs. The following
counts are per Fresh. A retained hit counts one submitted leaf even
when it has multiple material spans. Draws count GU submissions,
including any preceding work flushed at a source boundary. Wall times
are intrusive. Use the original trials to estimate production savings.

| Macbeth ID | Instances | Recorded commands | Record ms | Walk ms | Retained / culled | Draws / triangles |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 210 boulder car | 4 | 121 | 0.671 | 2.719 | 15.31 / 14.69 | 36.92 / 317.92 |
| 212 cannon car | 4 | 68 | 0.297 | 1.620 | 18 / 0 | 28 / 160 |
| 200 event | 4 | 28.88 | 0.252 | 0.643 | 2.46 / 0.54 | 14.77 / 44.31 |
| 213 tank car | 2 | 20 | 0.059 | 0.459 | 5 / 0 | 10 / 70 |
| 218 barrier | 6 | 42.46 | 0.101 | 0.438 | 1.35 / 4.65 | 1.35 / 2.69 |
| 357 debris | 23.69 | 118.46 | 0.484 | 1.760 | 11.85 / 11.85 | 11.85 / 71.08 |
| 389 arc | 5.46 | 74.23 | 0.303 | 1.317 | 13.12 / 15.81 | 13.12 / 26.23 |

Neither car group loaded vertices through the software path. The boulder
cars incurred two GU texture creation requests per Fresh and zero on
Replay. Cannon cars used no texture lookups through the backend. The
remaining costs include matrix resolution, bounds, per-span material
checks, state transitions and GE submission. The 4.23 smoke records
per Fresh really form a single draw. The callback census split them.

The score group made ten texture lookups, all hits. It submitted five
draws with three triangles and seven sprite pairs. The lives scope
made three lookups, also hits. Message text used one lookup and the
following radio scope flushed 27.12 sprites in one draw. Texture
conversion is a poor explanation for those costs. A cross-tick HUD
test must handle changes to score colour, animated rings, shield
width, layout and the roster of matrix addresses. Preserve updates
in HUD_Score_Update, the bomb state machine and radio even if rendering
is reused. Keying only on a score or an icon count is insufficient.

| Aquas ID | Instances | Recorded commands | Record ms | Walk ms | Retained / culled | Draws / triangles |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 261 Sculpin | 10.07 | 1137.48 | 3.489 | 8.533 | 45.85 / 34.59 | 69.32 / 311.68 |
| 259 anglerfish | 2 | 322 | 1.086 | 1.470 | 2 / 22 | 2 / 10 |
| 267 | 0.84 | 88.31 | 0.325 | 0.504 | 2.05 / 2.99 | 2.56 / 25.29 |
| 200 event | 1.55 | 21.79 | 0.066 | 0.485 | 0 / 0 | 0.23 / 0.66 |
| 366 bubble | 37.61 | 263.26 | 0.900 | 1.864 | 3.70 / 33.91 | 3.90 / 9.70 |
| 364 smoke | 22.30 | 89.19 | 0.466 | 1.485 | 21.70 / 0.59 | 21.71 / 21.71 |
| 389 arc | 3.81 | 50.54 | 0.233 | 0.574 | 4.77 / 14.78 | 4.83 / 11.62 |

With 151 Fresh and 93 Replay samples, Sculpin alone accounted for
3,865 logical commands, 80.53 matrices and 7,635 GU list bytes per
Fresh. Only 1.57 vertices were loaded through the software path and
1.17 were lit there. There were 0.01 backend texture finds and zero
creates. Anglerfish contributed another 1,148 logical commands and
24 matrices for 276 GU bytes. Bubbles consumed 75.22 matrices for
871 bytes. Their draw counts can include fallback work. A discarded
retained leaf has already paid for the commands that set it up.

Replay averaged 5.574 ms for 8.20 Sculpin and 1.305 ms for two
anglerfish. Its 41.19 Sculpin draws differ substantially from Fresh.
At Aquas' three refreshes per simulation step, the target requires
one Fresh and two Replay presentations per 50.05 ms. Do not treat
missing Replays as free or add producer and consumer timings without
accounting for overlap. Compare simulation start to Fresh ready and
the two presentation costs independently.

## Explicit Macbeth run

The second build changes only the forward on-rails GU branch on
Macbeth. Each uninterrupted group of ordinary debris shares setup 29
and returns to setup 64 at the next effect or bucket end. The transform
still supplies the audio position. The scaled matrix is recorded with
the same object identity and in the original order. Interpolation groups
use identity, draw site and view, with ordering within a group.
Removing the separate unscaled load at another site does not remove a
scaled sample. Arc segments retain their individual matrix records.

| Trial then control, 540–1099 | Control | Explicit run |
| --- | ---: | ---: |
| Selected changes/s | 56.72 | 57.15 |
| Repeats / 1118 | 60 | 52 |
| Worst 30 changes/s | 40.87 | 40.87 |
| Simulation / generation ms | 5.329 / 2.940 | 5.237 / 2.876 |
| Fresh traversal / effects ms | 15.172 / 1.320 | 15.129 / 1.162 |
| Replay traversal / effects ms | 11.070 / 1.028 | 10.853 / 0.839 |
| Start to Fresh ready ms | 21.073 | 20.916 |
| GE wait Fresh / Replay ms | 0.175 / 0.168 | 0.185 / 0.175 |
| Poll to first selection p99 ms | 41.154 | 41.294 |

There were 557 Fresh and 469 Replay pairs. In the 24 matched burst
Fresh samples, effects went from 3.283 to 3.348 ms. Seven matched
burst Replays went from 2.422 to 2.359 ms. The more reliable gain
was outside the burst. Neither arm missed simulation or submission
deadlines or reported ME errors or starvation.

At 333/166, Fast widescreen matched exactly on Fresh 732, 745 and
756 and Replay 742, 743, 744, 747 and 748. Accurate 4:3 matched
exactly on Fresh 732 and Replay 742. The other captures were unpaired.
All sampled pillarbox borders were black below the overlay.
The integrated helper also checks callback identity to retain the
ordinary path for missing or replaced draws. All-range, reflections,
camera shake variants and PSPGL keep their original dispatch.

### Integrated Macbeth comparison

The final comparison gates the production helper in a new PRX. Effects
fell by 0.167 ms per matched Fresh and 0.176 per matched Replay. The
launch order was control then enabled. There were 546 Fresh and 387
Replay pairs. Timings exclude framebuffer copies.

| Ticks 540–1099 | Control | Enabled |
| --- | ---: | ---: |
| Selected changes/s | 53.40 | 54.20 |
| Repeats | 122 / 1118 | 107 / 1117 |
| Presentation misses | 122 | 108 |
| Worst 30 changes/s | 40.86 | 41.81 |
| Simulation / generation ms | 5.212 / 2.893 | 5.183 / 2.844 |
| Fresh traversal / effects ms | 16.216 / 1.280 | 15.941 / 1.113 |
| Replay traversal / effects ms | 11.671 / 1.004 | 11.157 / 0.828 |
| Start to Fresh ready ms | 21.997 | 21.677 |
| GE wait Fresh / Replay ms | 0.184 / 0.175 | 0.182 / 0.176 |
| Render to ready p99 ms | 23.279 | 22.186 |
| Poll to first selection p99 ms | 42.718 | 43.179 |

Both arms had at least 66 ms of queued audio, all 18 sampled PCM
blocks were non-silent and neither had audio errors, starvation,
simulation misses or submission misses. At 222 MHz the new image
matched exactly at 732 and 756. Tick 745 was unpaired.

The sign of the full-window effects saving survived all three builds
and both launch orders. The absolute rate did not. The last control
spent 6.777 ms on actors compared with 5.681 in the explicit trial
control. Those controls have the same Effect_DrawAll and interpreter
entry addresses, but retained dispatch moves from 0x1f6bf0 to
0x1f6c00. Other helpers also move. This is a reason to compare layouts
with identical code. It does not prove an instruction cache conflict.
The release image has yet another layout. Its frame rate cannot be
read off this table. In the 24 matched burst Fresh frames the effect
saving was 0.240 ms, while actor time varied by 1.674 ms. Only seven
burst Replay pairs survived and effects cost 0.490 ms more there.

## Sculpin chain

The US skeleton has a null root. Its child is limb 8. The next three
children are 7, 6 and 5. The sibling decals are visited on the way
back in order 1, 2, 3, 4. An early experiment treated siblings as
children. The [symbolic comparison](../experiments/native-fx/test_sculpin.py)
caught the error. Discard the entire fx-sculpin pair. Its rejected
source is retained locally under build/experiments/native-sculpin.

The corrected trial sets up 57 once for the lit chain and 60 once
for the four decals. Flashing uses 61 throughout. All eight leaves
only manipulate texture state and vertices. Setups 60 and 61 disable
lighting. The trial omits three intermediate unobserved light changes
and emits the last to preserve exit state. It keeps eight independent
poses, the matrix load order, the final graphics matrix multiply and
the death callback for each visible limb. The symbolic test uses the
actual skeleton definition and generic traversal. It compares 1,024
synthetic poses including flashing and death, substituting symbolic
matrix operations. It checks control flow and operands, leaving
floating point and raster output to the PSP.

The trial image ran the chain first and the generic traversal second.
In matched samples the object region fell by 1.471 ms Fresh and
0.928 ms Replay. This region includes all objects. The standard
Aquas pacing fixture does not split it by actor. Separate census
data establishes which actor dominates. Images 3750, 3800 and
3875 Fresh and 3811 Replay matched exactly below the overlay.
The other Replay phases did not align. At 3750 and 3800 the
rejected order had changed 970 and 1,338 pixels respectively.

| Aquas with captures | Generic | Chain |
| --- | ---: | ---: |
| Changes/s | 32.77 | 35.78 |
| Repeats | 204 / 450 | 181 / 449 |
| Presentation misses | 205 | 182 |
| Worst 30 changes/s | 23.98 | 25.69 |
| Simulation / generation ms | 13.924 / 6.789 | 13.371 / 6.398 |
| Fresh traversal / ready ms | 21.407 / 21.613 | 20.050 / 20.262 |
| Replay traversal / ready ms | 15.993 / 16.205 | 15.096 / 15.291 |
| Start to Fresh ready ms | 36.089 | 34.221 |
| GE wait Fresh / Replay ms | 0.150 / 0.145 | 0.158 / 0.141 |
| Poll to first selection p99 ms | 68.865 | 66.159 |

Matched means use 105 Fresh and 77 Replay pairs excluding every
tick with a copy in either arm. Cadence includes the copies. Audio
had at least 33 ms queued with no reported errors or starvation.
The implementation emits normal display lists for both PSP backends.
No HUD or geometry assets are duplicated.

## How static is the HUD?

The [task comparison](../experiments/native-fx/hud.py) runs after each
producer call. It compares command words exactly after representing
task-local matrix references by pool offset, then checks the matrix
contents. This deliberately conservative test estimates reuse. Equal
commands alone cannot establish equal pixels when data behind pointers
can change. Timers for a parent include probes in its children.

| Region | Macbeth changes / 559 | Bolse changes / 299 | Macbeth producer µs per call |
| --- | ---: | ---: | ---: |
| Radio | 213 | 83 | 41 |
| HUD_Draw | 8 | over capacity | 328 |
| Boost | 0 | 135 | 25 |
| Bombs | 0 | 0 | 23 |
| Score, shield and rings | 8 | 2 | 136 |
| Lives | 0 | 0 | 22 |
| Score | 0 | 0 | 19 |
| Shield gauge | 8 | 2 | 29 |
| Ring draw | 0 | 0 | 29 |
| Entire single-view tail | 222 | over capacity | — |

The 560 Macbeth ticks are 540–1099. The 300 Bolse ticks are 600–899.
The two Bolse rows exceeded the 24-matrix snapshot. All other rows
had zero overflows. Macbeth's 269 recorded HUD commands include
diagnostic markers. The score group cost 0.821 ms per Fresh to
interpret, and lives 0.255 ms. Their producer costs are much smaller.
Skipping only game-side construction would leave most of this cost.
The existing Replay path already avoids traversal of the HUD inside
the GU sublist. See the [original HUD sublist work](optimisation.md#phase-2c-pillar-2-native-ge-dynamic-floor-and-gu_call-hud-sublist-replay)
for its memory and eviction rules.

Bolse radar took 1.115 ms per Fresh for 209 logical commands, 13.72
matrices, 35.57 software vertices, 4 draws, 12 triangles, 3 sprite
pairs and 7.86 texture lookups, all hits. Dynamic radar markers should
remain separate from the stable gauge graphics. Stars took 0.371 ms
Fresh and 0.304 Replay, including the preceding flush attributed to
that scope. It covered about 138 and 136 sprite pairs in two total
draws with no backend texture finds. The backdrop cost 0.376 and
0.392 ms respectively. These captures do not support investing in a
new star renderer ahead of actors and HUD.

## Scaling beyond the burst

The longer Macbeth HUD capture also includes actor and effect markers.
The four boulder cars averaged 0.611 ms recording and 2.656 ms of
Fresh traversal, including 19.04 accepted and 8.68 culled leaves.
The four cannon cars cost 0.334 and 1.353 ms respectively. Ordinary
debris averaged 9.54 instances and 0.849 ms traversal, while arcs fell
to 0.53 instances and 0.155 ms. This changes the ranking outside the
burst. Enemy laser 353 still averaged 1.35 instances, 8.09 software
vertices, 0.55 clipped triangles and 0.266 ms. Bolse's tagged player
shot type 1 cost 0.032 ms per Fresh. Neither player shot class
justifies a new renderer on these traces.

[Macbeth_Train_Draw](../src/overlays/ovl_i5/fox_ma.c) decodes frame
zero of two animations whose entire frame data is a single zero.
The shared chassis traverses 13 limbs to reach five draws. Its
override drops two wheel lists because the game emits separate
wheel poses afterwards. The boulder support skeleton visits seven
limbs for two draws. The [fixed pose trial](../experiments/native-fx/train.py)
uses the original translations, display lists and order. It retains
backface culling on the first two chassis pieces and the last one,
disabling it on the middle pair. The two support pieces inherit culling.
The dynamic cannon callback still receives recoil and aim. The contents
of the car still respond to damage, and the flash counter still decrements
once. A blanket early return on an invisible car would lose that update.

The [host check](../experiments/native-fx/test_train.py) traces the
original callbacks on the US skeletons, checking both initial cull
states against the fixed draws. It also checks for state changes in
the leaves. Recheck these assumptions if substituting other assets.
No new retained geometry or texture storage is needed.

## Reusing static graphics across simulation ticks

[The quiet HUD trial](../experiments/native-fx/quiet.py) leaves updates
and list generation in the game. It compares up to 384 emitted commands
and 16 matrices on non-paused, on-rails Macbeth with no radio activity.
A nonzero revision travels in the task marker. The renderer can then
call its existing GE sublist on a subsequent task, adjusting the return
address relative to the current list. It keeps checks on history epoch,
quality, aspect and texture eviction, plus the same overflow fallback.

The first enabled arm ran through all 560 Fresh frames. It recorded
279 cross-generation calls, 43 repeated refreshes out of 1118,
57.63 changes/s and 40.87 in the worst window. Mean list generation
was 2.828 ms, Fresh traversal 14.412 and Replay 11.126. The combined
backdrop and HUD averaged 0.703 ms on hits versus 3.127 ms on misses.
Radio, damage and scene complexity differ between these groups.
This is **not a paired gain**. The device disconnected during the
control launch.

The prototype cannot be promoted just from hit count. It needs a
positive list of immutable inputs, a check of inherited scissor and
render state, full display-mode identity, and tests for mutable
textures that change without eviction. Current-generation Replay can
safely use data that a later task could overwrite. Sharing across
generations is a stronger requirement. A better production boundary
is the stable gauge group. Keep animated radar, radio, glare, wipes
and damage out of it. Keep the GE list and all referenced vertex data
alive through its last consumer. A small widget description could
avoid most of the comparison work as well.

[The empty ring trial](../experiments/native-fx/rings.py) attacks the
recording too. When all three slots are empty it builds a static row
for each FOV from the original three vertices. A scale of 1/50 with
integer multipliers 14 and 17 gives both slot sizes, and 200 gives
the four-unit spacing. The game emits one setup, one matrix, one
colour and one list instead of three of each. The single texture
prefix covers all nine vertices. Filled and animating slots keep
the ordinary path. The row skips no timer or score updates. A host
comparison passed 1,200 rows with a 0.00001 view-space tolerance.
Check projected pixels and the state seen by later commands on the
PSP before drawing any conclusion about performance.

## Integration and remaining work

The unified PSP build passed with the Macbeth effects and Sculpin
chain. Comparing generated manifests preserved 168 native entries
and 1,195 retained entries in order. Only reviewed source digests
changed. The frame-pacing and scanout tests, 14 retained generator
tests, and the bounds, debris, skeleton and ring checks passed.
The older retained renderer and overlay host fixtures cannot build
against current interfaces. The projection check depends on the
missing renderer fixture. See the [verification commands](../experiments/native-fx/README.md#verification).

The remaining scripted queue completed on the reconnected PSP. The
results and remaining interactive checks are recorded below. No fresh
PSPGL, Titania or Zoness run was completed in this phase.

### Hardware queue completion

The prepared queue ran on PSPLink with the existing binaries. Timing
pairs used GU Fast widescreen, Async ME audio and 222/111 MHz. Image
pairs used 333/166 MHz. All 18 arms reported zero dropped records,
ME errors, audio errors and starvation. The timing runs had no
simulation or submission misses. PRX SHA-256 prefixes were
`182d64d31ceb` for quiet, `3173bff2575b` for train,
`d6910784bc65` for Sculpin and `d8424a07b7bc` for rings. The
capture directories retain the full hashes and settings. The runner
checks each existing pair against its binary before resuming.

| Trial, control → enabled | Changes/s | Matched Fresh traversal ms | Matched Replay traversal ms | Matched start to Fresh ready ms |
| --- | ---: | ---: | ---: | ---: |
| Quiet HUD | 57.37 → 57.80 | 14.860 → 14.371 (558) | 11.186 → 10.845 (487) | 20.616 → 20.160 |
| Fixed train poses | 56.88 → 57.42 | 15.119 → 15.216 (558) | 11.149 → 10.988 (473) | 21.040 → 20.602 |
| Sculpin chain | 33.91 → 37.06 | 22.169 → 20.529 (131) | 16.417 → 15.387 (88) | 36.875 → 34.763 |
| Empty ring row | 56.94 → 57.15 | 15.142 → 14.962 (557) | 11.498 → 11.522 (473) | 20.751 → 20.602 |

The matched counts exclude framebuffer copy ticks. Selected changes/s
are from full traces, including repeat presentations. Train simulation
and list generation means were 5.358/2.912 ms versus 4.825/2.419 ms;
Fresh traversal alone does not capture this producer saving. Quiet
reuse occurred on 279 new tasks. Sculpin's worst 30 changes/s improved
from 26.84 to 30.48; it remains below the 60 FPS target.

Below the overlay, eight matched quiet images were identical. Train
had six identical Fast widescreen and six identical Accurate 4:3
images; three attempts in each mode were unpaired. Rings had eight
identical Fast widescreen and seven identical Accurate 4:3 images;
two Accurate attempts were unpaired. Unpaired images are excluded,
not counted as passes. These samples do not cover all state changes.

Retain the already integrated Sculpin chain and Macbeth run. The fixed
train pose trial merits a guarded integration proposal: its producer
saving and sampled images support it, subject to the source skeleton
assumptions and interactive shadow, seam and damage checks. The ring
row is a smaller candidate, subject to checking filled and animating
transitions and downstream state. Keep quiet HUD reuse experimental:
the gain is measurable, but the immutable inputs, inherited state,
mutable texture and cross-generation lifetime requirements above are
not established. The Aquas triangle stream remains a candidate for a
separate guarded implementation after its documented state, clipping
and interpolation audit. Keep the 4:3 guard and ground bounds trials
out of production for the reasons already recorded.

The existing unified PRX (`1d0f2fc97748` prefix) launched on the PSP
and remained loaded. A HostFS screenshot showed the opening sequence
and a 60 FPS overlay. This was a startup smoke test, not gameplay or
a test of PSPGL or ME-unavailable fallback. The documented
`scripts/psp/psplink_smoke.sh` was absent in this checkout, so the
existing PRX was launched directly; logs and the image are under
`build/experiments/psplink-smoke/` and its HostFS directory. No build
was needed for the hardware queue or smoke test.

### Hardware checklist

1. Verify the fixture seed and repeat any needed comparisons when the
   source or binary changes. The completed queue and its settings are
   retained in the local capture directories.
2. Check 222 MHz Fast widescreen on Macbeth near the opening pan,
   damage flashes and car detail switches. Verify changing radio text,
   shield damage, ring pickups and return from pause. Compare 4:3
   Accurate borders and HUD anchors. Check train shadows and seams.
3. Check Aquas as fish flash, die and leave the screen. Verify the
   searchlight, particles and camera interpolation. Follow a mission
   transition to catch reuse of stale state.
4. Smoke test the unified EBOOT with PSPGL and ME disabled, then GU
   on Titania and Zoness. Verify terrain, water and scrolling textures.
   Compare the release build separately from the diagnostic layout.

### Architectural priorities

The highest remaining cost is the repeated work surrounding accepted
and culled actor leaves. Test a conservative bound around the whole
pose at presentation time before walking the materials. Use the actual
interpolated camera and retain uncertain cases. Keep game-side callback
updates even for rejected groups. In particular, anglerfish limb 7
writes the searchlight position while alive, and the death pose supplies
debris transforms. Preserve matrix identities, exit state and audio
positions. Do not cull a simulation task solely from the Fresh camera.

For HUD, measure the stable gauges separately from radar and radio.
A compact immutable geometry description with dynamic colour, fill
and icon parameters is a better candidate for reuse than a second
full display-list cache. For particles, prioritise early rejection of
bubbles and direct emission of visible smoke. Their acceptance ratios
are almost opposite. Keep projection, texture lifetime, clipping and
frame-owned vertex reservations explicit. No experiment here requires
a different scheduler, audio queue or ME graphics worker.
