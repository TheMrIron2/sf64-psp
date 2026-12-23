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

The last build repeats one image in the Titania fight, at tick 778. The boss
first appears there and its first Fresh takes about 25 ms.

The 58 in Aquas are at ticks 693, 3061-3091, 5073-5108 and 5314-5480. Each
of those ticks costs a few ms more than its 50 ms.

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
