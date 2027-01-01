# Persistent GE actor geometry

The unified renderer now uses its retained compiler and source manifest for
Granga fighter 2, both Titania bomber limbs and the landmine. Each leaf has a
single immutable indexed geometry allocation. The ordinary interpolated
modelview and effective lights supply per-instance state. Bomber animation
moves rigid limbs, so their geometry needs no per-frame upload.

The new admission contract requires GU Fast, shaded directional lighting and
combiner 5, whose vertex alpha is always opaque. It shares the ordinary GE
vertex allocation and leaves the original vertex alpha in the compatibility
packet. The same conservative near and far checks apply to the full bounds.
The existing 4× side guard applies only to the compatible full viewport.
Depth bias, unsupported fog or material, unsuitable lighting, guard crossings
and GU list-space failures use the compatibility path. The continuation proof
governs whether to restore the final slots or discard the dead outputs.

## Campaign coverage

The archived campaign package report at
`build/experiments/native-bolse/campaign-final-census/native-package-report.json`
contains 1,393 model entries, or 998 unique source leaves after folding
variants. The production retained registry had 392 leaves before this trial.
Of the campaign's 77 distinct Titania leaves, seven were already production
retained leaves. Both bomber limbs and the landmine raise that overlap to
ten. The fighter is part of the shared campaign package. A campaign entry
establishes an authored mesh and material contract. Its live setup, clipping,
texture and compatibility requirements still need the production proof.

The economically reusable pieces are the retained packet, compact indexed
spans, persistent GU stream and continuation analysis. The bridge trial adds
ordered local RGBA16 palette loads into the same span format. For CI8 the
compiler checks the linked texel extent and the highest referenced palette
index. Each span carries the palette binding and final LUT state separately
from its draw image. The backend uses the existing texture conversion and
handle lookup. The final state-only span restores LUT mode, and the palette
binding remains available to a following compatibility draw.

The campaign can also hold prepared setup, texture and model state across
ordered runs. Its larger coverage depends on the campaign scheduler,
PSAR texture and geometry packages, additional clip contracts and
specialised translucent and decal variants. The retained renderer can adopt
preparation and reuse at ordinary ordered boundaries while using the
standard frontend's state and allocator. The production manifest adds only
the measured actor leaves. The bridge stays available in the diagnostic.

## Titania playback

The physical PSP Go ran 480×272 GU Fast at 333/166 MHz and 60 Hz
presentation. The fixture follows the normal Titania audio setup and the
neutral route with normal shields. The prompt spans simulation ticks
2328–2451 inclusive. Captures start at 2260 and finish at 2520.
All switches below select leaves inside a single PRX for each pair.
Swap rates include fresh and replayed presentations. Matched CPU figures
pair tick, replay state and the gameplay signature.

| Comparison | Prompt swaps/s | Worst 30 swaps/s | Matched frontend fresh / replay | Matched renderer fresh / replay |
| --- | ---: | ---: | ---: | ---: |
| Fighter only | 42.25 → 43.55 | 36.87 → 37.68 | −0.678 / −0.671 ms | −0.644 / −0.638 ms |
| Bomber limb 1 only | 41.54 → 41.67 | 36.66 → 37.24 | −0.328 / +0.060 ms | −0.189 / +0.061 ms |
| Bomber limb 2 only | 41.54 → 41.28 | 36.66 → 37.26 | −0.054 / −0.001 ms | +0.078 / +0.102 ms |
| Landmine only | 41.54 → 41.62 | 36.66 → 37.93 | −0.211 / +0.314 ms | −0.072 / +0.328 ms |
| Four production actors | 42.25 → 44.18 | 36.87 → 38.64 | −1.016 / −0.806 ms | −1.001 / −0.865 ms |
| Four actors plus bridge, later binary | 41.54 → 43.40 | 36.66 → 38.32 | −0.978 / −0.828 ms | −0.968 / −0.820 ms |
| Bridge only, later binary | 41.54 → 41.35 | 36.66 → 36.49 | −0.003 / −0.227 ms | +0.004 / −0.207 ms |

The four production leaves moved the wider window from 43.98 to 45.92 swaps/s.
The later five-leaf trial moved it from 43.59 to 45.38 swaps/s.
The isolated limb and mine comparisons were mixed. Limb 2 and the
landmine reduced their complete leaf costs by 0.063 and 0.053 ms per
presentation. Limb 1 added 0.098 ms on its own and saved 0.038 ms with the
other trial leaves active. Use the combined comparison for the shipping
group and the isolated arms to locate work that still shifts between
geometry and batch handling.
The prompt GE wait averaged approximately 0.05 ms in both arms. Audio
remained in Async with advancing playback, variable PCM signal, zero
starvations and zero output errors in these main comparisons. The
intermittent ME retirement issue remains independent.

With the four actors enabled, the prompt averaged four admitted fighters
out of four calls and three out of three for each bomber limb. Landmines
averaged 2.36 admissions out of 2.77 calls, with the remaining 0.41 crossing
the bound. Their combined leaf time fell from 2.995 to 2.366 ms per
presentation. That arm still restored about 96 compatibility slots per
presentation across the four leaves. Conservative restoration covers
consumers the continuation scan cannot prove absent.

In the five-leaf comparison, the three images at 2268, 2390 and 2510 had
the same interpolation alpha, flags and history span. Inspection of the
capture pairs included the fighter at the cue, bridge texture and depth,
bomber pose, mines and horizon. Differences below the overlay were
10,065, 11,806 and 11,927 of 125,760 pixels. Respectively 8,864, 9,765
and 11,190 of those differed by at most one RGB565 unit per channel.
The images and contact sheet preserve the result for manual review.

## Shared mesh qualification

| Mission and ticks | GU Fast swaps/s, control → fighter | Admissions / calls per presentation | Matched fresh frontend delta |
| --- | ---: | ---: | ---: |
| Corneria 1720–2280 | 59.82 → 59.71 | 1.93 / 2.24 | −0.142 ms across 376 matching ticks |
| Macbeth 540–1100 | 42.19 → 42.23 | 1.42 / 1.50 | −0.221 ms across 253 matching ticks |

Both scenes exercised the same linked fighter asset with normal Async
audio and no PCM starvation or output errors. Corneria ran near its
presentation cap. In Macbeth the fighter leaf fell from 0.492 to 0.412 ms
per presentation while aggregate cadence stayed near 42 swaps/s.
Corneria's sampled images at 1728 and 2000 differed by one and zero pixels
below the overlay. Its control finished with 215 shields and its fighter
arm finished with 195. The first shield difference occurred at tick 2097.
The moving windows include different damage and effects after some ticks.
The fixture resets the seeded RNG, while authored enemy fire also uses
the RNG initialised from the system clock. Use matched signatures for CPU
comparisons and treat whole-window rates as playback observations.
Both unseeded compatibility controls finished with 215 shields. With
both game RNGs fixed at fixture boot, the compatibility and native arms
both finished with 195 shields and had matching signatures for all 560
fresh ticks and all 553 common replay ticks. The seeded comparison
measured a 0.031 ms reduction in fresh frontend time and 0.024 ms on
replay, with both arms near 60 swaps/s.

GU Accurate completed the Macbeth gameplay window at 40.47 swaps/s.
With the fighter switch enabled, it processed 1.49 fighter calls per
presentation through compatibility, with zero native admissions. Async
audio stayed active with variable PCM and zero output errors or starvation.
The powered GE lighting path remains a Fast qualification.
The recovered 4:3 GU Fast arm completed the same Macbeth stage window at
43.34 swaps/s with 1.24 native calls out of 1.50 per presentation and
working Async audio.

### What carries over to Macbeth

The standard GU control averaged 20.80 ms of fresh frontend time. Actors
accounted for 10.92 ms per presentation, scenery for 3.71 ms and the
ground pass for 0.66 ms. The worst 30 swap intervals ran at 35.85 swaps/s
with 23.81 ms of fresh frontend work. The mean GE completion wait was
0.08 ms. The shared fighter saves a small part of this workload. A
producer-owned ground strip would address only the measured ground pass
in this window. Terrain bumps are authored scenery meshes and show up
under object processing.

The historical ordered campaign already compiled 156 distinct local
Macbeth leaves. The production retained registry includes eight of
them. Against the linked Macbeth asset object, the current retained
compiler accepts packet structure and local material references for 154
of those 156. This preflight covers indexed geometry and local palette
bounds. Producer ownership, aliases, incoming setup, lighting, texture
generation, screen bounds and compatibility slot liveness still govern
admission. The score therefore measures the remaining coverage gap,
with no implication that all 154 should be registered.

The campaign census also identifies the terrain bump, tower bottom,
train running gear and laser turret in the early rail section. Retained
preflight accepts the bump, tower bottom and running gear. It now also
accepts the turret and track lists that load RGBA16 palettes before
enabling the LUT. Fast3D palette loading selects an image independently
of LUT mode. The ordered compiler can validate LUT mode at the indexed
draw, which shares the bridge contract with these lists.

The standard renderer's new leaf audit sampled 76 presentations across
ticks 540–1100. The boulder car class led at 5.865 ms of exclusive list
time per sample, followed by the cannon car at 2.511 ms. Both producers
visited four instances per presentation. The top reusable geometry
candidates were already measured under the same opaque lighting and
combiner conditions used by the Titania trial.

| Leaf | Calls / presentation | Full leaf / geometry time | Compatibility work per call |
| --- | ---: | ---: | ---: |
| Boulder car body `aMaBoulderCarFullDL` | 2.11 | 2.090 / 1.804 ms | 183 lit vertices, 98 triangles |
| Terrain bump `aMaTerrainBumpDL` | 10.91 | 1.478 / 1.228 ms | 11 lit vertices, 13 triangles |
| Train running gear `D_MA_60239D0` | 4.55 | 1.061 / 0.807 ms | 28 lit vertices, 16 triangles |
| Laser turret `aMaLaserTurretDL` | 1.99 | 0.897 / 0.679 ms | 39 vertices, 18 triangles |
| Tower bottom `aMaTowerBottomDL` | 2.99 | 0.885 / 0.668 ms | 32 lit vertices, 16 triangles |

These leaves were missing from production retained coverage. The turret
also visited an unlit primitive-colour setup, and the standalone boulder
used combiner 8 on some visits. Those states still require compatibility.
The boulder car body uses six indexed material spans and passes the
shared local CI8 validation. Its mesh and skeleton aliases both resolve
to the reviewed train producer. The trial uses the same opaque geometry,
state admission and slot checks as the Titania actors.

The common design is an ordered mesh program with declared live material
inputs, draw and exit state, and a geometry view with a lifetime. For
immutable leaves the view points to sealed resident vertices and indices.
For mutable surfaces the producer supplies a generation and publishes
the changed data to fenced storage, as Titania does for its rolling rows.
The same backend can apply the instance matrix, material and bounds.
Bring the campaign's setup and texture reuse into this boundary before
adding another scene scheduler. Rank benefits from equivalent windows in
multiple missions and use whole-path savings to decide which coverage to
promote.

## Memory and the remaining work

| Leaf | Immutable stream vertices / triangles / draws | Requested resident bytes |
| --- | ---: | ---: |
| Granga fighter 2 | 70 / 32 / 5 | 3,916 |
| Bomber limb 1 | 27 / 12 / 3 | 1,808 |
| Bomber limb 2 | 38 / 22 / 2 | 2,256 |
| Landmine | 32 / 20 / 3 | 2,076 |
| Bridge trial | 16 / 8 / 1 | 1,156 |

The four production leaves add 10,056 bytes of retained packets, span
programs and sealed GE streams, before allocator overhead. The richer span
representation adds 4,880 bytes across the existing registry, four bytes
per span including exit records.
The cache builds once per renderer lifetime, and the per-leaf switches
isolate dispatch cost with the same startup allocations in each arm.
Animated transforms, lights and compatibility slot state remain instance
data.

The bridge trial admitted about 1.42 of 3.31 calls per presentation in the
prompt. A further 1.89 hit the bounds fallback, and admitted calls restored
16 slots per presentation. The full bridge leaf rose from 0.554 to
0.716 ms per presentation in the five-leaf run and 0.714 ms in the
bridge-only run. The 1,024 CI8 texels reach index 125 within the linked
128-entry palette. Local palette support
therefore provides representational coverage. Bridge acceleration needs a
better way to avoid redundant work around its single draw.

## Ordered material and draw costs

The four production leaves used about 42 retained draws and 42 material
applications per prompt presentation. Compatibility still prepared some
batches more cheaply by rejecting their triangles before it needed a
texture. Persistent admission avoids the CPU triangle pipeline and runs each
admitted span through effective-state resolution and GU binding.

The phase audit sampled 17–18 prompt presentations per leaf. Times are
milliseconds per sampled presentation. The texture scope includes
frontend effective material, depth and UV resolution. The slot scope
includes both restoration and dead-slot cleanup. Instance preparation
includes admission, matrix and light preparation and continuation proof.

| Leaf | Material delta | Texture and effective state | Batch drain | Slots | GU state | Draw issue | Instance |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Granga fighter 2 | 0.039 | 0.365 | 0.004 | 0.279 | 0.321 | 0.051 | 0.137 |
| Bomber limb 1 | 0.021 | 0.131 | 0.005 | 0.109 | 0.127 | 0.022 | 0.078 |
| Bomber limb 2 | 0.019 | 0.105 | 0.003 | 0.226 | 0.093 | 0.014 | 0.093 |
| Landmine | 0.018 | 0.118 | 0.002 | 0.137 | 0.112 | 0.017 | 0.078 |
| Bridge trial | 0.006 | 0.032 | 0.057 | 0.062 | 0.025 | 0.003 | 0.041 |

Across the four actors, frontend texture and effective state plus GU state
accounted for about 1.37 ms in the sampled scopes. Slot work was about
0.75 ms and drains about 0.014 ms. The clocks include instrumentation
overhead, so these are rankings and ceilings for further savings. They
are separate from the clean same-binary timing.

An ordered object run can amortise the repeatable work by carrying prepared
texture handles and setup across its adjacent leaves, subject to the live
texture epoch, palette, addressing, blend and filter state. It can prove
slot lifetime across the same run and restore only the live exit slots.
Keep each material span in its authored order and retain draws across
texture changes. A shared fighter has five spans even with one reusable
modelview for the entire object. Each bomber limb installs its own matrix.
Promote preparation and slot proof first. The measured drain and draw
issue times provide less headroom than texture resolution, GU state and
slot restoration. Partly visible leaves and unknown continuation writers
still need the compatibility path.

## Bomb body

The body `aTi1Bomb1DL` is the largest unpromoted leaf in the prompt.
The previous prompt audit measured 2.057 ms of complete leaf time and
1.590 ms of geometry scopes per presentation. The wider control audit
measured 2.236 ms and 1.739 ms respectively. The body's first three texture
runs use RGBA16. A late run enables the RGBA16 lookup table, loads a
CI4 palette, draws the CI4 tile and exits with LUT mode disabled. The
wider control audit saw 6.59 calls per presentation, each with 41 lit
vertices and 19 triangles.

The unresolved word `0x0700AAF8` is 32 bytes into
`aTi1BombTex` at segment 7 offset `0xAAD8`. The uncompressed US
segment bytes match the extracted CI4 texture at that location. The
8×8 tile uses indices 0–4. The authored palette span overlaps the
texture bytes and its byte order matters when read as RGBA16. The
separately named `aTi1BombTexTLUT` belongs to `aTi1Bomb2DL`.
In the unified PSP link the segment's ROM start and end have the same
address. The raw display-list word has no relocation to the separately
linked `aTi1BombTex + 32`. The retained compiler rejects that unresolved
pointer.

Combiner 8 applies primitive RGB to lit shade and primitive alpha to
texture alpha through the second cycle. The actual bomb-body caller sets
primitive RGBA to opaque white, so an exact bounded GE colour contract can
accept that live state without a per-instance vertex rewrite. General
primitive colour and alpha require their own contract and the existing
blend, texture-alpha and depth rules. The indexed run still needs verified
RGBA16 palette values from the correct CI4 bytes, valid CI4 palette-bank
and texture bounds, and the same exit state. A build-time alias can store
16 native-endian RGBA16 entries once. The existing CI4 texture preparation
can then consume the address with no per-instance palette preparation.
Compare that span with a reference that reads the US segment before
admitting the full leaf. The bomb body remains on the compatibility route.

## Reproduction and build artifacts

The scripts stage a unified PRX via PSPLink and keep the FPS overlay active.
On the connected PSP Go, `usbipd.exe attach --auto-attach --wsl --busid 5-10`
kept the Type B device attached across PSPLink resets. HostFS ran from
`build/experiments/ge-optimisation/hostfs` with `usbhostfs_pc -v`.
The runner checks the fixture's 560-tick limit before launching a fixed
window. Rolling captures can span longer intervals.

The original 4:3 Corneria arm stopped at a startup breakpoint before it
wrote gameplay data. PSPLink reported the breakpoint in
`n64psp_copy_unaligned_words`. Registers, disassembly and the module
snapshot are preserved under
`build/experiments/frame-pacing/captures/persistent-actors-corneria-bounded/J65540/`.
The PSP needed a physical restart after USB disappeared. The cause of
that startup fault remains open, alongside the separately tracked ME
retirement issue.

```sh
ACTOR_PERSISTENT_TRIAL=1 PACE_BUILD=build/experiments/actor-persistence/palette bash experiments/actor-geometry/build.sh
make -j"$(nproc)" PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR=build/experiments/actor-persistence/production psp

export PSPLINK_HOSTFS=build/experiments/ge-optimisation/hostfs
export PACE_BUILD=build/experiments/actor-persistence/palette
PACE_FIRST=2260 PACE_LAST=2520 bash experiments/frame-pacing/run.sh persistent-actors-production-titania D D2031616 D2032128 D512 D1048576
PACE_FIRST=1720 PACE_LAST=2280 PACE_TIMEOUT=110 bash experiments/frame-pacing/run.sh persistent-corneria-recovered-J-1 J
PACE_FIRST=1720 PACE_LAST=2280 PACE_TIMEOUT=110 bash experiments/frame-pacing/run.sh persistent-corneria-recovered-J65536-1 J65536
PACE_FIRST=540 PACE_LAST=1100 PACE_TIMEOUT=75 bash experiments/frame-pacing/run.sh persistent-macbeth-recovered-K-1 K
PACE_FIRST=540 PACE_LAST=1100 PACE_TIMEOUT=75 bash experiments/frame-pacing/run.sh persistent-macbeth-recovered-K65536-1 K65536
PACE_FIRST=540 PACE_LAST=1100 PACE_TIMEOUT=75 bash experiments/frame-pacing/run.sh persistent-macbeth-recovered-K65552-1 K65552
PACE_FIRST=540 PACE_LAST=1100 PACE_TIMEOUT=75 bash experiments/frame-pacing/run.sh persistent-macbeth-recovered-K65540-1 K65540
PACE_FIRST=2260 PACE_LAST=2453 PACE_TIMEOUT=115 bash experiments/frame-pacing/run.sh persistent-titania-recovered-D131072-1 D131072
PACE_FIRST=2260 PACE_LAST=2453 PACE_TIMEOUT=115 bash experiments/frame-pacing/run.sh persistent-titania-recovered-D262144-1 D262144
PACE_FIRST=2260 PACE_LAST=2453 PACE_TIMEOUT=115 bash experiments/frame-pacing/run.sh persistent-titania-recovered-D524288-1 D524288
PACE_FIRST=1720 PACE_LAST=2280 PACE_TIMEOUT=110 bash experiments/frame-pacing/run.sh persistent-corneria-repeat-control J
PACE_FIRST=540 PACE_LAST=1100 PACE_TIMEOUT=75 bash experiments/frame-pacing/run.sh persistent-macbeth-leaf-audit K512

PACE_BUILD=build/experiments/actor-persistence/seeded ACTOR_PERSISTENT_TRIAL=1 bash experiments/actor-geometry/build.sh
PACE_BUILD=build/experiments/actor-persistence/seeded PACE_FIRST=1720 PACE_LAST=2280 PACE_TIMEOUT=110 bash experiments/frame-pacing/run.sh persistent-corneria-seeded J32768 J98304
PACE_BUILD=build/experiments/actor-persistence/macbeth ACTOR_PERSISTENT_TRIAL=1 bash experiments/actor-geometry/build.sh
PACE_BUILD=build/experiments/actor-persistence/macbeth PACE_FIRST=540 PACE_LAST=1100 PACE_TIMEOUT=75 bash experiments/frame-pacing/run.sh persistent-macbeth-boulder-car K32768 K2129920

capture=build/experiments/frame-pacing/captures/persistent-actors-production-titania
python3 experiments/actor-geometry/report.py --ticks 2328 2452 --compare "$capture/D" "$capture/D2031616"
python3 experiments/actor-geometry/report.py --compare "$capture/D" "$capture/D2031616"
```

The masks assign bits 16–21 to fighter, limb 1, limb 2, landmine, bridge
and boulder car in manifest order. Bit 9 enables the sampled audit and
bit 15 fixes both RNGs during fixture startup. Masks 4 and 16 select 4:3
and Accurate. All runs above request Async audio.
Captures, image pairs, symbols, settings, log
and PRX checksums are under `build/experiments/frame-pacing/captures/`.
Generated summaries and the production and diagnostic binaries are under
`build/experiments/actor-persistence/`. The prior pilot and accepted
terrain release retain their original directories.

```sh
make -C lib/n64psp
make -C lib/n64psp inspect-psp
make -C lib/n64psp test
make -C lib/n64psp smoke-host
bash tests/psp/run_frame_pacing.sh
cc -Wall -Wextra -Werror -Wno-pointer-to-int-cast experiments/frame-pacing/test_ownership.c -o /tmp/sf64-persistent-ownership
/tmp/sf64-persistent-ownership
python3 tests/psp/test_retained_generator.py
python3 tests/psp/test_native_manifest.py --build build/experiments/actor-persistence/production --output build/experiments/actor-persistence/manifest-test
python3 tests/psp/test_native_assets.py --build build/experiments/actor-persistence/production --output build/experiments/actor-persistence/dispatch-test --clean --dispatch-only
```

The unified EBOOT and pinned-layout checks passed. The host checks above
cover LUT exit state and palette bounds, manifest and AOT dispatch, task
pacing and presentation ownership. The older all-registered
`test_retained_renderer.py` host fixture still calls the previous GU and
retained function signatures from before this trial. Its compile log is
`build/experiments/actor-persistence/retained-test.log`.

For manual qualification, listen for stage music, effects and Peppy's
voice with the FPS overlay visible. Check edge entry and exit, depth and
texture order, and bomber limb motion during the prompt. Check the first
shared fighter encounter in Corneria and Macbeth, including GU Accurate
and 4:3 GU.
