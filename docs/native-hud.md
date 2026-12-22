# Native HUD and radar on PSP

The primary target is distinct 480 × 272 selections at 60 Hz with GU Fast,
222/111 MHz, Async ME audio and queued presentation. The HUD work is on
the game task and its Fresh traversal. The game still advances HUD and
radio state at simulation cadence. See the [presentation design](presentation.md)
and [preceding census](native-effects-presentation.md#how-static-is-the-hud).

## What the original path costs

Score, shield and rings used about 0.8 ms of Fresh traversal on Macbeth
and Aquas. The Macbeth producer emitted the same HUD on 551 of 559
adjacent tick pairs, with score, lives, bombs, boost and rings unchanged
throughout that capture. The score group made ten texture finds in the
GU backend for five draws even though all ten hit. The equivalent
costs were about 0.57 ms for Macbeth message glyphs and 1.115 ms for
Bolse radar. The radar number covered four draws, 209 logical commands
and 13.72 matrices per Fresh. These are elapsed attribution measurements.

The game emits the original setup lists, texture loads and rectangles
or transformed meshes. The Fast3D frontend decodes them and the GU
backend submits the resulting batches. Fresh builds the single-view
post-world GU sublist. Same-task Replay can call it directly and skip
most of that work. The previous cross-generation trial saved 0.489 ms
of matched Fresh traversal and 0.341 ms of Replay. It still built the
original commands and compared them and their matrices, with open
questions about inherited state and mutable storage.
[Quiet HUD results](native-effects-presentation.md#reusing-static-graphics-across-simulation-ticks)

## Trial design

The [native HUD trial](../experiments/native-hud/prepare.py) builds a
unified image with independent controls for rectangles and message
glyph runs. The production renderer uses the [glyph run path](../src/psp/gfx/gfx_psp_radio_glyph.inc.c)
in single-view GU gameplay. The rectangle trial remains opt-in in the
diagnostic image. It records inline values in the existing game task.
Immutable textures and palettes are references to the original US
assets. Position, dimensions, scale, crop and mirror encode the current
rectangle. Colour, ordering and other material inputs flow through the
original setup and colour operations. The native reader applies the
rectangle through the shared viewport and GU batch code. Fast uses the
existing native sprite admission and Accurate uses the existing
coverage, filter and geometry decisions.

| Workload | What the trial submits | What stays in the game |
| --- | --- | --- |
| Score and lives | IA8 score digits, CI4 life icons, multiplier and numbers | Medal flash, digit roll, form choice and clamping |
| Bombs and boost | CI4 icons and numbers, IA8 frame, CI8 gauge segments | Bomb count and transition states, cooldown colour and fill |
| Shield | Cropped CI8 fill and IA8 frame with mirrored edge | Upgrade and damage timers, fill, scale and border colour |
| Gold rings | Original empty, full and animated meshes | Pickup, spin, sparkle and third-slot transitions |
| Radar | Window background, frame and stage-specific static indicator rectangles | Visibility, slide, bounds, contacts, heading, alarm and reverse-index draw order |
| Radio | Atlas glyph runs with a split at every non-glyph command | Portrait and box animation, text reveal, line breaks, colours and spacing |

A rectangle occupies 24 bytes in the task list. The original IA8
rectangle occupies 80 bytes, with additional palette commands for CI.
Replacing those sequences removes command construction and dispatch.
A rectangle still resolves its texture and material for the current
presentation. This is a conservative first step for the stable widgets.
A later immutable material table is worth testing if texture finds
remain the limit. Consecutive identical digits and bomb icons are the
first opportunities for sharing a binding without retaining handles
across generations.

The radio atlas already batches textures after interpreting each
character's seven-command tile load and three-command rectangle. That
is why the older atlas cut texture pressure while leaving about 279
logical commands per Macbeth draw. The trial emits one eight-byte
record per visible glyph. The renderer resolves the existing atlas
once per consecutive run, sets material once and emits the same two
GU sprite vertices per glyph. The old selection of white and yellow,
character advance and newline behaviour is shared. The final glyph's
texture image, tile and palette index remain visible to the following
commands. Without the atlas, the reader uses the original individual
texture path. The integrated path checks a previously resolved atlas
handle before using it again in the same presentation. A stale handle
reopens lookup within the existing cache. The portrait and box remain
candidates for a subsequent
trial. Their different palettes, scales and animation make them a
separate problem from the glyph stream.

The radar background is reusable across all-range missions. Its slide
and anchor still come from the current task. Bolse's outpost icon and the other all-range stage icons use
the same rectangle facility. Radar
contacts are a separate geometry workload. The existing orb shortcut
recognizes adjacent item/enemy draws, shares setup and texture
prefix, and still consumes the final N64 matrices and vertex slots.
Arwing and other markers have different shapes, materials and
colours. A follow-up should emit position, heading, scale and type
before the matrix stack work. The renderer can expand contacts using
the current radar projection, source geometry and texture UVs while
preserving bounds, order, blend and the last logical matrix. Sector Z's
alarm and Katina's saucer need their own checks. A whole-radar retained
list would miss these dynamic boundaries.

The older [empty ring row](../experiments/native-fx/rings.py) combines
three static slots and measured 0.180 ms less Fresh traversal on
Macbeth. Filled and spinning states still use the original meshes.
A direct row needs to account for the original final modelview and
vertex slots in addition to matching its nine projected vertices.
This trial leaves ring rendering on the established path. World-space
indicators and effects use their existing transforms.

## State and memory

- The producer writes bounded records to the current graphics task.
  That task owns them through traversal. The scanner consumes at most
  64 consecutive glyphs at a time and respects the renderer command
  limit. Unsupported backend, view, dimensions or coordinates go
  through the producer's compatibility call. A record replaces a
  longer sequence in the same list allocation.
- Current viewport, scissor, HUD anchoring, canvas scaling and colour
  are consumed at the original position in the list. Rectangle
  batches use the existing depth, fog, blend and filter state helpers.
  Tile changes use the same frontend state setters as ordinary
  commands. Menu and split-screen cases keep their original code.
- Additional persistent vertex and texture allocations are zero.
  GU vertices are allocated through the normal draw batch. The GE
  consumes the sublist or direct-list allocation before the existing
  finish/sync fence. Only the completed framebuffer enters the queue.
  Native packets and vertex addresses belong to that task generation.
- The original 96 KiB HUD sublist is reused under its existing epoch,
  generation, texture eviction epoch, aspect, quality and start-PC
  key. Texture scrolling can retire an entry without freeing its
  backing. A real release increments the eviction epoch. On spill,
  the saved prefix is called and the remainder streams into the
  direct list. A spilled generation is ineligible for Replay reuse.
  The trial uses the existing texture conversion, eviction and
  retirement paths. The atlas token has presentation lifetime and
  the backend validates it against the current cache entry. Replay
  retains the original GE state in the captured HUD tail.
- New tasks reflect the current values, visibility, aspect and display
  mode through game state and the existing layout markers. The task lifetime
  bounds the values and geometry. The settings boundary waits for the
  previous task and advances the presentation epoch on a display or
  quality change, including switches between 4:3 modes. The gameplay
  radio producer returns before drawing during pause and uses the
  compatibility path outside gameplay. Future persistent geometry would need a full display/layout and material
  identity, explicit immutable assets, retirement after the last GE
  consumer and a fallback for every unsupported input. Equal commands
  alone are insufficient to establish equal pixels.

## Matched hardware results

The corrected trial PRX is `3e78be148d708` (SHA-256 prefix). Timing
uses the physical PSP Go at 222/111 MHz, Fast widescreen, Async ME
audio and the queued presentation path. Independent image runs use
333/166 MHz. The earlier packet dispatch checked the wrong no-op
opcode for these private command tags. Its HUD was missing in the
framebuffer, so those captures supply no performance or visual result.

| Macbeth ticks 540–1099 | Control | Rectangles and glyphs |
| --- | ---: | ---: |
| Distinct selections/s | 57.04 | 57.31 |
| Repeated adjacent refreshes | 54 / 1,116 | 49 / 1,118 |
| Missed presentation deadlines | 55 | 49 |
| Worst 30 selections/s | 42.81 | 41.82 |
| Mean simulation / list generation, ms | 5.040 / 2.653 | 5.004 / 2.640 |
| Matched Fresh traversal, ms (558 pairs) | 15.341 | 15.158 |
| Matched Replay traversal, ms (474 pairs) | 11.179 | 11.044 |
| Matched simulation start to Fresh ready, ms | 20.930 | 20.733 |
| Matched Fresh / Replay final GE wait, ms | 0.182 / 0.173 | 0.188 / 0.175 |

Both arms recorded zero simulation and submission misses. The Fresh
backdrop and HUD bucket fell from 2.802 to 2.454 ms, while matched
objects cost 0.156 ms more in the trial. The trial improved average
readiness and deadline misses in this pair. Its worst display window
got slower. This is a small system-level change and neither arm
sustained 60 selections/s.

Eight matched Fast widescreen images (three Fresh and five Replay)
and five matched 4:3 Accurate images (three Fresh and two Replay)
were pixel-identical below the FPS overlay. Six unmatched 4:3
observations are excluded. Both Accurate arms had black borders
below the overlay. The image window covers Macbeth's damage and
radio reveal sequence. The historical stable capture leaves the
life count and many other widgets constant.

| Bolse ticks 600–899 | Control | Rectangles |
| --- | ---: | ---: |
| Distinct selections/s | 58.44 | 58.64 |
| Repeated adjacent refreshes | 15 / 599 | 13 / 599 |
| Missed presentation deadlines | 14 | 12 |
| Worst 30 selections/s | 44.95 | 46.09 |
| Mean simulation / list generation, ms | 7.426 / 2.401 | 7.349 / 2.351 |
| Matched Fresh traversal, ms (300 pairs) | 9.771 | 9.586 |
| Matched Replay traversal, ms (282 pairs) | 5.457 | 5.506 |
| Matched simulation start to Fresh ready, ms | 17.640 | 17.392 |
| Matched Fresh / Replay final GE wait, ms | 0.197 / 0.223 | 0.204 / 0.230 |

All five Fast widescreen Fresh images matched below the overlay at
333/166 MHz. The contact geometry stayed on the original path.
Both Macbeth and Bolse timing pairs had zero dropped records,
simulation or submission misses, ME errors, audio errors and
starvation. There is no listening-quality claim from counters.

| Aquas ticks 3740–3890 | Control | Rectangles and glyphs |
| --- | ---: | ---: |
| Distinct selections/s | 37.96 | 38.01 |
| Repeated adjacent refreshes | 165 / 450 | 165 / 451 |
| Missed presentation deadlines | 166 | 165 |
| Worst 30 selections/s | 30.48 | 30.48 |
| Mean simulation / list generation, ms | 12.915 / 5.966 | 12.864 / 5.919 |
| Matched Fresh traversal, ms (129 pairs) | 20.511 | 20.329 |
| Matched Replay traversal, ms (100 pairs) | 14.864 | 14.871 |
| Matched simulation start to Fresh ready, ms | 34.358 | 34.139 |
| Matched Fresh / Replay final GE wait, ms | 0.167 / 0.158 | 0.166 / 0.164 |

Aquas kept its three-VI simulation cadence. Both arms had zero
simulation or submission misses, ME and output errors, starvation
and drops. Both ran at about 38 selections/s. The frontend saving
is too small to change the worst Aquas window in this pair.

### Targeted attribution

The attribution image `4da2738549f9` adds boundaries only around
the five HUD groups and radio message text. These counters record
elapsed scope time and logical work. Deferred batches can appear in
the following scope, so a zero draw count inside the glyph scope
can describe a pending atlas batch. Use the timing image for
cadence. This table averages 42 Macbeth Fresh samples at ticks
724–765 in each arm.

| Scope | Control → trial time, ms | Logical commands | Matrices | GU texture finds |
| --- | ---: | ---: | ---: | ---: |
| Message glyphs | 0.723 → 0.112 | 262.05 → 32.40 | 0 → 0 | 1 → 1 |
| Score, shield and rings | 1.049 → 0.938 | 185 → 122 | 7 → 7 | 10 → 10 |
| Lives | 0.325 → 0.255 | 60 → 18 | 0 → 0 | 3 → 3 |
| Bombs | 0.218 → 0.163 | 59 → 17 | 0 → 0 | 3 → 3 |
| Boost | 0.168 → 0.133 | 48 → 26 | 0 → 0 | 2 → 2 |

The glyph path eliminates repeated material submission in addition
to the commands. Rectangle compaction consistently shrinks the
producer stream, with about 0.27 ms total scoped Fresh saving on
these widgets. The same GU draws and texture finds remain. On Bolse the radar region fell from 1.128 to
1.091 ms. Its logical commands fell from 209.48 to 173.48, with the
same 13.72 matrices, four draws and 7.86 texture finds. The radar
background alone leaves the contact transforms as the dominant
remaining opportunity. The rectangle path is kept experimental until release-layout and
dynamic-state coverage are established. Native radar marker geometry
and a semantic ring renderer remain open.

The changing-value image `2da4438d178d` produced three matching Fast
widescreen Fresh frames at ticks 732, 766 and 798. These samples cover
scripted score, lives, bomb, boost and ring changes. The test increments
the ring count through the original pickup and animation logic. The
rectangle trial leaves those state transitions and their geometry
in the game. This is coverage of three sampled phases.

The PSPGL arm ran Macbeth through tick 579 in the unified trial with
both native bits set. The active renderer reported PSPGL, played 40
audio blocks and reported zero drops, audio errors, starvation and
ME errors. The saved frame at tick 560 shows the gauges, rings,
portrait and radio text. The experiment with an empty staged kcall
still reported an active ME on this device. The fallback verification uses a separate
image that injects the ordinary ME boot failure before the core starts.
The resulting GU Fast widescreen capture (`b7dffcf5153f`) kept the ME
inactive throughout the Macbeth window. Allegrex submitted 45 audio
blocks and played 43 with zero drops, errors and starvation. Two
matched Fresh frames agree below the overlay with the ME-active
trial. The third Fresh frame has a different interpolation sample
and is excluded.

### Integrated glyph validation

The focused image `b132f7d1f39e` isolates the production glyph code.
All three matched Fresh frames at ticks 732, 745 and 756 were
pixel-identical below the overlay in Fast widescreen. The corresponding
three 4:3 Accurate frames also matched and retained black borders.
The built-in pause return suppresses the gameplay radio draw before
glyph recording. Menu, ending and split-screen cases use the
compatibility emission. Interactive pause/resume and in-process
mission transitions remain in the hardware checklist.

| Macbeth ticks 540–1099, integrated glyphs alone | Control | Native glyphs |
| --- | ---: | ---: |
| Distinct selections/s | 57.21 | 57.58 |
| Repeated adjacent refreshes | 51 / 1,118 | 44 / 1,118 |
| Missed presentation deadlines | 51 | 44 |
| Worst 30 selections/s | 40.87 | 41.82 |
| Mean simulation / list generation, ms | 5.110 / 2.691 | 5.109 / 2.723 |
| Matched Fresh traversal, ms (560 pairs) | 15.245 | 14.843 |
| Matched Replay traversal, ms (487 pairs) | 10.929 | 11.213 |
| Matched simulation start to Fresh ready, ms | 20.912 | 20.503 |
| Matched Fresh / Replay final GE wait, ms | 0.191 / 0.166 | 0.185 / 0.192 |

This is a separate same-binary 222/111 MHz pair with the trial first.
The matched Fresh backdrop and HUD bucket fell from 2.802 to 2.545 ms.
Replay was slower, including 0.225 ms more in the objects bucket.
The pair had zero simulation or submission misses, ME errors, audio
errors and starvation. The standard unified PRX `9fc286f22cc6`
also launched in GU Fast and drew the opening sequence. The
release screenshot and logs are in
`build/experiments/parallel/hostfs/native-hud-release`.

## Persistent gauges

Production GU Fast draws the score, shield, rings, boost, bombs and
lives as two persistent sprite draws in single-view gameplay. The
recorder is [hud_gauges.c](../src/psp/hud_gauges.c), with hooks in
`fox_hud.c`.

The game runs its original HUD state machines and records the values
they produce. A group rebuilds its vertices only when one of those
values, the anchor or the display mode changes. All the art, including
the twelve filled ring frames, shares one 256 x 64 atlas. The renderer
binds the atlas and draws the existing vertices, with no display list
interpretation, matrices or texture lookups.

A rolling score, a moving bomb and a flashing ring keep the original
code. A group is drawn before any fallback widget so the order holds.
Accurate, PSPGL, split screen and other game states use the original
path.

### Results

Same-binary pairs on the PSP Go at 222/111 MHz, Fast widescreen, Async
ME audio and queued presentation. Bit 17 enables the production path in
the trial arm. Both arms use the native radio glyphs. The timing PRX is
`d5025e7567ff`. Macbeth ran twice in opposite orders and shows both
pairs. Zoness and Aquas ran once.

| | Macbeth | Zoness | Aquas |
| --- | ---: | ---: | ---: |
| Matched Fresh traversal saved, ms | 1.19, 1.54 | 1.48 | 1.37 |
| Simulation start to Fresh ready saved, ms | 1.29, 1.47 | 1.46 | 1.29 |
| Distinct selections/s | 56.51, 56.30 → 57.95, 57.85 | 58.06 → 58.97 | 35.86 → 37.21 |
| Missed presentation deadlines | 64, 67 → 38, 39 | 35 → 18 | 183 → 171 |
| Worst 30 selections/s | 40.87, 40.87 → 48.60, 43.85 | 47.31 → 51.36 | 28.10 → 29.48 |

The backdrop and HUD bucket supplies nearly all of the saving. Replay
already reuses the HUD sublist and changed by less than 0.1 ms. Every
run had zero simulation and submission misses, drops, ME errors, audio
errors and starvation.

The attribution PRX `9ef10a67e1fa` averages 42 Macbeth Fresh samples.

| Four gauge groups | Original | Persistent |
| --- | ---: | ---: |
| Elapsed, ms | 1.479 | 0.059 |
| Logical commands | 352 | 1 |
| Texture finds | 18 | 0 |
| Matrices | 7 | 0 |

The right group is drawn outside these scopes, so its small cost
appears in the remaining HUD scope.

### Correctness

These frames are close to the original but not identical. Moving
sprites between anchors and sharing one 8888 atlas change the final
rounding. The differences are on edge texels and are not visible at
four times magnification.

| Scene | Matched frames | Worst difference of 63 |
| --- | --- | ---: |
| Macbeth, Fast 16:9 | 3 Fresh, 5 Replay | 5 |
| Macbeth changing values, Fast 16:9 | 3 Fresh, 5 Replay | 6 |
| Macbeth shield upgrade, Fast 16:9 | 3 Fresh, 5 Replay | 6 |
| Macbeth shield upgrade, UI scaling, 16:9 | 3 Fresh, 4 Replay | 8 |
| Macbeth shield upgrade, UI scaling, 4:3 | 3 Fresh | 4 |
| Zoness, Fast 16:9 | 5 Fresh | 4 |
| Aquas, Fast 16:9 | 3 Fresh | 4 |
| Macbeth changing values, Fast 4:3 | 3 Fresh | 4 |
| Macbeth, Accurate 4:3 | 3 Fresh, original path in both arms | 0 |

A pause screenshot pair also matched, with a worst difference of 8 of
255 confined to the gauges. The scenes cover the three life icons.

The first build of the trial compared two inactive arms, because its
guard required UI scaling, which is off by default. Each capture now
writes `gauge_draws` to `frame-pacing.done`. Check that the trial arm
has a nonzero count before using a result.

### Ownership and memory

- The atlas is one 64 KiB resident allocation outside the texture
  cache, so it cannot be evicted. It is swizzled as it is built.
- It is built on the first eligible HUD frame. If the allocation fails,
  that frame and all later ones use the original path.
- Each group has two vertex buffers per task pool, since a fallback
  widget can split a group into two draws. A rebuild cannot touch
  vertices that the GE may still read.

### Other trials in this round

- Persistent score alone reduced that widget from 0.143 to 0.057 ms.
  The gauges replace it.
- Drawing the portrait as one texture reduced it from 0.307 to 0.145 ms
  and from three finds to one. The full trace showed no clear gain.
- Compact radar contacts saved 0.200 ms of matched Fresh traversal on
  Bolse in one pair, with ten identical Fresh frames. This helps
  all-range missions only.

### Still to check

Taking damage, level transitions, all-range missions, turret and
training levels and long play sessions. The remaining HUD scope costs
about 1.0 ms on Macbeth.

### Gauge reproduction

```bash
d=build/experiments/native-hud-gauges-production
python3 experiments/native-hud/gauges.py "$d"
python3 experiments/native-hud/exercise.py "$d"
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/native-hud/trial.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp
export PACE_BUILD="$d"
PACE_FIRST=724 PACE_LAST=766 bash "$runner" gauges-view K10526720 K10657792
PACE_FIRST=724 PACE_LAST=808 bash "$runner" gauges-values K11051008 K11182080
PACE_FIRST=540 PACE_LAST=1100 bash "$runner" gauges-time K1092657152 K1092788224
bash "$runner" gauges-zoness Z1092648960 Z1092780032
bash "$runner" gauges-aquas A1092780032 A1092648960
```

Bit 17 enables the gauges, bit 19 changes the values and bit 23 saves
Replay images. For the shield upgrade and UI scaling, use a separate
directory and run `states.py` instead of `exercise.py`. Bit 16 then
starts the upgrade, bit 18 enables scaling and bits 16 and 19 together
pause at tick 800. The paused run never finishes, so take a screenshot
after the runner times out.

```bash
PACE_FIRST=724 PACE_LAST=808 bash "$runner" gauges-states K10592256 K10723328
PACE_FIRST=724 PACE_LAST=808 bash "$runner" gauges-scaled K10854400 K10985472
PACE_FIRST=724 PACE_LAST=808 bash "$runner" gauges-scaled43 K2465796 K2596868
```

For attribution, use a separate directory, pass `--attribute` to
`gauges.py`, run `attribute.py` and add
`-f experiments/native-hud/attribute.mk`.

## Reproduction

Run at repository root with PSPDEV and the US assets. Use a separate
build directory for each variant. Keep the PRX, EBOOT, ELF, settings, traces and matched images under the ignored
build tree. Run each comparison arm from the same binary. The original
trial sources and the changed base files are saved in
`build/experiments/native-hud-trial/source`. Those captures start from
`21fe7697318b`. The current generator toggles the integrated glyph
path for its control arm. Rebuilding it produces a new layout.

```bash
d=build/experiments/native-hud-trial
python3 experiments/native-hud/prepare.py "$d"
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/native-hud/trial.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp
```

Generate the reattach-capable runner as described in the
[existing PSPLink procedure](../experiments/native-fx/README.md#psplink).
HostFS was `build/experiments/parallel/hostfs` and the attached Type B
device was `8-2`. Set `PSP_KCALL` to an existing working kcall PRX if the
runner's default `build/psp/unified/kcall.prx` is absent.

```bash
export PSPLINK_HOSTFS=build/experiments/parallel/hostfs
export PACE_BUILD=build/experiments/native-hud-trial
runner=build/experiments/native-fx/run.sh
PACE_FIRST=724 PACE_LAST=766 bash "$runner" hud-native-images K8429568 K11575296 K11575316 K8429588
PACE_FIRST=540 PACE_LAST=1100 bash "$runner" hud-native-time K1090560000 K1093705728
bash "$runner" hud-native-bolse B1091600384 B1090551808
bash "$runner" hud-native-bolse-view B32768 B1081344
```

Bit 20 enables rectangles and bit 21 enables glyphs. Timing arms use
bit 24 for 222/111 MHz and bit 30 to skip image copies. Image pairs use
333/166 MHz. The Accurate pair sets bit 4 for quality and bit 2 for
4:3. Seed and Replay-image options follow the existing harness.
Report timing from the full traces, and pair Fresh and Replay
traversal by tick, simulation signature and interpolation phase.
Exclude unmatched framebuffer captures. The first ten rows contain
the performance overlay.

```bash
c=build/experiments/frame-pacing/captures
python3 experiments/native-fx/images.py "$c"/hud-native-images/K{8429568,11575296}
python3 experiments/native-fx/images.py "$c"/hud-native-images/K{8429588,11575316}
python3 experiments/native-fx/images.py "$c"/hud-native-bolse-view/B{32768,1081344}
python3 experiments/parallel/analyze.py "$c"/hud-native-time/K* "$c"/hud-native-bolse/B*
python3 experiments/native-fx/paired.py "$c"/hud-native-time/K*
python3 experiments/native-fx/paired.py "$c"/hud-native-bolse/B*
```

For the focused attribution image, capture the same scopes in each
arm. Save the base attribution binary before adding the value fixture.
That fixture sets lives to 12, changes score and bomb counts, runs three
ring pickups and varies boost input during the capture window.

```bash
d=build/experiments/native-hud-attribution
python3 experiments/native-hud/prepare.py "$d"
python3 experiments/native-hud/attribute.py "$d"
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/native-hud/trial.mk -f experiments/native-hud/attribute.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp
mkdir -p "$d/metrics"
cp "$d"/{starfox64.psp.prx,starfox64.psp.elf,EBOOT.PBP} "$d/metrics/"
PACE_BUILD="$d/metrics" PACE_FIRST=724 PACE_LAST=766 bash "$runner" hud-native-attribute K1090560000 K1093705728
PACE_BUILD="$d/metrics" bash "$runner" hud-native-attribute-bolse B1090551808 B1091600384
python3 experiments/native-hud/exercise.py "$d"
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/native-hud/trial.mk -f experiments/native-hud/attribute.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp
PACE_BUILD="$d" PACE_FIRST=724 PACE_LAST=808 bash "$runner" hud-native-values K3710976 K565248
python3 experiments/native-fx/images.py "$c"/hud-native-values/K{565248,3710976}
python3 experiments/native-fx/report.py "$c"/hud-native-attribute/K* "$c"/hud-native-attribute-bolse/B*
```

For PSPGL and the additional shared-HUD workload, set `PACE_BUILD`
back to the combined trial. The capture records backend, ME
availability and audio progress.

```bash
export PACE_BUILD=build/experiments/native-hud-trial
PACE_FIRST=540 PACE_LAST=580 bash "$runner" hud-native-pspgl K3186720
bash "$runner" hud-native-aquas A1093697536 A1090551808
python3 experiments/parallel/analyze.py "$c"/hud-native-aquas/A*
python3 experiments/native-fx/paired.py "$c"/hud-native-aquas/A*
```

For an explicit ME fallback, apply the test hook to the generated
copies and build a separate image. It forces the ordinary backend
unavailable return before ME startup. The Allegrex mixer and the
native glyph renderer are exercised through the normal game path.

```bash
d=build/experiments/native-hud-final
python3 experiments/native-hud/prepare.py "$d"
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/native-hud/trial.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp
mkdir -p "$d/combined"
cp "$d"/{starfox64.psp.prx,starfox64.psp.elf,EBOOT.PBP} "$d/combined/"
python3 experiments/native-hud/me_unavailable.py "$d"
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/native-hud/trial.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp
PACE_BUILD="$d" PACE_FIRST=724 PACE_LAST=766 bash "$runner" hud-native-allegrex K3186688
python3 experiments/native-fx/images.py "$c"/hud-native-images/K11575296 "$c"/hud-native-allegrex/K3186688
```

The focused radio image uses the production renderer without the
rectangle hooks. Use it to compare the integrated path on its own.

```bash
d=build/experiments/native-hud-radio
python3 experiments/native-hud/prepare.py "$d" --glyphs-only
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/native-hud/glyphs.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp
PACE_BUILD="$d" PACE_FIRST=724 PACE_LAST=766 bash "$runner" hud-production-radio-images K2138112 K40960 K40980 K2138132
PACE_BUILD="$d" PACE_FIRST=540 PACE_LAST=1100 bash "$runner" hud-production-radio-time K1092657152 K1090560000
python3 experiments/native-fx/images.py "$c"/hud-production-radio-images/K{40960,2138112}
python3 experiments/native-fx/images.py "$c"/hud-production-radio-images/K{40980,2138132}
python3 experiments/parallel/analyze.py "$c"/hud-production-radio-time/K*
python3 experiments/native-fx/paired.py "$c"/hud-production-radio-time/K*
```

The standard build and host checks use the following commands.

```bash
make -j12 psp
sh tests/psp/run_frame_pacing.sh
python3 experiments/frame-pacing/test_scanout.py
python3 experiments/native-fx/test_rings.py
```

For the release smoke test, stage the build in its own HostFS
directory with GU Fast and Async audio. Reset and reattach before
launch if another fixture is loaded.

```bash
smoke="$PSPLINK_HOSTFS/native-hud-release"
mkdir -p "$smoke"
cp build/psp/unified/{starfox64.psp.prx,EBOOT.PBP,kcall.prx} "$smoke/"
printf '%s\n' version=2 graphics_backend=gu graphics_quality=fast audio_mode=async > "$smoke/sf64-settings.cfg"
timeout 5 pspsh -e reset > "$smoke/reset.log" 2>&1 || true
# Reattach if USB Type B returns to Shared
usbipd.exe list
timeout 15 pspsh -e './native-hud-release/starfox64.psp.prx' > "$smoke/launch.log" 2>&1
sleep 4
timeout 5 pspsh -e 'scrshot host0:/native-hud-release/boot.bmp' > "$smoke/screenshot.log" 2>&1
```

### PSP hardware checklist

1. At 222/111 MHz in GU Fast widescreen with Async ME audio, run
   Macbeth through a full radio reveal, speaker change and close.
   Exercise score roll, boost cooldown, bomb transition and shield
   flash. Listen during transitions and compare the Fresh deadline
   and worst selection window with the same-binary control.
2. On Bolse and another all-range mission, watch contact rotation,
   bounds, ordering and the radar slide. Exercise Sector Z's alarm.
   Check the empty, filled and animating ring states in a mission
   with pickups.
3. Repeat with the Accurate and 4:3 settings, pause and resume during
   radio, and transition between missions. Check HUD anchors, black
   borders, portrait and box transparency. Retest the shipping
   layout and confirm PSPGL and Allegrex audio fallback.
