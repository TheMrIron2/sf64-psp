# Retained chain

How static meshes reach the GE quickly in every level, without anyone
listing actors by hand. All timings are from the physical PSP at
222/111 MHz, GU Fast, 480 x 272 widescreen.

## Why

The Titania boss fell from 60 to about 38 FPS when his skeleton emerged.
Only 12 of his 35 limbs were in the retained mesh registry. The CPU
transformed, lit and clipped the rest on every presentation. Those limbs
also stopped Replay from reusing the Fresh list, so they were paid for
twice. The skinned path was no help because it is written for each actor.

## What changed

- **One loop.** [gfx_psp_retained_chain.inc.c](../src/psp/gfx/gfx_psp_retained_chain.inc.c)
  recognises a matrix followed by a retained mesh and draws every such
  pair in a tight loop. It works on the display list, so it covers any
  actor, effect or scenery.
- **A wider registry.** [native_asset_compile.py](../src/psp/gfx/native_asset_compile.py)
  now follows meshes through tables, pointers and other asset files. It
  registers 1281 meshes, up from 1199.
- **Moving vertices.** Jellyfish currents and Andross's lightning rewrite
  their vertices once per tick and are drawn many times. They are listed in
  `moved_vertices` and the game calls `PspRenderer_MeshMoved` after each
  change. The renderer rewrites the positions once and the GE draws every
  copy.
- **Lasers.** Decal colours with vertex shading are now static, which
  covers enemy lasers in every level.
- **Two colour blends.** Setups 48 and 50 blend primitive and environment
  colours but were treated as unknown. They were slow and lost their tint.
  Explosion glows and the electric arcs drawn after them use these setups.
- **4:3.** The world was labelled as a UI viewport in 4:3, which refused
  every fast path. Both are the same rectangle there.

## Finding blind spots

A mesh that misses the fast path still looks correct, so only the cost
gives it away. Scan a level for expensive ticks, then read `refused_*` in
the capture. It names each list the chain turned away and its state. Lists
marked `1000` are not in the registry at all.

## Results

Measured at 222/111 MHz, GU Fast, 480 x 272 at 16:9, Async.

| Scene | Before | After |
| --- | --- | --- |
| Titania boss, skeleton out | 38 to 40 FPS, Fresh about 22 ms | 59.9 FPS, Fresh about 11.5 ms |
| Titania boss, 4:3 | 48.6 FPS, 17.1 ms | 59.9 FPS, 7.9 ms |
| Aquas swarm, ticks 4000-4500 | 187 missed | 0 missed |
| Aquas, ticks 200-6400 | about 317 missed | 58 repeated images in about 18,600 refreshes |

That build repeated one image in the Titania fight, at tick 778, where the boss
first appears. [Building meshes ahead](#building-meshes-ahead) removed it.

The 58 in Aquas were at ticks 693, 3061-3091, 5073-5108 and 5314-5480. Later
work removed most of them, see [Aquas](#aquas).

"Missed" counted slots the scheduler dropped. "Repeated" counts refreshes
that showed the same image twice, which is stricter.

## Titania ground and mines

Land mines near the checkpoint sank into the sand on some frames. They sit
one to three units above the ground. The native terrain kept adding to its
row offset for the whole level, so near the checkpoint the vertices and the
matrix that cancels them were both tens of thousands of units. The GE keeps
about 16 bits of a coordinate, so the ground moved by around half a unit
from one tick to the next while the mines did not.

The offset now drops by 2048 units whenever it passes 1024. Forcing an extra
34000 units onto the old code sank the mines on demand, which confirms the
cause.

- **Interpolation needs its own mode.** `REBASE_Z` keeps the result with the
  current matrix because the vertices moved too. The existing wrap modes stay
  with the previous one and drew the ground 2048 units away for one frame.
- **Cost.** A rebase repacks all 26 rows in each task pool, about 2.5 ms on
  two ticks out of roughly every 140. The boss fight still repeats only the
  image at tick 778.
- Keep any long running offset small before it reaches the GE.

## Building meshes ahead

A mesh is converted for the GE the first time it is drawn. When the Titania boss
appeared, all his parts were converted in one image. That tick took 38.4 ms of
the 33.3 ms it has and missed a frame.

- **A cheaper converter.** n64psp cleared tables for 1,024 vertices several
  times for every mesh and worked out each layout twice. It now clears only what
  the mesh uses and plans the layout once.
- **Meshes built early.** The game already lists the asset files of every scene
  and setup, and Titania switches setup shortly before the boss. The mesh
  compiler turns [those lists](../src/engine/fox_load_inits.c) into a table.
  When the files change, the renderer spends up to 1 ms on each image building
  their meshes until none are left. No level or actor is named.

| Tick 778 | Whole tick ms | Fresh ms | Missed |
| --- | ---: | ---: | ---: |
| Before | 38.3 | 24.4 | 1 |
| Cheaper converter | 33.7 | 20.3 | 0 |
| Built early as well | 29.2 | 15.7 | 0 |

Titania ticks 200 to 1700 now miss nothing. Fortuna, Macbeth, Zoness, Corneria,
the title and the map still miss nothing. All of Aquas missed one frame, at tick
392. Its times match older builds and three more runs did not repeat it.

A level uses 0.3 to 0.55 MB of the 3 MB kept for meshes. Nothing is freed, so
building ahead stops at half and leaves the rest for meshes that are drawn. A
long game may reach that point. Later levels then build on first use as before.

Textures are still prepared on first use, about 2.4 ms for this boss.

## Title screen and world map

Menus tick 30 times a second, so simulation, the Fresh image and one Replay
share 33.3 ms. Both screens missed that at 222 MHz in GU Fast at 16:9.

| Scene | Before | After |
| --- | --- | --- |
| Title, PRESS START | 32.7 ms, 112 missed in 320 ticks | 26.7 ms, 0 missed |
| World map, idle | about 46 ms, 39.5 FPS | 27.2 ms, worst 30.9, 0 missed in 500 ticks |
| Prologue | not measured | 22.6 ms, 1 missed in 500 ticks |
| Briefing | not measured | 16.6 ms, 1 missed in 500 ticks |

The two misses are the first use of large pictures.

- **Title.** A leftover 4:3 projection around the scene cut off the 64 logo
  and made the chain refuse every character limb. Removing it fixed both.
- **Planets are spheres.** The CPU used to warp each 96 by 96 texture onto a
  disc every tick for 1.9 ms, but never told the texture cache, so the planets
  did not spin. A squashed sphere now samples the original texture and its
  matrix does the spinning. Nothing is repainted or uploaded.
- **Use few triangles.** Fifteen spheres of 400 triangles made the GE the
  bottleneck. Planets under about 12 pixels of radius use 144, which with the
  cloud change below took the tick from 32.5 to 26.9 ms.
- **Original lists beat merged ones.** The runtime atlases and split halves
  saved CPU transforms but kept the map out of the retained registry. The
  `ast_map` lists qualify as they are.
- **Venom's cloud** only changes every fourth frame but was decoded every
  tick. The IA8 decoder also writes whole tiles in order now.
- `automatic_sources` in `native_assets.json` lists hand written meshes that
  hold only constants.
- **PSPGL is slower on the map**, from 34 to 22 FPS, because it transforms the
  spheres on the CPU. PSPGL is a legacy backend, so this waits for its repair
  closer to release.

Editing `fox_map.c` or `fox_title.c` makes their checksums in
`native_assets.json` stale, which quietly returns twelve models to the slow
path. The build prints a warning when that happens.

The fixtures in `experiments/locked-60/scenes.h` use level 101 for the title,
102 for the map and 104 for the prologue. A start of 2 on the map opens the
briefing.

## All-range levels and large models

Every level was scanned at 222 MHz in GU Fast without input. All-range levels
usually have room for one replay in each tick, so the simulation and both
images share 33.3 ms. Fortuna and Sector Z missed frames.

- **Large models split at the camera.** A mesh whose box crossed the camera
  used to go to the CPU whole. The Great Fox cost about 7.5 ms per tick that
  way. `gfx_psp_retained_partial.inc.c` tests groups of eight triangles
  instead. Groups in view use the static vertices, groups out of view are
  dropped, and only triangles in the remaining groups are clipped. Clipping
  happens in model space and keeps the vertex format, so the GE still lights
  and fogs the result. It needs static vertices, so lit meshes in Accurate
  keep the old path.
- **Scenery positions are packed once per tick.** Each actor and shot read all
  200 scenery objects, 17.6 KB against a 16 KB data cache, to find the few
  nearby. `FOR_SCENERY360_NEAR` reads a small list of positions first. The
  original checks still decide. Fortuna's simulation went from 6.5 to 4.7 ms.
- **Opaque meshes without depth** can now be retained, which covers the ground
  in these levels. Pending triangles are always drawn first, so order holds.
- **Three backdrop copies replace six.** The count is fixed because
  interpolation pairs matrices by draw order, and a copy without a partner
  would jump for one image. The backdrop itself stays on the CPU path because
  it relies on the seam weld described in `corneria_streak_postmortem.md`.
- **Off-screen smoke** is skipped instead of ending its batch.
- Asset files may pass `&vertices[N]` to a macro without losing their place in
  the registry, which added five models.

| Level | Missed before | Missed after | Mean tick before | Mean tick after |
| --- | --- | --- | --- | --- |
| Fortuna, 2672 ticks | 161 | 6 | 27.4 ms | 21.3 ms |
| Sector Z, 1999 ticks | 19 | 0 | 20.0 ms | 17.4 ms |
| Solar, 1199 ticks | 5 | 4 | 22.8 ms | 22.4 ms |
| Venom 2, 800 ticks | not measured | 0 | | 17.3 ms |

Before this change Katina (21.6 ms) and Area 6 (16.7 ms) already missed nothing.
The misses left in Fortuna and Solar are covered under HUD and text below.

### Red models near lasers

`sceGuColor` sets the ambient, diffuse and specular material colours. Tinted
meshes such as lasers used it, and the lighting cache did not know that the
diffuse colour had changed, so every lit model drawn afterwards took on the
tint. Sector Z showed it most because its light is white. Unlit meshes only
read the ambient colour, so `sceGuAmbientColor` is enough. This was an old
fault in every level, found by comparing the Great Fox on both paths.

### Reading a profile by source

`samples.py` now also ranks the renderer's time by the part of the game that
sent the commands. Functions alone hid the Great Fox because its cost was
spread over a dozen of them.

## HUD and text

The HUD has no single hot spot. In Fortuna's combat the radio box took 1.2 ms,
the edge arrows 0.5 ms, the reticle 0.4 ms and the markers 0.2 ms of each fresh
image. The rest is spread thinly, so the changes remove work around it.

- **Simulation starts before the GE finishes.** Traversal is the last step that
  reads the tick's inputs. After it the next tick may start while the GE fills,
  and the render thread runs above the simulation so the image is still queued
  on time.
- **Speaker names are drawn as one word.** Each letter used to be a separate
  texture and rectangle. `Graphics_DisplaySmallWord` builds the word once.
- **The radio portrait is one rectangle** instead of three strips.
- **The performance counter is kept as a GE list** and rebuilt once a second.
- **Smoke quads** are built from a centre and two edges, straight into the
  vertex buffer.
- **16-bit textures have their own decoder.** Four-bit palette textures went
  through a loop costing about 118 cycles a pixel. The radio font alone took
  17.5 ms, plus 3.3 ms to build, on the first message of every level. The font
  is now built at startup. The decoder matched the old one in 137,264
  combinations of size, format, mirroring and premultiplication.

At 222 MHz in GU Fast, 16:9, without input:

| Level | Ticks | Missed before | Missed after |
| --- | --- | --- | --- |
| Fortuna | 300 to 1100 | 6 | 2 |
| Solar | 300 to 1400 | 4 | 2 |
| Aquas | 300 to 900 | 1 | 0 |

The title, map, Corneria and Sector Z were scanned with the new code and missed
nothing.

What is left:

- **Fortuna, ticks 896 and 899.** Heavy combat, bound by the CPU.
- **Solar, tick 1331.** The ship sits in the lava under several full-screen
  layers of fire. The GE finishes 5.3 ms after the CPU and 0.8 ms too late.
- **Solar, near tick 480.** The work is only 23 ms. Until a tick first takes
  more than one refresh no image is waiting in the queue, so that tick repeats
  one picture. The queue then stays one image ahead. Something in each level can
  trigger this once, and removing the font hitch only moved it.

Since the simulation now overlaps the GE wait, the fresh and simulation times in
a scan count some time twice. Compare missed frames, not sums.

## Aquas

The heaviest scenes mix a dozen fish with electric arcs. An arc draws up to ten
copies of a mesh with two triangles, each with its own matrix and draw.

- **Fish are skinned.** See [skinned actors](skinned-actors.md).
- **Copies share one draw.** Three or more small unlit meshes in a row are
  placed on the CPU and drawn once. Replay moves the vertices in place, as it
  already does with matrices.

Ticks 300 to 5120 at 222 MHz, GU Fast, 16:9, without input:

| Build | Fresh ms | Replay ms | Missed |
| --- | ---: | ---: | ---: |
| Before | 15.49 | 10.30 | 12 |
| Fish skinned | 15.01 | 10.35 | 5 |
| Copies batched, Replay draws them again | 14.75 | 10.81 | 10 |
| Copies batched, Replay moves them | 14.27 | 10.22 | 3 |

The whole level, ticks 300 to 6400, and the other levels with the final build:

| Level | Ticks | Fresh ms | Missed |
| --- | --- | ---: | ---: |
| Aquas | 300 to 6400 | 15.91 to 14.82 | 14 to 4 |
| Fortuna | 300 to 1100 | 11.84 to 11.58 | 2 to 0 |
| Macbeth | 300 to 1100 | 12.10 to 11.69 | 0 |
| Zoness | 300 to 1100 | 12.00 to 11.60 | 0 |
| Titania boss | 200 to 1700 | 11.08 to 10.64 | 1 |

Corneria, the title and the map missed nothing. Aquas still misses ticks 5074,
5079, 5080 and one near 5480.

Scan both builds back to back. The end of Aquas ran 2 to 3 ms faster in one old
scan than in any later one, on the same build and scene. Compared with that scan
the new build looked slower when it was not.

What did not work:

- **Skipping setups that change nothing.** Limbs often repeat a setup list that
  leaves the state as it was. Checking for that saved 0.2 ms on Fresh, cost
  0.3 ms on each Replay and raised missed frames from 5 to 9.
  Removing them [once per tick](display-list-tidy.md) does work.
- **Drawing batches again on Replay.** A region that cannot be reused also ends
  the run around it, so the next region is walked again too. A few arcs cost up
  to 3 ms. Anything added to the chain should be patchable.

### Boss

The two shell halves of the boss change the texture scale and use generated
coordinates, so the compiler refused them. It now accepts both and the GE
[makes the coordinates](ge-utilisation.md). At tick 6000 Fresh went from 17.30
to 13.12 ms and Replay from 18.44 to 9.28 ms. With the busy functions
[kept together](code-layout.md), ticks 300 to 6400 miss nothing.

In Fast the shell is now lit by the GE like other meshes. The scene is almost
dark, with a light of 0, 3, 5 out of 255. The CPU rounds the weakest values to
zero and the GE does not, so faces turned away are up to 10 levels of green
brighter. Accurate still lights it on the CPU.
