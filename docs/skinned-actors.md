# Skinned actors

Why actors dominated Aquas and Macbeth, what fixed them and what is left.
All timings are from PSPLink on the physical PSP, GU Fast, Async ME audio,
222/111 MHz, 16:9 at 480 × 272. Actor times come from the instrumented
census and are only useful for ranking. Gains come from same binary pairs.

## Diagnosis

The cost is the number of parts, not the geometry. Every limb of a
skeleton paid for a matrix, interpolation, dispatch, a bounds test,
material state and at least one draw.

| Actor, Fresh presentation | Instances | Matrices | Draws | Triangles | Frontend ms | Recording ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Aquas 261 Sculpin | 10.1 | 80.5 | 70.3 | 314 | 7.27 | 2.02 |
| Macbeth 210 boulder car | 4 | 33.3 | 42.7 | 316 | 2.70 | 0.63 |
| Macbeth 212 cannon car | 4 | 21.2 | 21.4 | 160 | 1.36 | 0.35 |

A Sculpin draw carried 4.5 triangles. Making each part cheaper gives
small returns, as the earlier chain and fixed pose trials showed.

## Solution

The GE blends up to eight bone matrices per vertex. A rigid limb is a
vertex with one full weight, so a whole actor needs one draw for each
cull and lighting state. [gfx_psp_skinned.inc.c](../src/psp/gfx/gfx_psp_skinned.inc.c)
builds each model once from the retained meshes, with every texture copied
into one atlas. Wrapped textures get a cell covering the full range of
their coordinates. The game records one command that points at consecutive
matrices, which still interpolate individually on Replay.

- Sculpin uses all eight bones and two draws, one lit and one for decals.
- Train cars use a chassis and two bogies, then a second model for the
  boulder or cannon. Fixed limbs are baked into the chassis.
- Wheels turn through 18 sets of coordinates and treads through eight
  atlas cells. The textures rewritten each tick are no longer uploaded
  for these cars.
- Aquas group fish use four bones and one draw instead of four. A fish that is
  flashing from a hit keeps its original limbs.
- One bounds test covers the actor before any other bone is resolved.

Models live in [gfx_psp_skinned_models.inc.c](../src/psp/gfx/gfx_psp_skinned_models.inc.c).
Accurate, PSPGL, hit flashes, dying Sculpins, slow trains and actors
crossing the near plane keep the original limbs.

## Results

| Capture | Changes/s | Repeats | Fresh frontend ms | Replay frontend ms | Simulation to ready ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Aquas run 1 | 39.38 → 49.31 | 154 → 80 | 18.95 → 15.45 | 16.06 → 13.18 | 33.10 → 28.88 |
| Aquas run 2 | 38.45 → 47.98 | 161 → 90 | 19.39 → 15.63 | 15.97 → 13.18 | 34.02 → 29.67 |
| Macbeth run 1 | 57.90 → 59.30 | 38 → 12 | 14.04 → 12.49 | 11.52 → 10.84 | 19.88 → 17.63 |
| Macbeth run 2 | 57.90 → 59.19 | 38 → 14 | 14.00 → 12.49 | 11.46 → 10.75 | 19.99 → 17.79 |

Aquas covers ticks 3740 to 3890 and Macbeth 540 to 1100. Frontend and
path times are means over matched presentations. Run 2 adds the shared
chassis for the other car types and lights Sculpins from mid body.

The census after run 1 put Sculpin at 3.07 ms, the boulder cars at
1.33 ms and the cannon cars at 0.83 ms.

Matched Macbeth images differ by at most 4 of 63 levels away from the
wheels and treads, where up to 62 pixels a frame differ by more than 8.
One light for each Sculpin is an approximation. A fish close to the camera
differed by up to 18 levels when lit from its head. That was measured
before the light moved to the middle of the body.

## Stale source evidence

Editing a source file invalidates the reviewed hashes in
[native_assets.json](../src/psp/gfx/native_assets.json). The build only
prints a warning and the affected lists lose their retained meshes. The
HUD gauge commit dropped 28 lists this way, including the smoke used in
Aquas. Restoring them took brown smoke from 2.23 to 1.63 ms across two
census builds. Look for `stale retained source evidence` after editing a
consumer, and compare the uses of each list before refreshing its hash.

## Hidden objects

The census found that Aquas recorded many objects outside the view.

| Aquas, Fresh presentation | Leaves drawn / culled | Frontend ms | Recording ms |
| --- | ---: | ---: | ---: |
| 259 Anglerfish | 2.0 / 22.0 | 1.41 | 1.04 |
| 366 bubble | 3.7 / 33.9 | 1.96 | 0.75 |
| 389 electric arc | 4.8 / 14.8 | 0.66 | 0.24 |

`Display_SphereHidden` rejects them before any commands are recorded. It tests
a sphere against the 16:9 view with a margin for the motion that Replay
interpolates. Hidden effects still update the sound position, and a hidden
Anglerfish still walks the limbs that place its search light.

In Aquas it skipped 11,877 of 50,434 tests. Frontend time fell from 15.70 to
14.28 ms for Fresh and 13.33 to 11.78 ms for Replay on matched frames. The
three compared images were identical. The first version calculated the view
slope for every object and lost the whole gain to
[software doubles](optimisation.md#removing-software-doubles), so the slope is
kept until the field of view changes.

## Reproduction

```
d=build/experiments/ge-skinning
python3 experiments/ge-skinning/trial.py "$d"
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/ge-skinning/trial.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp
export PACE_BUILD="$d"
PACE_FIRST=540 PACE_LAST=1100 bash "$runner" skin-time K1092648960 K1092780032 A1092648960 A1092780032
PACE_FIRST=860 PACE_LAST=960 bash "$runner" skin-view K2129920 K2260992
```

The runner is described with the [HUD captures](native-hud.md). Bit 17
enables the skinned models, bit 18 the hidden object tests and bit 19 single
precision trig. `frame-pacing.done` counts skinned draws and
fallbacks and gives the generated source line that refused a model. A
model that fails to build looks identical because the limbs still draw,
so check the draw count before trusting a match.
