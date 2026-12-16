# Titania actor and scenery geometry

The standalone fixture builds the standard unified renderer with the existing
frame-pacing hooks. It uses production Titania terrain and the production
retained and AOT registries. It omits the experimental native campaign package.
The earlier GE qualification PRX used that package. Its ordered runs process
many Titania leaves before the normal Fast3D call dispatcher, which makes the
old fixture a poor control for the standard release's actor load.

## Capture on a physical PSP

Use the active PSPLink HostFS root. The fixture starts the normal Titania
mission with Titania's audio spec. The default route takes controller input
from the PSP and supplies no scripted input. Native terrain, 480 × 272,
GU Fast, Async audio, 333/166 MHz and a 60 Hz presentation target are active.
The FPS overlay stays enabled.

```sh
export PSPLINK_HOSTFS=build/experiments/ge-optimisation/hostfs
export PACE_BUILD=build/experiments/actor-geometry/unified
bash experiments/actor-geometry/build.sh
PACE_FIRST=1990 PACE_LAST=2520 bash experiments/frame-pacing/run.sh actor-geometry-release-audio D D512
python3 experiments/actor-geometry/report.py build/experiments/frame-pacing/captures/actor-geometry-release-audio/{D,D512}
```

`PACE_FIRST` and `PACE_LAST` are gameplay simulation ticks. The default
fixed window is 2400–2959. A fixed window can be at most 560 ticks. The
fixture also saves on mission exit or when the gameplay tick resets. Use
an unused capture label for each execution. The raw pacing trace, sampled
leaf table, game images, ELF symbols, runtime settings and executable
hashes are retained locally under `build/experiments/frame-pacing/captures/`.
The fixture saves to HostFS after the capture stops and leaves the game running.

| Option suffix bit | Behavior |
| --- | --- |
| `512` | Sample object and leaf costs every eighth simulation tick, including available replays |
| `1024` | Alternate the analog stick using the existing steering route |
| `2048` | Keep a circular trace and save on Select + L + R or at the configured ending tick |
| `4096` | Save at the first 30-swap interval of 45 swaps/s or slower after the starting tick |
| `8192` | Refill the tank's shield in the fixture while ordinary mission objects continue to spawn |
| `16384` | Enable the fighter test in a build made with `ACTOR_FIGHTER_TRIAL=1` |
| `4` | 4:3 control |

For a manual run, use `D2048` with an ending tick beyond the desired route and
hold Select + L + R after a slowdown. `D6144` also triggers automatically. Wait
for `frame-pacing.done` before restarting. The circular trace keeps the most
recent 49,152 events. A sampled leaf table in a rolling capture covers the
whole active profiling period, including any earlier events that wrapped.
For a cost ranking at a specific slowdown, use a short fixed `D512` repeat.
The shield-assisted route is a distinct workload for travelling past an
unattended death. Record player state, shield and path progress alongside it.

## What the counters measure

The software swap rate is separate from the VBlank buffer observer. Compare
fresh and replay frontend time, list finish, GE completion and swap intervals.
Simulation task wall time includes display-list generation. Audio task and
queue waits run on a separate thread. They overlap renderer and simulation
work. A long PCM-space wait with a full queue is backpressure on audio
production. Compare the interval timing, queue state and actual signal before
using an Async capture for qualification.

The object table attributes authored DL calls by source, object ID and resolved
address. It records exclusive wall time with timed child calls removed. Setup
lists appear in object totals. It records input triangles, loaded and lit
vertices, clipped and rejected triangles, output and slot observations. The
geometry scopes include vertex handling, clipping, interpreter triangle runs
and backend copies. The transform subtotal is inside vertex handling. The
triangle runs include classification, software culling, and packing. Material,
texture, clipping and flush scopes called from those runs are removed from
that triangle subtotal. Deferred batch flushes are charged to the scope that
triggers them. Direct GU reservation writes remain in the triangle run.
AOT lists retain their overall leaf timings and real counters. The interpreter
triangle-run scope excludes AOT triangle emission.

Per-object visits count the producer entries, which can still be culled by the
game. Per-leaf calls count frontend work that actually ran. Masks describe
compatibility triangle reads of values from outside the call and observed
subsequent reads of slots written by the call. A zero mask is evidence for
that sample. The actual continuation still needs a liveness proof. Retained
rows record the existing skip or restoration decision. Wall-clock profiling
adds overhead and can include thread preemption. Use coarse captures for
speed and sampled leaf costs as ceilings on work available to remove.

The output thread samples successful PCM blocks and records peak and maximum
same-channel peak-to-peak range. Nonzero samples alone can be a small DC
offset. `pcm_signal_blocks` counts sampled blocks with a channel span of at
least 256 PCM units. This is a signal check at the output boundary. Listen
for music, effects and voice on hardware as part of a manual acceptance run.
Async error and retirement evidence stays independent of geometry data.

## PSP Go results with audible Async audio

The old fixture jumped past `Map_LevelStart_AudioSpecSetup`. Both the ordered
and standard geometry tests initially reported active Async audio, successful
output and nonzero PCM. The buffers were effectively silent. The standard
sample peaked at 45 of 32,768 and its largest same-channel span was five.
The saved PCM and live worker state showed the queue advancing with a healthy
ME, which distinguishes this fixture error from the independent worker
retirement seen in the earlier terrain preview.

The fixture now uses the normal map audio-spec setup before the jump. PSPLink
read Titania spec 2, active/requested Async 2/2 and changing waveforms on both
channels. All 17 samples in each qualified run carried signal. Both arms
played 536 successful 1,056-frame blocks with zero queue starvation or output
errors. The user confirmed audible sound on the PSP. The known intermittent
ME timeout remains open. The capture records ME retirement if it occurs.

On the standard renderer with native terrain, the coarse timing control
ran ticks 1990–2520 with 47.69 swaps/s overall and 37.82 in its
worst 30 intervals at ticks 2379–2403. The tank's shield was 35 in the slow
window and 23 by tick 2520. Path progress was 26,243–26,588 in the worst
window. Peppy's barrel-roll prompt is message 20290 in event script 21, whose
object is authored at path 25,662.9. The user reproduced about 40 FPS around
that prompt.

| Mean in the worst control window | Time |
| --- | ---: |
| Frontend, fresh / replay | 23.607 / 21.458 ms |
| Actor frontend | 11.979 ms |
| Scenery, sprite, boss and item frontend | 2.154 ms |
| Ground frontend | 1.941 ms |
| Player frontend | 2.059 ms |
| Effects and shots frontend | 2.077 ms |
| Backdrop and HUD frontend | 2.613 ms |
| Simulation task, including display-list generation | 3.112 ms |
| Display-list generation | 1.794 ms |
| GU completion wait, fresh / replay | 0.045 / 0.047 ms |
| Final submission CPU time, fresh / replay | 0.018 / 0.011 ms |
| Game audio update | 0.106 ms |
| ME wait and completion on the audio thread | 6.967 ms |

Seventeen presentation deadlines were missed. The audio queue held two or
three blocks at every dispatch in the slow window. The final GE wait measures
the tail after overlapping execution. The CPU frontend alone exceeded the
16.67 ms presentation budget. The main thread's render backpressure averaged
0.003 ms in the observed wait scopes. The roughly 25 ms waiting for PCM output
space was on the independent audio thread.

The longer audit over ticks 1990–2519 collected 67 fresh and 20 replay
samples. The focused prompt audit collected 15 fresh and four replay samples
with zero overflow and audible Async audio. Its geometry times are diagnostic ceilings.
The cost of ordinary state and texture interpretation remains after the
geometry spans have been transferred.

| Rank by timed geometry | Complete leaf time | Geometry scopes | Calls per presentation | Loaded vertices / input triangles per call |
| --- | ---: | ---: | ---: | ---: |
| Bomb body `aTi1Bomb1DL` | 2.057 ms | 1.590 ms | 6.74 | 41 / 19 |
| Granga fighter 2 `aGrangaFighter2DL` | 1.665 ms | 1.359 ms | 4.00 | 70 / 32 |
| Bridge `aTi1BridgeDL` | 0.700 ms | 0.601 ms | 3.42 | 16 / 8 |
| Bomber `aTi1BomberSkelLimb1DL` | 0.763 ms | 0.600 ms | 3.00 | 27 / 12 |
| Bomber `aTi1BomberSkelLimb2DL` | 0.686 ms | 0.558 ms | 3.00 | 38 / 22 |
| Event actor `ast_enmy_planet_seg4_gfx_58E0` | 0.593 ms | 0.489 ms | 2.11 | 69 / 26 |
| Landmine `aTi1LandmineDL` | 0.580 ms | 0.470 ms | 2.68 | 32 / 20 |
| Cactus `aTiCactusDL` | 0.672 ms | 0.435 ms | 7.21 | 3 / 1 |
| Bomb overlay `aTi1Bomb2DL` | 0.590 ms | 0.435 ms | 6.74 | 10 / 6 |

The complete exclusive list costs by class during the prompt were 6.037 ms
for event actors (object 200), 4.271 ms for time bombs (231), 0.823 ms for
cactus sprites, 0.700 ms for bridges (58) and 0.676 ms for landmines (225).
The fighter was the largest leaf across the longer window and the largest
prompt leaf within the existing combiner and texture contract. The fighter
is event type 5 and the bomber is event type
`EVID_TI_BOMBER`. Their geometry is in separate leaves under the common
object ID. The bomber animates its limb matrices and keeps the measured
limb vertices immutable. The fighter, bomb body and mine use immutable
vertices under per-instance transforms. The bomb also emits a separate
primitive-colour-driven leaf. The largest lit leaves used one effective
directional light and ambient, despite the seven encoded light slots. Bridges
and other scenery used one or two grouped directional lights. The cactus
leaf was unlit.

The largest measured leaves were unregistered in the standard build.
The historical ordered compiler qualified the fighter, landmine, bomber
limbs, cactus and bridge. The bomb's palette reference `0x0700AAF8` lacks a
resolved pixel-file dependency in that compiler. Even with coverage the
bomb body uses shade and primitive alpha (combiner 8), outside the standard
retained allowlist. It switches RGBA16 to a CI4 LUT and clears the LUT at the
end. Its late texture handling is part of the ordered contract. The cactus
uses decal RGBA (combiner 4), which the standard retained path also rejects.
Most other measured lit assets use combiner 5 (modulate shade with decal
alpha), which the shared compatibility path treats as fully opaque vertex
alpha. The already registered Arwing visited its persistent path 20 times,
fell back on viewport bounds 27 times and on combiner 8 twice in the longer
audit. The stock Arwing path restored 640 compatibility slots even though
later reads were unobserved in this sample.

No incoming or later triangle reads crossed the dominant leaf boundaries in
the sampled run. Retain the actual continuation proof and the original
slot restore when it cannot prove the last values dead. Bounds should admit
or reject whole immutable groups before dispatch. Preserve the active texture,
palette, fog and projection plus the final material and slot writes in order.

A shared immutable packet can serve each placement of a fighter and each
rigid animated limb. Use the existing interpolated modelview per draw and
reuse a supported ambient and directional-light fit. Share indices, positions,
normals and UVs across instances. Keep live texture and palette bindings in
ordered material spans. Prove outgoing slots dead at the object or span
boundary or restore only the live values. Use whole-object bounds first and
let the GE cull and transform admitted interior groups. Keep near, far,
projection and guard-band intersections on compatibility until there is
hardware evidence for a wider contract. Keep immutable packets resident
and fence any replaced or task-owned mutable geometry before reuse. This
architecture applies beyond Titania. The same Granga fighter is used by
Corneria, Titania and Macbeth event scripts.

## Same-binary Granga fighter pilot

The pilot is an isolated build with one extra immutable retained leaf. Four
instances typically use the same positions, indices, normals and UVs during
Peppy's prompt. The texture and render state stays ordered in the five
material spans. A fully opaque persistent vertex format is prepared once
because combiner 5 explicitly produces opaque vertex alpha in compatibility.
The compiled packet takes 1,728 bytes and the 70 packed GE vertices take
1,960 bytes before allocator bookkeeping.
The runtime gate requires that combiner, Fast GU, supported lighting and
material, a persistent allocation, and the original projection and depth
contract. The shared viewport capability admits a conservative four-times
side guard. Near and far crossings and unsupported states proceed through
compatibility. Normal interpolated matrices and native terrain run in both
arms. The existing caller proof skips unnecessary slot restoration, with
exact restoration on an uncertain continuation.

```sh
export PSPLINK_HOSTFS=build/experiments/ge-optimisation/hostfs
export PACE_BUILD=build/experiments/actor-geometry/fighter
ACTOR_FIGHTER_TRIAL=1 bash experiments/actor-geometry/build.sh
PACE_FIRST=2260 PACE_LAST=2520 bash experiments/frame-pacing/run.sh actor-geometry-fighter-ab D D16384
python3 experiments/actor-geometry/report.py build/experiments/frame-pacing/captures/actor-geometry-fighter-ab/{D,D16384} --ticks 2328 2452 --compare
python3 experiments/actor-geometry/report.py build/experiments/frame-pacing/captures/actor-geometry-fighter-ab/{D,D16384} --compare
PACE_FIRST=2328 PACE_LAST=2452 bash experiments/frame-pacing/run.sh actor-geometry-peppy-detail D512
PACE_FIRST=520 PACE_LAST=580 bash experiments/frame-pacing/run.sh actor-geometry-fighter-4x3 D16388
```

Message 20290 began at tick 2328 and cleared at tick 2452 in both arms. The
recorded camera/path/shield signatures matched all 260 fresh and 76 common
replays in the full window. Within the prompt, all 124 fresh and 22 common
replays matched on those signatures.

| Physical PSP Go | Compatibility | Persistent fighter |
| --- | ---: | ---: |
| Swaps/s during the prompt | 41.38 | 42.75 |
| Worst 30 swap intervals, swaps/s | 36.25 | 37.47 |
| Prompt p95 / p99 swap interval, ms | 28.719 / 30.428 | 27.783 / 29.890 |
| Missed deadlines during the prompt | 77 | 71 |
| Fighter leaf time during the prompt, ms | 1.361 | 0.981 |
| Fighter native calls per presentation during the prompt | 0 / 4 | 4 / 4 |
| Fighter compatibility vertex loads per presentation during the prompt | 280 | 29 |
| Full sweep swaps/s | 43.56 | 44.68 |

Paired frontend time fell 0.699 ms fresh and 0.651 ms replayed during the
prompt. The wider window saved 0.558 and 0.426 ms respectively. The prompt
admitted every fighter visit. Across all captured presentations it admitted
3.28 of 3.43 visits per presentation and the 0.15 remainder failed bounds.
The exact slot restore remained necessary under the proof for one of the four
prompt visits. Three were proved dead and needed no slot reload. Aggregate
leaf time includes required material operations, reserve and submission,
batch drains and any restoration. Both arms played 263 blocks, all nine
sampled blocks carried signal, and neither reported audio errors, queue
starvation or ME retirement.

The matched fresh screenshots at 2268, 2390 and 2510 had the same
interpolation alpha, flags and history span. In the 480 × 262 area below
the overlay, 1,415, 1,211 and 1,522 pixels differed by more than one RGB565
unit in at least one channel. Side-by-side inspection retains silhouettes,
occlusion and the visible radio and terrain layers in those views. The local
paired PNG files and raw RGB565 captures preserve the evidence. The test
covers one moving camera route, one fighter and three matched views.

The additional registration demonstrates an end-to-end saving with the
existing retained infrastructure. It recovers about seven tenths of a
millisecond in a window whose fresh frontend still takes about 20.4 ms,
with a separate simulation task around 3.2 ms. Treat the pilot as a bound
on what one common leaf can recover. A broader trial should first target
compatible bomber limbs and mines, then resolve the bomb's live palette
and primitive-alpha contract. Use an authored object or ordered group
boundary to amortize state and GE draws before increasing registry size.
Retain separate Accurate visual qualification and repeat across the
missions sharing the fighter before any promotion.

## Validation and local records

```sh
bash tests/psp/run_frame_pacing.sh
cc -Wall -Wextra -Werror -Wno-pointer-to-int-cast experiments/frame-pacing/test_ownership.c -o /tmp/sf64-actor-test-ownership
/tmp/sf64-actor-test-ownership
python3 tests/psp/test_native_assets.py --build build/experiments/actor-geometry/fighter --output build/experiments/actor-geometry/dispatch-test --clean --dispatch-only
python3 tests/psp/test_native_manifest.py --build build/experiments/actor-geometry/fighter --output build/experiments/actor-geometry/manifest-test
```

Both unified profiling builds passed the PSP target and pinned-layout
verification. The scheduler passed with two and three task pools, the
framebuffer ownership fixture passed, and the 168 AOT dispatch bindings and
linked manifest checks passed. The build remeasures the diagnostic code's
pinned reservations. The same-binary comparison uses one layout in both arms.
The 4:3 GU Fast intro smoke completed at 59.95 swaps/s with native terrain,
working Async audio and zero missed deadlines. The measured fighter visits
were exercised in the 16:9 runs.

The raw and generated data stay under `build/experiments/actor-geometry/`
and the named frame-pacing captures. `silent-ordered/` contains the live
snapshot from the user's inaudible run. `release-audio/` and `spec-audio/`
retain the before and after queue, mode and PCM reads. `initial-unified/`,
`pre-audio-spec/` and `initial-binary/` preserve earlier diagnostic binaries.
`unified/` is the standard-renderer fixture with normal audio-spec setup.
`fighter-measured/` preserves the hardware test binaries and `fighter/` is
the reproducible one-leaf test build. The accepted terrain release remains in
`build/experiments/ge-optimisation/widescreen/unified/`.

For a manual comparison, use 16:9 GU Fast with the FPS overlay visible.
Listen for stage music, engine effects and Peppy's voice. Match the same
route and watch the fighters during the cue and as they enter or leave the
edge of the screen. Check their silhouette, fog, texture, depth ordering
and animation alongside the FPS trace. Use 4:3 for the basic replay and
presentation regression.

The [persistent actor follow-up](persistence.md) expands the pilot through
the production retained registry and records the multi-asset comparisons.
