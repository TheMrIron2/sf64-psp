# Presentation on PSP at 222/111 MHz

This campaign starts at [531574f2](https://github.com/TheMrIron2/sf64-psp/commit/531574f206f86e274461d85e32c169f01c9ba761) on `ge-optimisation`. It follows the [memory investigation](memory-architecture.md), including the VME change already in that revision and the subsequent ME-local traffic measurements. All runs here use Async and leave the ME implementation alone. The simultaneous synthetic transfer penalty in that study establishes that overlap can matter. It cannot explain the number of repeated frames in a running game.

**Decision.** Queue completed native GU images for the next refresh and give the GE a third color surface. Take the controller snapshot for the current tick. Keep one task in flight, the existing interpolation history and the simulation clock. Keep the current VI forwarding and GE publication cadence. The Go can present every refresh in the faster clock control. Heavy scenes still exceed the 222 MHz budget.

## Which deadline failed?

The screen period on this Go is about 16.683 ms. There are about 3.70 million CPU cycles per refresh or 7.41 million for a typical two-VI simulation tick. The game has several clocks.

* The high priority [VI thread](../src/psp/platform.c) observes hardware VBlank and posts a coalesced message. [Main](../src/sys/sys_main.c) forwards it and also runs the renderer. The graphics thread reads the current VI, advances [absolute deadlines](../src/psp/frame_scheduler.c), polls input and builds simulation lists when due. Missing an admission can remove a Replay. Catch-up stays bounded. A message count is a poor proxy for elapsed time.
* [Interpolation](../src/psp/frame_interpolation.c) normally samples the midpoint on Fresh, then the current endpoint on Replay. Render-only work reuses the task. The scheduler checks the current and previous pools, shared inputs, task acknowledgement and the menu boundary before reuse. No extra updates or extrapolation are required.
* The [renderer](../src/psp/renderer_bridge.c) releases GU task inputs after traversal. The GE reads converted data and streams a direct list in parallel. Finish and sync fence these resources. A CPU overlay can still write the completed draw surface. Only then is it ready for the display. A short final GE wait says little about traffic during traversal.
* **A swap return records a request.** For example, a Fresh taking 20 ms from its admission and a Replay completing at 29 ms can both change the buffer between the same two refreshes. The old immediate path could show parts of each, while neither the swap rate nor a single VBlank observation could establish scanline coverage. With a queued latch these two images can be selected at 33.37 and 50.05 ms. This buys regular spacing at a cost in image age. The triple path still allows work on the next image before the previous latch.

[scanout.py](../experiments/frame-pacing/scanout.py) maps each completed request to a **generation** at its address. It uses the current display pointer read in VBlank with stable hardware count. An unrecognized generation, failed read, observation outside blank or observation inside the swap call breaks a run. Repeats count equal generations over adjacent known pairs. Gaps and percentiles use changes within those runs, with inclusive percentiles of elapsed observer time. Worst rate is 30 changes divided by the longest time spanning 31 changing observations. The first generation can predate capture and the last request can fall beyond it. Do not equate unseen boundary frames with drops. The analyzer checks VI increments, dispatch and render pairing, ownership and observed draw addresses. A malformed early `scan-base/B16809984` with an implausible VI and mismatched task counts was excluded despite a zero dropped-row count.

This measures selection at the observer, with its wake jitter. It cannot detect a mid-scan change after the observation, LCD response, or identical pixels rendered from different generations. The input proxy starts just after the PSP input update and ends at the first known selection drawing from that simulation tick. It excludes unsampled button-to-poll time, unmatched edges and any additional visual delay of interpolating the effect. Logical sample age starts instead at the VI represented by the interpolated transforms. The immediate sample population is biased by generations that disappear between observations.

## Ownership and the cost of the spare surface

The [GU device](../src/psp/gfx/gfx_psp_gu_device.c) owns the rotation. The [SDK swap helper](https://github.com/pspdev/pspsdk/blob/master/src/gu/sceGuSwapBuffers.c) exchanges two software roles on request. The old front can still be on screen. [Display enable](https://github.com/pspdev/pspsdk/blob/master/src/gu/sceGuDisplay.c) also queues a request. Check the initial latch before accepting draws. Explicitly [select the draw target](https://github.com/pspdev/pspsdk/blob/master/src/gu/sceGuDrawBufferList.c) after [starting each list](https://github.com/pspdev/pspsdk/blob/master/src/gu/sceGuStart.c), before any clear or drawing.

1. Initially the display uses surface 1, the GE draws 0, and 3 is free. Depth always uses 2.
2. After GE completion and all overlays, confirm the prior request is active by current pointer, RGB565 format, stride and a changed VI. Wait only if necessary. After one unsuccessful refresh reissue the prior request once. A failed query, wait, set or second timeout fails the presentation without rotating surfaces.
3. Queue 0 with `NEXTFRAME`, draw 3 next. Surface 1 is reserved until 0 is observed active. The next successful queue releases 1 for drawing. There is at most one pending display request. An early renderer can wait at the **end** of the next task. It cannot overwrite the pending request or run up a FIFO of finished frames.

Each surface uses 512 × 272 × 2 = 278,528 bytes. Four use 1,114,112 of 2,097,152 bytes. The [texture allocator](../src/psp/gfx/gfx_psp_gu_texture.c) now caps reservations and eviction against the actual 983,040 bytes available, down from 1,261,568. The existing 2 MiB RAM fallback remains available. The old two-color queued control at 222 measured 44/599 repeats, 43 missed slots and 4.82 ms average ownership wait on Bolse. It fenced before traversal. The spare lets the renderer perform useful work before the fence. This historical comparison also differs in input phase and arena size.

### What transferred from OOT-PSP

[OOT's timing design](https://github.com/z2442/oot-PSP/blob/main/docs/psp-frame-presentation.md) has a common three-VI game tick and a separate presentation cadence. Its [video thread](https://github.com/z2442/oot-PSP/blob/main/src/port/psp/oot_psp_video_thread.c) accepts one completion callback, signals completion by semaphore and joins the previous request before reuse. The valuable properties here are bounded ownership, a spare render target and an explicit fence at reuse. SF64 already separates simulation/list building from the rendering task. Another Allegrex thread can hide a blocking wait only when independent work is runnable. It would need to protect the single direct list, converted vertices, cache retirement, overlays, menu transitions and renderer state until completion. The native display queue handles the asynchronous latch without giving a second thread those responsibilities.

## Matched Go runs

Firmware reported 0x06060110, unified PRX, GU Fast, widescreen 480 × 272 unless specified. The fixture selects clocks at warm level entry. Production startup clock policy is unchanged. The primary comparison holds three surfaces, the smaller arena, input timing, seeding, overlay build, audio and clock fixed. Only the request mode and its required latch check vary. Timing runs disable framebuffer copies and actor sampling. The separate reverse order uses a second binary containing the two extra scheduling controls, both disabled for the pair. Compare arms within a binary.

| Capture and mode | Swaps | Generations seen | Repeat pairs | Missed slots | Worst 30 changes/s | Selection interval p95 / p99 ms | Poll to first selection mean / p99 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| AB Bolse immediate | 580 | 440 | 161/600 | 20 | 29.97 | 33.38 / 33.45 | 26.74 / 44.57 |
| AB Bolse queued | 580 | 579 | 21/599 | 20 | 39.96 | 16.76 / 33.39 | 33.48 / 44.06 |
| BA Bolse immediate | 579 | 434 | 166/598 | 21 | 29.97 | 33.38 / 33.43 | 27.14 / 44.30 |
| BA Bolse queued | 578 | 577 | 22/597 | 22 | 40.87 | 16.75 / 33.38 | 33.60 / 45.04 |
| AB Zoness immediate | 1098 | 711 | 408/1117 | 22 | 29.97 | 33.38 / 33.40 | 32.19 / 41.51 |
| AB Zoness queued | 1098 | 1097 | 22/1118 | 22 | 49.93 | 16.76 / 33.36 | 32.21 / 41.59 |
| Macbeth queued | 1057 | 1056 | 63/1118 | 63 | 40.86 | 33.36 / 33.40 | 31.28 / 41.25 |
| Titania queued | 1088 | 1087 | 12/1098 | 12 | 49.95 | 16.73 / 33.33 | 32.79 / 36.04 |
| Bolse queued 4:3 | 568 | 567 | 33/599 | 32 | 33.92 | 33.34 / 33.38 | 34.18 / 46.75 |
| Bolse queued 333/166 | 600 | 599 | 0/598 | 0 | 59.93 | 16.70 / 16.70 | 33.18 / 33.22 |

AB has 300 Fresh and 275 Replay Bolse matches by tick, class, signature and interpolation sample. The corresponding Zoness counts are 560 and 525. Matched frontend differences were within 0.02 ms on the means. Of 300 queued Bolse Fresh tasks, 181 reached the fence after admission VI + 1. Zoness had 557/560. This explains why many misses at the **first** possible boundary coexist with far fewer repeated selections. Every observed new queued generation in those two captures was first seen one VI after request completion. All simulation steps were two VIs and scheduler simulation misses and failed submissions were zero. There were no reported ME, output or starvation errors. Sparse non-silent PCM samples and played blocks establish progress, not listening quality.

### Responsiveness

Bolse's mean logical sample age rose from 36.22 to 50.60 ms between the AB arms. At identical input timing the queue added 6.74 ms to the mean poll proxy. A missed early boundary can leave the queue one interval behind even after the workload lightens. Reclaiming that interval by discarding a completed midpoint would interrupt the cadence. The faster control still averaged 50.05 ms logical age. There is no claim of a latency-free queue.

The input change addresses a separate delay. The previous PSP path consumed a serial read requested after the preceding controller update. Its timestamp depended on when the lower-priority serial thread ran. [Graphics_BuildSimulationTask](../src/sys/sys_main.c) now requests that wake's snapshot before the existing wait. This retains the serial queue, error handling, menu filter and edge detection. Replay does not advance game input. A catch-up wake can still use the same physical sample twice.

| Bolse pilot, same binary and arena | Snapshot age at consumption, mean ms | Poll to first tick selection, mean / p95 / p99 ms | Repeats |
|---|---:|---:|---:|
| Immediate two colors, previous read | 20.63 | 47.58 / 64.06 / 66.57 | 162/598 |
| Queued three colors, previous read | 20.63 | 54.16 / 66.51 / 66.53 | 23/599 |
| Queued three colors, current read | 0.19 | 33.45 / 39.76 / 43.92 | 24/599 |

Waiting for the current read added about 0.10 ms average controller wait. The combined proxy beats the historical behavior here. Test real button edges and panel timing separately. A short tap between game samples could be missed, as with any sampled input.

## Residual work and overlap

Wall times below include preemption and stalls. Simulation includes list generation. The object column is a subset of the frontend. The sum of the three class means is an estimate of pressure at full cadence. Different Replays survive in each arm, so this is neither a cycle counter nor a sum of matched pairs. The missed slots and VI selections provide independent evidence of overload.

| Window | Simulation ms | Fresh / Replay frontend ms | Sum vs 33.37 ms | Final GE wait Fresh / Replay ms | Object cost per presentation |
|---|---:|---:|---:|---:|---|
| Bolse 870–899 | 9.20 | 18.56 / 11.48 | 39.24 | 0.22 / 0.55 | 8.38 ms including 4.16 boss, 3.56 actor |
| Macbeth 732–757 | 6.54 | 18.28 / 15.92 | 40.74 | 0.45 / 0.35 | 8.98 ms including 5.43 actor, 3.49 scenery |
| Titania worst 30 swap intervals, tick endpoints 3782–3800 | 8.16 | 14.07 / 13.48 | 35.71 | 0.08 / 0.13 | 7.43 ms including 5.18 actor, 1.19 item |

All 21 repeated observations in AB queued Bolse occurred during traversal. In Macbeth 53 of 63 were there, eight after sync and two in finish/sync. In Zoness 12 of 22 were in traversal, nine after sync and one in finish/sync. These are phases at observation, not blame assignments. For example, a preceding long simulation can leave very little time for a normal traversal. In AB Bolse, simulation and list building averaged 7.44 ms, Fresh frontend 9.88, Replay 5.68, final GE wait 0.31 and acknowledgement wait 0.02. The ownership wait averaged 4.35 ms, largely when a second image was already ready too early. Eliminating it by immediate selection barely moved the swap rate and lost many generations. In the 333/166 control those first three means fell to 4.45, 5.99 and 3.88 ms. Clock sensitivity is strong even with identical scheduling.

### Two rejected scheduling changes

* **Wake graphics directly from VI.** Bypass forwarding through the renderer's main loop for the graphics notification only. Retain the main VI event for other work and preserve the scheduler's task checks. This lets simulation wake during a GE wait if the pools and shared inputs are free. BA queued control and direct delivery both had 578 swaps, 22 missed admissions, 22/597 repeats and a worst window of 40.87. The mean acknowledgement wait with direct delivery was 0.057 ms. The potential scheduling gain does not justify another producer in production.
* **Publish every 128 draws instead of eight.** Keep first draw and sublist restart behavior. This shifts command traffic and also eliminates stall-address updates, so it is an intervention on batching, not a pure bandwidth test. In BA, over 300 matched Fresh and 269 matched Replay samples, traversal fell 0.607 / 0.192 ms while the final GE tail grew 1.528 / 1.822 ms. Worst observed cadence went from 40.87 to 39.09, repeats remained 22 and scheduler misses went from 22 to 21. Earlier publication hides real GE work. The coarse batch offers no consistent win.

The sampled Bolse audit recorded 37 Fresh and 34 Replay samples without overflow. It still found compatibility work for electric arcs, alongside persistent fighter, cannon and reactor leaves. That audit aggregates across the whole capture, so the 4.16 ms late boss bucket cannot all be charged to arcs. Before changing clipping, record per-tick arc counts and rejection reasons, retained base and shield outcomes and clipped triangles. For Macbeth separate object load from isolated effect spikes. The original 54.21 ms swap gap at tick 596 had 47.36 ms frontend, 32.02 ms effects and shots and 0.18 ms final GE wait. Treat this separately from sustained pressure at 732–757. No extra ME worker or audio synchronization was introduced.

### Image and timing controls

At Zoness ticks 540, 925, 1040, 1060 and 1070 the queued path matched the immediate arm and the older `memory-vme-check/Z16809984` capture. All five Fresh samples in both comparisons had identical signatures and interpolation class, with 0 differing RGB565 pixels out of 125,760 per image below the top ten rows. These copies occur after rendering and before presentation. They verify the draw surface and do not test panel tearing. Never mix those runs with timing data. A separate 4:3 run checks border and ownership paths but has a different workload.

## Work on the presentation critical path

[renderer_bridge.c](../src/psp/renderer_bridge.c) now appends the enabled performance strip using the same GU glyph path already used by the menu. It draws after scene traversal and before the existing finish. The overlay checks direct-list capacity and falls back to CPU rendering on the completed surface when necessary. Hidden FPS and PSPGL keep their existing behavior. The time shown by the performance overlay is still based on software completion. With the strip appended it also includes that drawing work.

In `scan-overlay` the same unified PRX (`20358534ba96`) ran CPU then GE in Zoness. There were 560 matching Fresh and 511 matching Replay samples. The frontend measurement now includes emitting the strip, increasing by 0.135 / 0.092 ms for these samples. The important endpoint is readiness for scanout before any wait for a previous request.

| Zoness at 222/111 | CPU strip | GE strip |
|---|---:|---:|
| Mean sync return to ready | 0.524 ms | 0.021 ms |
| Renderer start to ready mean / p95 / p99 | 12.047 / 17.071 / 18.935 ms | 11.646 / 16.840 / 18.644 ms |
| Scheduler misses | 32 | 23 |
| Repeat pairs | 32/1118 | 22/1115 |
| Worst 30 observed changes/s | 48.58 | 49.95 |
| Poll proxy p99 | 41.99 ms | 41.24 ms |

This pair supports moving overlay work before the fence. The effect on deadline counts needs replication. The earlier CPU strip binary itself had 22 misses here. Compare arms within a linked image. Both diagnostic and production builds verified 12 scratchpad functions and 206 pins, but the diagnostic packed 16,256 bytes and production 15,360. Neither timing nor active layout can be assumed identical.

### Texture pressure and the exceptional Macbeth frame

The smaller arena increases the importance of bounded eviction cost. A release previously searched every pair of free descriptors, restarting after each join. The new implementation looks for the released span and adjacent free neighbors in one pass over 257 descriptors. Allocation splits an occupied prefix from a free span. If free spans were previously disjoint and nonadjacent, only the newly released span can bridge any two. Keeping the leftmost descriptor preserves future first-fit order. The sanitizer comparison exercised 90,000 operations at three capacities against the implementation from 531574f2 and checked active descriptor identity, offset, length and allocation state after each release. Inactive descriptors can retain different unused lengths.

[prepare_arena.py](../experiments/frame-pacing/prepare_arena.py) gives both arms identical capacity. Bit 0 selects the old free path in this build. Each frame reports counts and wall microseconds for frees and reservations inside the frontend marker. Nested frees are included in reservations. Both Bolse arms used PRX `3c083409f517`, across separate sessions after an interrupted control. They each saw just 11 frees. The three frees at tick 744 took 322 µs with the old code and 80 µs with the new one. At tick 756 it was 305 and 83 µs. Worst reservation time fell from 438 to 211 µs. Both arms still had 22 repeat pairs. Keep the simpler single pass for bounded release cost.

Neither Macbeth arm freed any textures during the measured frames. Both reserved ten. At tick 596 effects and shots took 30.50 and 31.05 ms while one reservation took 31 and 32 µs. Both arms had 90 presentation misses, with one simulation deadline miss in the old arm. This separately linked instrumented build ran slower overall than the primary Macbeth run, so absolute times cannot be pooled. The release algorithm did not cause this outlier.

### Macbeth fire and smoke

[prepare_spikes.py](../experiments/frame-pacing/prepare_spikes.py) times texture conversion and selected nested display lists in a separate PRX. The 500 µs threshold controls logging. Timers themselves still cost time. Treat scopes as inclusive. At tick 596 the 26,785 µs decode had format 3, size 256 × 128 and address 0x09a229f0. Subtract the Go module base 0x08804000 to get 0x0121e9f0, exactly the 0x20000-byte `sEffectFireSmokeAtlas` in the matching symbols. The name of the Titania source file obscured its use by Macbeth.

[Fire and smoke](../src/psp/gfx/gfx_psp_titania_dust.inc.c) previously assembled a padded linear image from 13 RGBA32 and five IA16 frames on first use. The texture cache then did a color transform, alpha premultiplication and swizzle across the full rectangle, including empty space. [GU initialization](../src/psp/gfx/gfx_psp_device_gu.c) now builds the final 4 × 8 texel blocks once, after color initialization. The existing 128 KiB static storage is aligned to a cache line, written back and referenced through the resident texture interface. This avoids an additional 128 KiB cache allocation and redecodes after eviction. The trade is some unmeasured startup time even for levels without smoke and ongoing GE reads from shared RAM. Monitor this if the workload becomes fill limited. No simulation event or effect was removed.

| Macbeth ticks 540–660 with scope tracing | Original fd329c810136 | Resident ec3ba486041c |
|---|---:|---:|
| Tick 596 effects and shots | 30.943 ms | 1.846 ms |
| Tick 596 frontend | 49.028 ms | 21.007 ms |
| Tick 596 swap interval | 55.785 ms | 26.886 ms |
| Selection interval p95 / p99 / maximum | 33.392 / 33.486 / 66.731 ms | 33.386 / 33.461 / 33.515 ms |
| Worst 30 observed changes/s | 44.95 | 47.32 |
| Repeats | 38/238 | 34/238 |
| Scheduler misses, presentation / simulation | 38 / 1 | 34 / 0 |

The exceptionally long gap went away. Frequent two-refresh intervals remain. The matched short runs had 118 common Fresh and 59 Replay samples with the same interpolation. Timing runs reported no audio errors or starvation. Independent image runs at ticks 596, 608 and 618 matched exactly below the overlay at the same interpolation samples. [The host test](../experiments/frame-pacing/test_fire_smoke.py) independently builds a linear reference and tiles it, checking every byte including empty space. The GE strip also retained all five Zoness image matches below the overlay. A check of the top seven rows at tick 925 confirmed legible FPS text.

The longer 540–1100 repeat ran resident first, then the saved control. Tick 596 effects and shots took 1.746 vs 31.433 ms. The maximum selection gap fell from 50.056 to 33.487 ms, with 81 vs 86 missed scheduler slots and zero simulation misses in both runs. Selection p99 remained about 33.41 ms in both and the worst window stayed at 39.09 vs 39.08 changes/s. At ticks 620–1099 the resident frontend differed by −0.072 ms across 475 matched Fresh samples and −0.001 across 391 matched Replay samples. This is strong evidence for the isolated hitch fix and little evidence of a steady-state speed change. At ticks 732–757 in this heavier diagnostic, simulation still averaged 6.06 ms and frontends 20.12 / 16.35 ms. The object bucket included 5.63 ms actors and 3.63 ms scenery.

The final Bolse run with the resident diagnostic saw 576 generations, 23/598 repeat pairs and 23 presentation misses. Its selection p95/p99 was 16.77/33.39 ms and worst window 38.26 changes/s. Every observed new generation was first seen one VI after the request. Simulation steps stayed at two VIs with zero simulation misses and zero failed submits. All ten sampled PCM blocks contained signal, 304 blocks played and there were no reported audio or ME errors or starvation.

## Next decisions

1. **Measure object work by instance.** Start with Macbeth 732–757 and Bolse 870–899. Separate visibility checks and list generation from traversal, classify fallback causes, and measure repeated transforms, material changes and clipped vertices. Use the existing actor fixture for attribution and then disable sampling for the comparison. A favorable microbenchmark must reduce render-to-ready time at matched samples and improve observed cadence under overload.
2. **Check pressure after residency changes.** Compare full scene intervals in both orders, with separate captures for images and timing. Reject any placement that repeatedly slows warmed-up matched frames enough to offset the first-use saving. The constant 128 KiB resident image is a DDR texture read by the GE, so one should not infer bandwidth savings just from fewer CPU conversions.
3. **Revisit scheduling only with measurable slack.** If ready times fit and known generations still repeat, instrument menu and overlay fallback, time to the next hardware VI, preemption and actual retirement. Test worker overlap only where independent simulation work could occupy an uncovered fence. Keep displayed image age and input tails as acceptance metrics. Never recover a throughput statistic by presenting two generations inside a single scan.

## Validation limits

The host ownership fixture extracts the real queue and present functions. It covers initial count wrap, delayed and already completed latches, lost requests, no progress, bad format and stride, failed display calls, repeated presentation and 1,000 rotations. The frame scheduler and interpolation sanitizer suite passed with two and three pools. Local untracked tests `python3 tests/psp/test_overlay_presentation.py`, `python3 tests/psp/test_overlay_gu.py` and `python3 tests/psp/test_settings_menu.py` were stale. They lack current queue, census, networking and settings stubs or refer to the absent corneria_debris.h. The temporary `python3 build/experiments/scanout/overlay_adapter.py` updated the first fixture in memory, including the expected GU overlay count. Its six backend and overlay configurations and the negative control passed. This leaves the other two local suites unresolved.

For hardware review, start in wide Fast at 222/111 with Async, verify the FPS strip on and off and check the menu over a busy level. Repeat with 4:3 borders and 30 Hz, then return to 60 Hz. Check a short tap, held stick, release across menu close, save activity and pause. Listen through radio transitions and level changes. Check resume, HOME and re-entry for stale buffers. Use a high-speed camera with a button marker and unique visible frame codes for real input and scanline latency. No complete campaign, power-cycle matrix, emulator, Vita or optical validation is claimed. Require every eligible VI to select a new generation in sustained 60 Hz sections, zero simulation loss or failed submits, correct interpolated sample progression and clean audio. Report repeat clusters, worst windows and observer coverage alongside p95 and p99.

## Reproduction and evidence

Run at repository root. Preserve local artifacts under `build/experiments`. Each capture folder under `frame-pacing/captures` has mode, settings, per-run counters and binary trace, with binary hashes and source revision in the parent folder. A revision alone cannot identify uncommitted code. Use fresh labels on reruns. This investigation used `usbipd.exe attach --wsl --busid 8-2` for the shared Type B device and the following HostFS command in a separate terminal.

```sh
cd build/experiments/scanout/hostfs && usbhostfs_pc > ../usb-resume.log 2>&1
```

The local `build/experiments/scanout/run.sh` used here is [run.sh](../experiments/frame-pacing/run.sh) with its root set by `git rev-parse --show-toplevel` and USB reattachment when bus 8-2 returns to Shared after reset. Substitute the tracked script with a stable USB connection. The runner stages the unified PRX and kcall in HostFS. It resets the game between arms. No installation to flash is involved.

```sh
make -j12 psp
d=build/experiments/scanout
python3 experiments/actor-geometry/prepare.py "$d/actor-hooks"
make -f Makefile -f experiments/actor-geometry/actor.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp
export PSPLINK_HOSTFS=build/experiments/scanout/hostfs PACE_BUILD=build/experiments/scanout
bash "$PACE_BUILD/run.sh" scan-ab B1090551808 B1627422720 Z1627422720 Z1090551808
bash "$PACE_BUILD/run.sh" scan-check B1090551812 B1073774592 B1090552320
PACE_FIRST=540 PACE_LAST=1100 bash "$PACE_BUILD/run.sh" scan-mac K1090560000
bash "$PACE_BUILD/run.sh" scan-ba B1627422720 B1090551808 B1224769536 B1358987264
bash "$PACE_BUILD/run.sh" scan-visual Z16809984 Z553680896
PACE_FIRST=3250 PACE_LAST=3800 bash "$PACE_BUILD/run.sh" scan-titania D1090560000
```

These commands record the mode numbers at the time of each build. AB, check and Macbeth used PRX hash prefix `deac241ca8dd`. BA, visual and Titania used `c288b8c1d1d3`. Both predate the GE performance strip. The actor fixture uses bit 15 to seed the additional RNG, 24 for 222/111, 25 for the experimental midpoint shift, 27 for direct VI, 28 for coarse GE publication, 29 for immediate, 30 for timing only and 31 for the CPU performance strip control. Add 2147483648 to the historical modes for CPU strip comparisons on the newer build. Bit 9 enables the sampled audit and 13 supports the scripted shield refill. Bolse covers 600–900, Zoness 520–1080. The comparison windows are short and the seed does not guarantee identical execution. Compare signatures and interpolation classes before interpreting timing.

The diagnostic spike control was saved before changing the atlas. To reproduce it from the review tree use the 531574f2 versions of `gfx_psp_device_gu.c`, `gfx_psp_titania.h` and `gfx_psp_titania_dust.inc.c` in a separate source copy with the other presentation changes intact. Save that build's PRX, ELF and EBOOT under `scan-spikes/before` before rebuilding the candidate. Timing controls at different revisions are historical observations even when they use the same mode number.

The earlier local pilots were generated against 531574f2 with the midpoint hook moved to bit 25. `scan-base B16809984 B16809985` used that change alone. The local generators retained in `build/experiments/scanout/{pilot,pad}/pilot.py` selected three surfaces with bit 27 and current-tick input with bit 28 in the pad build. The first pilot ran `scan-pilot B151027713 B16809984 Z151027713 Z16809984`. The input experiment ran `scan-pad B16809984 B419463169 B151027713 Z419463169`. These mode numbers are specific to those binaries. The first capture after switching input can include a previous read. The later production path starts with current-tick input from boot.

```sh
d=build/experiments/scan-arena
python3 experiments/frame-pacing/prepare_arena.py "$d"
make -f Makefile -f experiments/actor-geometry/actor.mk -f "$d/arena.mk" -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp
PACE_BUILD="$d" PACE_FIRST=540 PACE_LAST=1100 bash build/experiments/scanout/run.sh scan-arena K1090560001 K1090560000
PACE_BUILD="$d" bash build/experiments/scanout/run.sh scan-alloc B1090551808 B1090551809
PACE_BUILD="$d" bash build/experiments/scanout/run.sh scan-alloc-control B1090551809

d=build/experiments/scan-spikes
python3 experiments/frame-pacing/prepare_spikes.py "$d"
make -f Makefile -f experiments/actor-geometry/actor.mk -f "$d/spikes.mk" -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp
bash "$PACE_BUILD/run.sh" scan-overlay Z3238035456 Z1090551808
PACE_BUILD="$d" PACE_FIRST=540 PACE_LAST=660 bash "$PACE_BUILD/run.sh" scan-spikes K1090560000
bash "$PACE_BUILD/run.sh" scan-ge Z16809984
PACE_BUILD="$d" PACE_FIRST=588 PACE_LAST=628 bash "$PACE_BUILD/run.sh" scan-smoke-before K16818176

# Rebuild the spike diagnostic with the resident atlas before these three runs
export PACE_BUILD=build/experiments/scan-spikes
PACE_FIRST=540 PACE_LAST=660 bash build/experiments/scanout/run.sh scan-resident K1090560000
PACE_FIRST=588 PACE_LAST=628 bash build/experiments/scanout/run.sh scan-smoke-after K16818176
PACE_FIRST=540 PACE_LAST=1100 bash build/experiments/scanout/run.sh scan-resident-long K1090560000

PACE_BUILD=build/experiments/scan-spikes/before PACE_FIRST=540 PACE_LAST=1100 bash build/experiments/scanout/run.sh scan-before-long K1090560000
PSPLINK_HOSTFS=build/experiments/scanout/hostfs PACE_BUILD=build/experiments/scan-spikes bash build/experiments/scanout/run.sh scan-final B1090551808
c=build/experiments/frame-pacing/captures
python3 experiments/frame-pacing/scanout.py "$c"/scan-ab/{B*,Z*}/
python3 experiments/frame-pacing/report.py "$c"/scan-ab/B1090551808
python3 experiments/actor-geometry/report.py "$c"/scan-ab/B*/ --leaves 0 --compare --ticks 870 900
python3 experiments/actor-geometry/report.py "$c"/scan-check/B1090552320 --ticks 870 900 --leaves 8
python3 experiments/actor-geometry/report.py "$c"/scan-mac/K* --ticks 732 758 --leaves 0
python3 experiments/actor-geometry/report.py "$c"/scan-visual/Z{16809984,553680896} --leaves 0 --compare --images
python3 experiments/actor-geometry/report.py "$c"/memory-vme-check/Z16809984 "$c"/scan-visual/Z16809984 --leaves 0 --compare --images
python3 experiments/actor-geometry/report.py "$c"/scan-visual/Z16809984 "$c"/scan-ge/Z16809984 --leaves 0 --compare --images
python3 experiments/actor-geometry/report.py "$c"/scan-overlay/Z{3238035456,1090551808} --leaves 0 --compare
python3 experiments/actor-geometry/report.py "$c"/scan-smoke-{before,after}/K16818176 --leaves 0 --compare --images
python3 experiments/frame-pacing/scanout.py --tick 596 "$c"/scan-{spikes,resident}/K1090560000
python3 experiments/frame-pacing/scanout.py --tick 596 "$c"/scan-{before,resident}-long/K1090560000
python3 experiments/actor-geometry/report.py "$c"/scan-{before,resident}-long/K1090560000 --ticks 620 1100 --compare --leaves 0
python3 experiments/frame-pacing/scanout.py "$c"/scan-final/B1090551808
python3 experiments/frame-pacing/test_fire_smoke.py
python3 experiments/frame-pacing/test_scanout.py
ASAN_OPTIONS=detect_leaks=0 python3 experiments/frame-pacing/test_arena.py
sh tests/psp/run_frame_pacing.sh
cc -std=c11 -O2 -Wall -Wextra -Werror -Wno-pointer-to-int-cast experiments/frame-pacing/test_ownership.c -o /tmp/sf64-ownership && /tmp/sf64-ownership
python3 experiments/frame-pacing/prepare_latency.py /tmp/scan-latency
git diff --check
```
