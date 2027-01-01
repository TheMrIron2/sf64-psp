# GE utilisation

How well Star Fox 64 uses the PSP's Graphics Engine (GE), which features are
left over and what order to take them in. Reviewed 2026-12-24 against the GU
backend. Score today: **8 out of 10**.

Timings are from the physical PSP at 222/111 MHz, GU Fast, 480 x 272
widescreen. Anything called an estimate or a candidate has not been measured.

## Why raise it

- **CPU time.** Most missed frames happen while the CPU is still working out
  what to draw. Work the GE takes over leaves that path entirely.
- **Memory traffic.** Smaller textures and vertices reduce the reads that
  compete with the CPU and the Media Engine for the same bus.
- **Picture.** Mipmaps and dithering would improve distant textures and
  gradients. The hardware offers both and we use neither.
- **Reference value.** Few open projects show skinning, texture matrices,
  palettes and list reuse working together in a complete game. Reusable parts
  belong in n64psp.

A 10 is not the goal. The hardware has features this game does not need, and
using one only to raise the score would be a loss.

## Scorecard

The score is a judgement, not a measurement. It weighs whether the GE does the
right work first, and how compactly we feed it second.

| Area | Score | Evidence |
| --- | ---: | --- |
| Transform, lighting, fog | 8 | Retained meshes use all of it. Refused meshes still go through the CPU |
| List reuse | 9 | Replay calls the Fresh list again and patches only matrices |
| Texture placement | 8 | Swizzled, with VRAM first and RAM as overflow |
| Skinning | 5 | Eight bones per draw, but every model is described by hand |
| Texture coordinates | 9 | Scale, offset and generated coordinates on the GE for both in-mesh and caller-set shiny meshes |
| Texture formats | 6 | IA8 uses shared 8 bit palettes; fire/smoke atlas uses EDRAM 4444 in Fast. CI and RGBA16 stay 16 bit |
| Vertex formats | 9 | Static retained meshes use 16 bit positions and coordinates with 8 bit normals |
| Primitives | 5 | Terrain uses strips. Most other meshes are indexed triangles |
| Filtering | 4 | Bilinear or point. No mipmaps |

## What the GE offers and what we do

| Feature | In the port today | Verdict |
| --- | --- | --- |
| World, view and projection transform | Used | Keep |
| Four lights, fog, near plane clipping | Used | Keep |
| Skinning with up to eight bones | Hand written models only; runtime auto-skinning rejected | Keep hand-written |
| Texture matrix fed by normals | In-mesh and caller-set shiny retained meshes (including chains) | Keep |
| 4 and 8 bit palettes | Overlay font and IA8 textures | Keep IA8 only; CI4/CI8 rejected |
| 8 and 16 bit vertex components | 8 bit normals/weights; 16 bit positions and UVs on static retained meshes | Keep |
| Strips | Terrain | Extend where measured |
| Sprites | HUD, overlay and some rectangles | Extend to effects facing the screen |
| Mipmaps | Unused | Trial, mostly for quality |
| Morphing between vertex sets | Unused | Trial for interpolated vertices |
| Ordered dithering | Enabled (`GU_DITHER`, zero-mean 4x4 matrix) | Keep |
| Bounding box test | Unused | Low priority |
| Bezier and spline patches | Unused | No clear use here |
| DXT textures | Unused | Avoid, see below |

## Hardware facts that shape the plan

From the PPSSPP hardware notes, which are based on tests on real PSPs:

- The [texture cache](https://www.ppsspp.org/docs/psp-hardware/gpu/texture-cache/)
  is 8 KB in 64 lines. One line covers 4 x 8 texels at 32 bits, 8 x 8 at 16,
  16 x 8 at 8 and 32 x 8 at 4. A palette is stored separately, so loading one
  does not disturb the cache.
- [DXT is cached as 32 bit texels](https://www.ppsspp.org/docs/psp-hardware/gpu/image-formats/),
  which removes its size advantage while drawing.
- [Coordinates can come from a normal](https://www.ppsspp.org/docs/psp-hardware/gpu/ge-vertex-pipeline/)
  through the texture matrix.
- Weights blend whole matrices, and 8 bit weights divide by 128. A rigid part
  is one weight of 128.
- Morphing is applied before skinning and transform. It covers position,
  normal, coordinates and colour.
- There is [no clipping at the sides](https://www.ppsspp.org/docs/psp-hardware/gpu/ge-overview/).
  A triangle that leaves the 4096 x 4096 area is dropped whole, which is why
  the near bounds checks must stay on the CPU.

## Candidates in order

### 1. Skinning for every eligible actor

The cost of an actor is its number of parts, not its triangles. See
[skinned actors](skinned-actors.md). The latest example is the Aquas fish, now
one draw instead of four. Over ticks 300 to 5120:

| | Before | Fish skinned |
| --- | ---: | ---: |
| Missed frames | 12 | 5 |
| Fresh, whole range | 15.49 ms | 15.01 ms |
| Fresh, ticks 700 to 900 | 19.29 ms | 16.28 ms |

Only seven models exist because each is listed by hand. A runtime builder was
trialed in `chain_run` (merging repeated 3–8 and tight 4–8 limb sequences with
<= 48 vertices per limb and <= 128² EDRAM atlases plus `RUNS_BONE` Replay
patching), and **rejected** on physical PSP hardware (222 MHz GU Fast 16:9):

| Scene | Without auto-skin | Broad (3–8, <= 256²) | Tight (4–8, <= 48 verts/limb, <= 128²) |
| --- | ---: | ---: | ---: |
| Bolse (`1100..2500`) | 21.47 ms, 0 missed, 342 KiB EDRAM | 22.18 ms, 1 missed, 776 KiB | 21.99 ms (+0.52 ms), 1 missed, 449 KiB |
| Venom 1 (`300..1100`) | 18.32 ms, 0 missed, 300 KiB EDRAM | 18.88 ms, 1 missed, 820 KiB | 18.48 ms (+0.16 ms), 1 missed, 419 KiB |
| Macbeth (`2500..4900`) | 24.85 ms (13.06/7.19) | 26.04 ms (13.90/7.42) | 25.67 ms (13.70/7.51) |

The PSP GE evaluates all N bone matrices on every vertex even when weights are
zero, multiplying GE T&L cost by N, while per-group atlases duplicate textures
in EDRAM. Hand-authored skinned models win because they bypass
`Animation_DrawSkeleton`, `gMasterDisp` emission and `dl_tidy` altogether and
share curated atlases across small high-instance models. Keep hand-authored
skinning and do not auto-skin arbitrary chains at runtime.

### 2. Generated coordinates for shiny meshes (done)

The compiler used to refuse any mesh with `G_TEXTURE_GEN` or its own texture
scale, so the CPU transformed and lit it on every image. The two shell halves
of the Aquas boss are such meshes. Moving them to the GE, at tick 6000:

| | CPU | GE |
| --- | ---: | ---: |
| Fresh | 17.30 ms | 13.12 ms |
| Replay | 18.44 ms | 9.28 ms |

The estimate here was 0.7 ms. It missed that one refused mesh also ends the
Replay run around it, so everything near it was walked again.

The spherical mode in [n64psp](../lib/n64psp/src/math/tnl_scalar.c) is
`s = 0.25 * (1 + N . L)`, where L is a normalised row of the modelview matrix
and N is the model normal. That is linear in N, so one texture matrix per mesh
gives the same result on the GE:

- Select `GU_TEXTURE_MATRIX` with `GU_NORMAL` as the source.
- Put `0.25 * L` for each axis in the matrix and `0.25` in its translation.
- Set the third output to 1 so the later division changes nothing.
- Fold in the texture scale, and the 128 against 127 scale of 8 bit normals.
- Bind the texture first, because a new texture resets the mapping.
- Patch the texture matrix on Replay with the model matrix.

The linear mode uses an arc cosine and does not fit a matrix exactly. A slope
of 0.22 in place of 0.25 keeps the error within about 0.03, where the full
range is 0.5. On the shells that is up to 9 texels. The pattern moves slightly
and keeps its look, so Fast uses the matrix and Accurate keeps the CPU.

Caller-set `G_TEXTURE_GEN` meshes (Andross's 38 metallic hand/finger limbs,
the Macbeth locomotive, rings, bombs, checkpoints and shiny World Map models)
now use the same GE texture-matrix path and Replay `RUNS_TEXGEN` patching
(spherical mode in both Accurate and Fast, linear mode in Fast, with
`RUNS_TEXGENS` raised from 8 to 64). On Andross (`L9`, ticks `1100..2500`,
222 MHz GU Fast 16:9):

| | CPU | GE |
| --- | ---: | ---: |
| Mean tick | 24.20 ms | 16.23 ms |
| Fresh / Replay | 12.22 / 8.52 ms | 7.86 / 4.57 ms |
| Max tick | 50.7 ms | 27.2 ms |
| Missed frames | 104 | 0 |

Pictures on Andross (Fast 16:9, Fast 4:3, Fresh and Replay) matched visually
with metallic reflections intact.

`GU_ENVIRONMENT_MAP` is the wrong tool. It takes its directions from the light
slots, which these meshes need for lighting.

### 3. Copies of one mesh as bones

Electric arcs and other effects draw the same tiny mesh many times. The chain
can put such a run into one draw by placing the vertices on the CPU, and Replay
moves them in place. In Aquas, ticks 300 to 5120, that took Fresh from 15.01 to
14.27 ms, Replay from 10.35 to 10.22 ms and missed frames from 5 to 3.

The GE could place them itself. A static buffer would hold eight copies of the
mesh, one bone each, and a draw would load up to eight matrices.

It loads the same number of matrices as now and saves the draws and state
between them. Replay could patch the bones as it already does for actors.
Compare it with the CPU version, because eight weights add work and eight
bytes to every vertex.

### 4. Palettes

The backend turns every world texture into 16 or 32 bit texels. Extracted
textures in the US version:

| N64 format | Textures | GE today | With a palette | Saving |
| --- | ---: | --- | --- | ---: |
| RGBA16 | 935 | 16 bit, some 32 bit | 4 or 8 bit where the colours fit | See below |
| IA8 | 327 | 32 bit | 8 bit | 4x |
| CI8 | 185 | 16 bit | 8 bit | 2x |
| CI4 | 150 | 16 bit | 4 bit | 4x |
| RGBA32 | 23 | 32 bit | Unchanged | None |
| IA16 | 15 | 32 bit | Unchanged | None |

**Start with IA8 (done).** An IA8 texel has only 256 possible values, so two
shared 256 entry 32 bit palettes (normal and soft coverage) hold every non
env-blended IA8 texture of size at least 16 x 8 with zero loss. At 222 MHz in
GU Fast (16:9), switching IA8 from `GU_PSM_8888` to `GU_PSM_T8` cut:

- Prologue (`300..800`): mean `29.21 -> 26.83 ms` (`-2.38 ms`), max `36.5 -> 34.0 ms`, EDRAM `412 -> 218 KiB` (`-47%`).
- Solar lava (`1250..1400`): max `37.9 -> 33.5 ms` (`-4.4 ms` under heavy full-screen blending), EDRAM `437 -> 270 KiB`.
- Bolse (`1100..2500`): mean `21.82 -> 21.47 ms`, max `38.0 -> 36.6 ms`, EDRAM `459 -> 342 KiB`.
- Venom 1 and Solar (`300..1100`): `-0.45 ms` mean each, EDRAM `-67 to -70 KiB`.
- World Map (`300..600`): max `32.3 -> 31.3 ms`, EDRAM `730 -> 601 KiB`.

Pictures across Solar lava, World Map, Prologue and Meteo (Fast, 4:3 and
Accurate, Fresh and Replay) were bit-for-bit identical outside the timing text.

**CI4 and CI8 palettes (rejected).** Storing CI4 as `GU_PSM_T4` (`>= 32 x 8`)
and CI8 as `GU_PSM_T8` (`>= 16 x 8`) with per-slot 16-bit `GU_PSM_5551` CLUTs
saved EDRAM (`-10` to `-144 KiB`) but regressed every tested scene at 222 MHz:
Prologue `+1.53 ms`, World Map `+0.52 ms`, Solar lava `+0.42 ms`, Venom 1
`+0.40 ms`, Solar `+0.32 ms`, Bolse `+0.29 ms`. Unlike IA8 (one shared CLUT),
per-texture CI palettes repeatedly reload CLUT RAM against each other and
against the 1 KiB IA8 CLUT between draws, and add CLUT metadata overhead to
every `PspGfxGuTexture_Resolve` call. Keep CI4 and CI8 as `GU_PSM_5551`.

**RGBA16 gains less than it seems.** Of its 935 textures, 226 have at most 16
colours, 550 have between 17 and 256 and 159 have more. Choosing the smaller
form for each texture, palette included, saves about 18% of 2.5 MB. The ones
with at most 16 colours are worth converting when the build runs. The rest
mostly are not.

The colour transfer can be applied to the palette once instead of to each
texel, which should also make the first use of a texture cheaper.

Watch for palette loads between draws, textures shared by two palettes, and
the alpha changes made for premultiplied and softened textures. Measure under
heavy blending first. In Solar the GE finished 0.8 ms late under full screen
fire, which is a real GE limit and not a CPU one. Check the format of those
textures before expecting a gain there.

### 5. Compact vertices (done)

| Vertex | Before | Compact |
| --- | ---: | ---: |
| Lit, with colour (`PspGfxGuCompactLitVertex`) | 28 bytes | 20 bytes (-29%) |
| Position and coordinates (`PspGfxGuCompactPosUvVertex`) | 20 bytes | 10 bytes (-50%) |
| Colour / decal (`PspGfxGuCompactColorVertex`) | 24 bytes | 16 bytes (-33%) |

All static retained meshes now use `GU_VERTEX_16BIT | GU_TEXTURE_16BIT` in both
Accurate and Fast. N64 positions (`s16`) and UVs (`s16` shifted by per-mesh
`uvOrigin[2]` to `u16`) are lossless. The model matrix upper 3x3 is scaled by
32768 via IEEE-754 exponent addition (`+15` on f24) on both Fresh and Replay
(`RUNS_MODEL_16`), and near-plane clipped triangles (`partial_clip_group`)
unpack compact vertices to float with `1/32768` scale so admitted and clipped
triangles share the exact same model matrix and UV transform.

Combined with EDRAM `GU_PSM_4444` fire/smoke atlas (Fast) and caller
`G_TEXTURE_GEN` inside `chain_run` (222 MHz GU Fast 16:9):

- Late Macbeth (`2500..4900`): `25.59 -> 24.36 ms` (`-1.23 ms`), missed frames `19 -> 2`.
- Solar (`300..1100`): `23.60 -> 21.62 ms` (`-1.98 ms`), missed frames `1 [719] -> 0`.
- Bolse (`1100..2500`): `21.81 ms`, max `36.5 ms`, `0` missed, `retained_bytes 451 -> 431 KiB`.
- Pictures across Macbeth, Andross (Fast 16:9, Accurate 16:9, Fast 4:3), and Venom 1 verified identical geometry, lighting, UVs and Replay.

### 6. Smaller trials

- **Morphing.** Water, flags and other vertices interpolated between two ticks
  could be sent as two sets with a weight. Replay would patch the weight.
- **Sprites.** An effect that faces the screen needs two vertices, not six.
  Rotated ones still need triangles.
- **Mipmaps.** They add a third to a texture and need a build step. Wrapped
  textures and atlases need care at the edges.
- **Dithering (done).** Enabled `GU_DITHER` with a zero-mean 4x4 ordered matrix
  (`[-2, +2]`) in `gfx_psp_gu_device.c`. Smooths 16-bit RGB565 sky, cloud and
  fog gradients at zero CPU/GE cost.

## What not to conclude

- **More GE work is not always faster.** One list call per mesh saved 0.70 ms
  on Replay and cost 1.27 to 2.90 ms on Fresh. See
  [memory architecture](memory-architecture.md).
- **Replay counts more than once.** An Aquas tick has one Fresh image and two
  Replays. A change that helps Fresh but breaks list reuse can lose overall.
  The first version of mesh batching saved 0.26 ms on Fresh, cost 0.46 ms on
  each Replay and raised missed frames from 5 to 10. Letting Replay move the
  vertices in place fixed it.
- **GE wait is not GE time.** It shows only how long the CPU waited at the end.

## Accepting a change

1. Scan the same ticks before and after. Compare missed frames first, then
   Fresh and Replay separately.
2. Treat differences below 0.3 ms between builds as noise unless they repeat.
3. Compare pictures for Fresh, Replay, 4:3 and Accurate.
4. Keep a fallback for meshes the feature cannot draw, and count how often it
   is used. A mesh that misses the fast path still looks correct.
5. Update the scorecard here with the result, including rejected trials.

With the first three candidates finished the score would be about 8. Palettes
and compact vertices would take it a little further.

## References

- [PPSSPP: PSP hardware, the GE](https://www.ppsspp.org/docs/psp-hardware/gpu/ge-overview/)
- [PSPSDK GU reference](https://pspdev.github.io/pspsdk/group__GU.html)
- [Retained chain](retained-chain.md), [skinned actors](skinned-actors.md) and
  [Replay runs](replay-runs.md)
- [PSP Survival Guide: optimisation](https://github.com/themriron2/psp-survival-guide/blob/main/optimisation.md)
