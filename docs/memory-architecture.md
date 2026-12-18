# Presentation latency and memory architecture at 222/111 MHz

Working tree based on `ge-optimisation` at [f4f439a8](https://github.com/TheMrIron2/sf64-psp/commit/f4f439a85fc0e527ab0f839ce9cb8e84f9f26c55). The target is a new presentation every display interval, GU Fast, 480 × 272 widescreen, original simulation cadence and reliable Async audio. 333/166 is a control. All new hardware results below are short PSPLink runs on one PSP Go. The only production change evaluated here is opening the existing VME envelope path.

## Decision

1. **Keep the production VME envelope available at 222.** The previous build ran the scalar ME interpreter there even with Async active. In a single diagnostic binary, alternating only the interpreter argument reduced the Bolse audio wait by 4.81 ms and the matched heavy Fresh frontend by 1.80 ms on average. Both orders improved presentation. Confirm audio quality and other core images separately.
2. **Measure and remove the burst of object work first.** In the original Bolse worst window the Fresh frontend alone averaged 21.26 ms. Object time accounts for 78% of its rise over the rest of the capture. Even silencing audio leaves misses. With VME, the same late scene still needs about 19 ms of Fresh frontend before allowing for simulation, final sync or swap.
3. **Account for the whole display interval.** A completed swap can be replaced before the next VBlank observation. Scheduler misses, late swaps, repeated observations and tearing measure different failures. A 333 control had zero scheduler misses and 22 repeated observations.
4. **Test shared traffic as an amplifier.** Audio changes the cost of matched graphics work. These data cannot divide the effect between memory arbitration, cache maintenance, runnable time, interrupts and changed overlap. The strongest test is equal-duration ME work with controlled memory placement and phase. A whole local PCM cache comes much later.

## How a deadline is spent

The VBlank observer period is about 16.683 ms, or 59.94 Hz. At 222 MHz that gives 3.704 million Allegrex cycles per VI and about 1.852 million nominal bus clocks. Two VIs give 33.366 ms or 7.41 million CPU cycles. Bus clocks alone give no usable bandwidth figure. Relative to 333/166, unchanged CPU cycles take 1.50× as long and bus clocks 1.496×. A deterministic 12 ms CPU path can become 18 ms without any new contention.

Follow [sys_main.c](../src/sys/sys_main.c), [frame_scheduler.c](../src/psp/frame_scheduler.c), [platform.c](../src/psp/platform.c), [frame_interpolation.c](../src/psp/frame_interpolation.c) and [renderer_bridge.c](../src/psp/renderer_bridge.c).

| Event | Dependency and consequence |
|---|---|
| VBlank thread observes VI, posts event | Local VI and hardware vcount can diverge. Delayed wakes advance deadlines by whole intervals. The missed count excludes the one instance just admitted. |
| Graphics thread advances simulation when due | Normally every second VI. Catch-up is bounded to two ticks. Simulation builds a new display list in a free pool. Two pools permit some overlap, with fences for reuse and shared state. `Graphics_PrepareTask` includes a real whole D-cache writeback. |
| Fresh or render-only Replay dispatched | One render in flight. Replay still interpolates, traverses and submits work. The usual pair samples the midpoint then the current state. Losing one slot changes the mix and subsequent pressure. |
| Render thread runs frontend and streams GU | Simulation (graphics thread), rendering (main thread) and audio production share one Allegrex. Their OS priorities 40, 70 and 80 [map](../src/psp/ultra_reimpl.c) to PSP 97, 86 and 82. Audio can preempt rendering. The output thread runs at 0x18. A wall interval can include preemption and memory stalls. GE execution overlaps list construction. |
| Finish, GE sync, overlay, swap | The final wait measures the uncovered tail. A short wait can coexist with expensive GE traffic throughout the frontend. Immediate buffer change can split a scan. |
| Separate audio producer, ME and blocking output | Backpressure, ownership handover and the completion interrupt can affect CPU scheduling even when no render code explicitly waits on the ME. |

Record an absolute intended scan boundary for every requested slot, including dropped ones. For a completed attempt measure signed slack = boundary time − buffer-ready time. Decompose elapsed time into wake lateness, simulation or dependency delay, dispatch queueing, frontend, final GE wait and post-sync work on one timeline. Split CPU intervals into running, blocked and preempted where possible. Do not add concurrent service times. For a pair of VIs both total resource demand and each dependency chain must fit. Late simulation can consume the Fresh budget before rendering starts. A slow Fresh can then displace Replay, giving two swaps very close together after a gap.

## Reanalysis of the original captures

Local `fast222-sp-*` captures reproduce the [campaign table](optimisation.md) with one diagnostic PRX (SHA-256 `3bae6c7fdc1d771f1f8ea226c746055d45daed23199170d444df3b50556b35cf`). The recorded source head is `200124a6`. A head hash does not identify uncommitted source. Treat this as a historical binary. All four report GU Fast, wide, 222/111, Async, immediate swaps, no dropped rows, failed submits, reported ME errors, starvation or output errors. Simulation ran at roughly 29.955–29.968 ticks/s.

[latency.py](../experiments/frame-pacing/latency.py) reads the [frame-pacing format](../experiments/frame-pacing/report.py). Times below are wall milliseconds, inclusive interpolated percentiles. Worst means the slowest **30 intervals** between 31 consecutive swap ends. Class means for a window use the 30 ending frames. Window selection changes between treatments, so compare fixed ticks as well.

| Stage, ticks, mode | Swaps, rate/s | Worst/s, tick endpoints | Fresh/Replay mean | Worst F/R count | Worst F/R mean | Simulation mean → worst-window mean |
|---|---:|---|---:|---:|---:|---:|
| Macbeth 540–1100 K25206784 | 929, 49.70 | 35.26, 732–758 | 16.73 / 12.63 | 26 / 4 | 21.58 / 18.96 | 5.49 → 6.30 |
| Zoness 520–1080 Z16777216 | 1019, 54.50 | 42.34, 1049–1070 | 13.88 / 10.55 | 21 / 9 | 17.68 / 11.11 | 7.53 → 7.31 |
| Bolse 600–900 B16777728 | 567, 56.54 | 33.27, 870–897 | 11.03 / 6.16 | 27 / 3 | 21.26 / 12.92 | 8.01 → 9.19 |
| Titania 3250–3800 D16818688 | 1071, 58.28 | 43.10, 3779–3800 | 12.64 / 8.68 | 21 / 9 | 15.63 / 14.24 | 5.24 → 8.27 |

| Stage | Swap interval p95 / p99 / max | Fresh frontend p95 / p99 | Final GE wait p99 | Fresh admission VI to start mean | To swap mean / p99 | Crossed next observer |
|---|---:|---:|---:|---:|---:|---:|
| Macbeth | 27.87 / 33.46 / 57.13 | 21.61 / 24.86 | 0.60 | 11.98 | 29.57 / 48.71 | 556/556 |
| Zoness | 26.78 / 28.46 / 49.75 | 18.37 / 19.98 | 1.49 | 13.15 | 28.00 / 40.59 | 560/560 |
| Bolse | 30.22 / 33.00 / 34.12 | 21.23 / 24.09 | 0.68 | 9.50 | 21.41 / 41.42 | 228/300 |
| Titania | 26.69 / 28.74 / 49.76 | 18.34 / 19.92 | 0.74 | 7.04 | 20.63 / 37.69 | 405/550 |

Admission VI is `currentVi` recorded at DISPATCH, joined to stable observer timestamps. Crossing the following observation is a phase diagnostic. The original due VI may already have passed and a pipelined renderer can have a fixed offset. These are neither optical latency nor independent counts of lost frames.

| Stage | WAKE_END presentation / simulation misses | Zero-VI swap intervals | Same generation at adjacent known VBlanks | Fresh object ms outside → inside | Effects ms | GU bytes |
|---|---:|---:|---:|---:|---:|---:|
| Macbeth | 191 / 4 | 73 | 263/1116 | 9.08 → 10.54 | 1.38 → 4.01 | 29,702 → 34,076 |
| Zoness | 101 / 0 | 104 | 205/1118 | 5.43 → 8.05 | 1.09 → 1.69 | 26,324 → 29,866 |
| Bolse | 33 / 0 | 165 | 198/597 | 1.28 → 10.06 | 0.19 → 1.04 | 21,890 → 34,847 |
| Titania | 29 / 0 | 258 | 285/1091 | 4.68 → 7.40 | 1.07 → 1.52 | 22,534 → 42,370 |

Whole-trace wake totals include boundary events excluded by the actor report's open-left swap interval (191/100/32/28). The actor report also uses a different percentile convention. For repeats, [swaps_and_display](../experiments/frame-pacing/report.py) associates a physical draw address with a render generation after swap. Require adjacent hardware counts, stable count inside blank, known address and no swap in progress. Unknown pairs leave the denominator. A frame missing from these samples might have appeared on part of a scan.

**Bolse illustrates both failures.** Of 199 two-VI gaps, 164 were followed by a zero-VI gap. Only 134/300 Fresh generations were observed, against 267/267 Replays. In the slowest window 23 actor-report presentation deadlines were missed. Fresh increased from 10.017 to 21.257 ms. Objects added 8.776 ms, effects 0.852 ms and the HUD/backdrop bucket about 0.70 ms. More submitted data supports a workload burst. Scene timers include stalls and interruptions. Identify object types, geometry and state transitions before blaming a specific actor or assigning all 8.776 ms to arithmetic.

### Three measurement traps

* [The actor hook](../experiments/actor-geometry/hooks.py) consumes bit 24 as `PACE_RETAINED_REPLAY_MIDPOINT`. [The fixture](../experiments/frame-pacing/trace.inc.c) also uses that bit for 222 MHz. The hook subtracts one VI during capture. Original Bolse recorded 300 samples at 0 and 267 at 0.5. With independent controls the first new baseline had 300 at 0.5 and 272 at 1.0. Equal motion signatures can conceal wholly different interpolation. Bit 15 also controls secondary clock seeding and differs across old runs. Bit 9 enables additional actor sampling in supported scenes. Bit 23 changes image capture on Macbeth.
* [Pace_GeImage](../experiments/ge-optimisation/capture.inc.c) can copy 261,120 bytes of uncached RGB565 **after sync and before swap**. Post-sync tails above 10 ms occur at Macbeth ticks 548, 817, 819, 820, 822, 825, 828, 1090, Zoness 540, 925, 1040, 1060, 1070 and Titania 3258, 3525, 3790. None occur on Bolse. Zoness's last two cost 23.87 and 21.97 ms and Titania's last 24.99 ms. Excluding windows touching such a tail or the two following positions leaves the first and third stage minima unchanged, Zoness 43.20 at 780–801 and Titania 45.80 at 3757–3777. This sensitivity check selects different work and cannot undo downstream scheduling. Disable copies for timing and capture visuals separately.
* The diagnostic reserves 49,152 × 28 = 1,376,256 bytes for events and up to 2,611,200 for images. Recording masks interrupts briefly. PCM sampling every 32 blocks runs under a lock. Overlay and extra probes alter workload, layout and potentially the PCM tier. Hardware-counter and other profiling configurations can disable pinning and scratchpad execution. Verify the map, live scratch targets and actual heap choices in **both** arms. No clean worker service samples exist in these four traces.

## New PSPLink controls

The connected Go reported devkit `06060110`. USBHostFS and PSPLink were active and the module list included TempAR. One reset per arm, no intentional input, Bolse fixture shield protection, GU Fast, overlay built in, 16:9 except explicit checks, 60/30 presentation/simulation policy. [main.c](../src/psp/main.c) requests 333/166 before predecode and boot. The fixture changes clocks at startup in `Pace_BootLevel` at system frame 180. These are warm 222 measurements. They do not qualify boot at 222, arbitrary live frequency transitions or a retail Memory Stick launch. The production clock request is unchanged.

**Silence during the test.** The Off arm deliberately wrote `audio_mode=off` to its own HostFS settings. The worker stayed available (`me_start=me_end=1`) with zero submitted and played blocks. [settings.c](../src/psp/settings.c) also starts at Off without a usable setting. [audio_thread.c](../src/audio/audio_thread.c) clears the buffer instead of synthesising in that mode. Switching the test back to Async restored submissions, completed output and nonzero PCM. Check requested mode, applied mode, ME state, job counts, output return codes and actual sound separately. Silent PCM and a silent speaker with nonzero PCM need different investigations. No change to user defaults is needed to reproduce this control.

### Separate clock and sample time

For the unmodified production worker, move the interpolation hook alone to bit 25 in the generated copy. Hold bit 15 set, disable actor sampling. A = normal `B16809984`, B = shifted `B50364416`. Pair in order AB then BA. Full Bolse window 600–900, heavy subset Fresh [870,900).

| Arm | Swaps/s | Worst/s | Scheduler misses | Fresh mean | Heavy Fresh |
|---|---:|---:|---:|---:|---:|
| A1 | 56.96 | 34.54 | 28 | 10.760 | 20.606 |
| B1 | 56.89 | 33.65 | 29 | 10.812 | 20.922 |
| B2 | 56.97 | 34.52 | 28 | 10.672 | 20.380 |
| A2 | 56.97 | 34.66 | 28 | 10.798 | 20.875 |

All 300 Fresh signatures agree against A1, but zero A/B interpolation samples match. Little consistent throughput effect here. Frame age and comparisons at a given pose still change. The signature covers a subset of player/path/state fields. It omits object populations, sound commands, much of the RNG state and GE input.

### Screen the effect of audio

Same PRX and normal interpolation. All 30 heavy Fresh signatures and phases agree and the mean list span is 37,655.2 bytes in every cell. Each range represents separate runs. Unbalanced counts make this an exploratory contrast.

| Clocks | Audio | Heavy Fresh ms | Full rate/s | Worst/s | Misses | Adjacent repeats |
|---|---|---:|---:|---:|---:|---|
| 333/166 | Off | 10.112 | 59.87 | 59.13 | 0 | 2/599 |
| 333/166 | Async, VME eligible | 11.962 | 59.87 | 58.92 | 0 | 22/599 |
| 222/111 | Off | 15.683, 15.680 | 59.03 | 50.65, 50.62 | 8 | 43/599, 40/595 |
| 222/111 | Async, scalar ME | 20.606, 20.875, 20.888 | about 57 | about 34–35 | about 28 | A1 196/594 |

Off scales by 1.55×, close to the ordinary clock ratio. Async scales by 1.74×. The 222 increment is 5.11 ms against 1.85 × 1.5 = 2.78 ms expected from proportional scaling, an excess of about 2.33 ms. **This factorial comparison silently changed algorithms.** The old submission checked T2, devkit and both clocks on every job, then the worker checked the witness again. At 222 the VME could never issue. Off also removes producer work, output demand, interrupts and queue pacing, while the idle ME still polls. This is a practical upper-level control for removing audio, unsuitable as a direct estimate of DDR cost.

### Change one interpreter argument

The [reproduction hook](../experiments/frame-pacing/prepare_latency.py) uses the revised worker. Both arms initialise the VME. Bit 26 passes NULL to the interpreter to force scalar execution. Otherwise the normal envelope storage is supplied. Group and voice counts accumulate locally and are published at completion in spare words of the same mailbox line. Counting successful groups adds work in the accelerated arm. No per-voice CPU callback. This is a different PRX from the first screen.

| Run order at 222 | Full rate/s | Worst/s | Misses | Repeats | Swap p95 / p99 | Fresh p99 | Heavy Fresh | ME wait mean / p99 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| VME 1 | 57.61 | 38.89 | 22 | 162/598 | 28.76 / 30.63 | 21.68 | 19.018 | 9.669 / 10.943 |
| Scalar 1 | 57.10 | 34.83 | 27 | 202/598 | 29.31 / 31.94 | 23.24 | 20.593 | 14.475 / 16.505 |
| Scalar 2 | 56.92 | 34.40 | 29 | 204/595 | 30.10 / 32.29 | 23.70 | 21.117 | 14.486 / 16.512 |
| VME 2 | 57.63 | 39.03 | 22 | 159/597 | 28.84 / 30.51 | 21.51 | 19.099 | 9.676 / 10.919 |

All arms match 30/30 on heavy Fresh motion and interpolation, with the same 37,655.2 mean bytes. Heavy object time alone falls from 10.15/10.47 to 9.15/9.14 ms. Replays available for comparison vary. Each enabled run reports 3,649 groups and 34,970 voices across 304 observed wait ends, both scalar runs zero groups. No latched failures, ME errors, reported starvation or output errors. All ten periodic PCM samples per arm were non-silent. The wait includes residual service, thread wakeup and completion handling. It cannot be subtracted from the render timeline as reclaimed CPU time.

**Where did the overlap go?** Intersect each of those 30 Fresh frontend spans with complete audio-thread intervals in the trace. The audio task encloses both waits. Subtract their intersections from its intersection only, never from renderer wall time.

| Mean concurrent wall ms per heavy Fresh | VME 1 | Scalar 1 | Scalar 2 | VME 2 |
|---|---:|---:|---:|---:|
| Inside audio task | 19.010 | 20.585 | 21.109 | 19.092 |
| Waiting for ME and completing | 7.038 | 11.856 | 12.669 | 7.239 |
| Waiting for PCM space | 11.154 | 7.896 | 7.585 | 11.031 |
| Remaining audio task interval | 0.818 | 0.833 | 0.855 | 0.822 |

The worker was still running at all 304 wait entries per arm. The producer spent more time waiting for the playback queue with VME. The similar residual makes a large direct saving in producer code during rendering less plausible. These are simultaneous time spans, including blocked threads. They cannot resolve interrupt cost, actual ME stop time, stall cycles or which side of a shared bus waited. Merely seeing an audio task overlap a slow frame has almost no discriminatory power here.

A 333/166 check in this same binary produced 11.875 ms heavy Fresh, 6.454 ms mean wait, 59.87 swaps/s and 22/599 repeats. At 222 with VME these now scale by 1.60× and 1.50× respectively. The 222 heavy frontend still exceeds a single VI by about 2.38 ms, or 0.53 million CPU cycles of elapsed time. The comparison to Off crosses binaries. A clean replicated 2 × 2 with scalar and VME at **both** clocks is still needed.

The 222 Bolse 4:3 regression ran 3,637 groups in 303 observations at 56.53 swaps/s. The 222 Zoness wide check ran 5,002 groups in 567 observations, 566 played blocks, 18/18 sampled non-silent, 58.07 swaps/s and 395/1113 repeats. Its five post-sync spikes remain. Both checks and the 333 run had zero reported failures. They establish activity, without proving perceptual fidelity, long-run stability or performance changes relative to the old binary.

### Production eligibility and failure boundaries

The only policy removed in [audio_me.c](../src/psp/audio_me.c) is the envelope device, version and frequency whitelist. Boot still needs a recognised core and a live worker. The normal worker initialises once on first use. Check the linked core mapper for both clock enables, copy, writeback-invalidate and invalidate. A zero offset resolves to the core base and would jump into unrelated code. Both tables in this installed archive have nonzero targets for these five calls, despite differing header table data. Check the actual binary when updating the library. Entry presence cannot establish instruction or register compatibility.

Keep the [interpreter's group eligibility and guarded gather](../src/psp/audio_envelope.h). Two to 24 compatible 176-sample voices share transfers. A missing mapping leaves the scalar ME available. A detected execution or transfer failure latches off acceleration, with scalar recovery for the uncommitted group. A wedged core or partially committed list cannot safely be replayed wholesale. Off, Sync, unavailable ME, profiling and legacy diagnostic builds have different paths. `PSP_VME=1` selects historical experiments. Normal production uses zero. The Go data do not validate the older IMG machine, other firmware or suspend during issue.

## Where the traffic can meet

### Allegrex, DDR and scratchpad

Use the [PSP survival guide](https://github.com/TheMrIron2/psp-survival-guide/blob/main/optimisation.md) for placement strategies and Henrik Rydgård's hardware tests for scale. [Memory](https://www.ppsspp.org/docs/psp-hardware/cpu/memory/) and [cache measurements](https://www.ppsspp.org/docs/psp-hardware/cpu/caches/) describe 16 KiB each of I and D cache, two ways, 64-byte lines, 128 sets. Addresses 8 KiB apart share index bits 6–12. Three frequently reused lines competing in a set can thrash with a small total working set. Physical DDR starts at 0x08000000, ordinary user RAM around 0x08800000. The 32 MiB original and 64 MiB later capacities include reserved memory. User alias bit 30 bypasses cache. Dirty cached aliases can overwrite newer uncached data. Write back before a reader, relinquish dirty lines before a device writes, invalidate before consuming new data, order publication, and keep unrelated writers off the same line.

At 222 the idle sequential/scattered miss scale is roughly 55/70 cycles, with dirty replacement adding about 48. Cached stores can allocate lines. Uncached writes benefit from a small store buffer, and intervening reads can drain it. A measured whole D-cache writeback of 3,670–8,050 cycles is about 17–36 µs. A single such call has little explanatory power for an 11 ms burst. Count repeated maintenance, subsequent refills and competing traffic too.

[DMA and GE interference measurements](https://www.ppsspp.org/docs/psp-hardware/cpu/bus/) provide a useful positive control. During a stretched 256² 32-bit bilinear sprite sourced from DDR, scattered CPU RAM misses went from 74 to 123 cycles, uncached RAM stores from 6.4 to 59 and uncached scratch reads from 13.5 to 54. VRAM sourcing largely spared those CPU accesses. At 222, 1,000 exposed misses at that increment would cost 0.22 ms, or 10,000 exposed stores 2.37 ms. These are illustrative separate sensitivities under extreme load. They cannot be applied to every list word or attributed to the ME. The same study measures blocking RAM-to-RAM `sceDmacMemcpy` near 126 MB/s plus 36 µs setup and CPU uncached reads rising from 42 to 142 cycles during the copy. A 4 KiB copy alone budgets about 69 µs before cache work. Avoid small per-object DMA and test bulk transfers outside critical overlap.

[75a4c28c](https://github.com/TheMrIron2/sf64-psp/commit/75a4c28c34bae29d97d6cc018306c53562027303) changed both placement and validation costs. The [packer](../src/psp/gfx/scratchpad_code.py) and [runtime](../src/psp/gfx/gfx_psp_scratchpad.c) use 12 slots in 16 KiB at 0x00010000, uncached alias 0x40010000. 14,852 instruction bytes occupied 15,360 packed bytes at that commit. Relocation and branch checks, RAM targets, four sentinel words, reinstall and I-cache invalidation replace brittle size checks and an expensive repeated scan. Full pinned GU/unified builds opt in automatically. Reported isolated Fresh/Replay savings were Macbeth 1.22/1.67, Zoness 1.76/2.59, Titania 0.53/2.26 and Bolse 0.12/0.51 ms. The larger campaign deltas include other changes. Execution here still interacts with caches and the bus. Separate faster refill, changes in conflicts and check overhead by holding dispatch and sentinels fixed and varying only target location. Budget any data reservation against lost code slots.

The rebuilt unified ELF has 10,556,236 text, 6,647,724 data and 5,341,324 BSS bytes (22,545,284 total by `psp-size`). This includes embedded assets and statics, before dynamic allocations, loader overhead, stacks and fragmentation. `gGfxPools` together occupy 0x55aa0 and `gAudioHeap` 704 KiB. High-memory packaging and dynamic heap rules cannot guarantee any tier on a PSP-1000. Log largest contiguous allocation and free memory at boot, after each arena, scene peak and teardown.

### GE eDRAM and the list producer

[GU device](../src/psp/gfx/gfx_psp_gu_device.c), [texture manager](../src/psp/gfx/gfx_psp_gu_texture.c), [PSPSDK GU](https://github.com/pspdev/pspsdk/tree/cc6ecbba5c06c96263934641cbcf3303c50b6158/src/gu) and [reverse-engineered GE driver](https://github.com/uofw/uofw/blob/master/src/kd/ge/ge.c) establish several separate budgets.

* Two RGB565 colour surfaces plus depth use 3 × 512 × 272 × 2 = 835,584 bytes. At 0x04000000 a 2 MiB GE aperture leaves 1,261,568 bytes, exactly the texture cache limit. The device queries size, the manager budgets 128 slots and a separate 2 MiB RAM path. A larger GE mapping on some later systems is a separate firmware question from ME RAM. Check actual reported, usable and budgeted sizes. Do not force a kernel remap. A third colour buffer would cost another 278,528 bytes and can increase spills.
* The [GE texture cache](https://www.ppsspp.org/docs/psp-hardware/gpu/texture-cache/) holds 64 tiles of 16 bytes × 8 rows = 8 KiB. A 64² RGBA8888 texture already spans twice that. Swizzle, format, locality, address conflicts and reuse after modification matter. GE texture flush, CPU writeback and list completion solve separate problems. Compare hot spill textures in RAM and VRAM with identical pixels. Then test native narrow formats or indexed reuse only where alpha, palette and filtering remain correct.
* The main RAM GU list is 1 MiB, the HUD sublist allocation 96 KiB. `GU_DIRECT` streams via an uncached alias. The custom fast draw path updates the stall address early and in batches of eight. `sceGuFinishId` returns the main span including space jumped over for inline data. It omits separate HUD execution, pointed-to retained vertices, indices, texture reads, depth and blending traffic. 37,655 bytes per heavy Fresh is about 9,414 words. Even 60 such lists/s is only 2.26 MB/s of logical list span. Serial stores and simultaneous consumption within a few milliseconds are the concern. Measure span, actual commands, inline bytes, external unique lines and repeated fetch demand separately.
* Retention eliminates conversion and posting work but leaves GE reads. Interleave a short publication batch with expensive CPU work, or coalesce compatible state across a larger static region. Compare a fixed list with earlier/later stall updates to distinguish GE starvation from CPU pressure. Preserve completion fences. The [campaign](optimisation.md) rejected per-mesh GU_CALL despite 0.70 ms Replay gain because Fresh grew 1.27–2.90 ms. Synchronous per-mesh ME lighting also regressed. Neither result supports more fine-grained handoffs.

## ME memory is already in use

### Mapping and strength of evidence

The [custom core](https://github.com/mcidclan/psp-media-engine-custom-core/tree/fe871e12754060f3b42fbca6b251bb8ee3ade453) and installed mapper headers provide stronger evidence about this boot path than a capacity table. The [ME overview](https://www.psdevwiki.com/psp/Media_Engine) and survival guide support a nominal 2 MiB on the original machine and 4 MiB later. Neither quantity is an allocation contract. Addresses here are from the ME's perspective unless specified.

| Resource | Evidence and limits |
|---|---|
| Local eDRAM | `hw-registers.h` defines base zero and masks 0x40000000 for uncached user, 0x80000000 cached kernel and 0xA0000000 uncached kernel. The bootstrap in `me-core.h` sets SP to 0x80400000 for the T2 witness 0x279c637c at 0x88300018, otherwise 0x80200000. The supported older IMG witness is 0x279c1d44. The stack grows downward. These are strong endpoint conventions. Do not turn the default branch into a model detector or assume Allegrex can dereference local addresses. |
| Core and application | Reset handler at 0xbfc00000, mapped core at 0x88300000 in shared memory, application worker and normal data in the PRX. The ME executes scalar MIPS code without the Allegrex VFPU. Inspect compiler helpers and calls. Standard kernel services and arbitrary libc or VFPU code cannot be assumed safe on the worker. |
| Cache | The mapper uses 64-byte ranges. Its all-cache routines sweep an 8 KiB index span with multiple operations. That does not determine usable associativity, replacement or hit latency on every model. Measure stride, alias, cacheable versus uncached and read-after-DMA explicitly. Local memory can still incur cache conflicts. |
| Firmware | [MIST](https://github.com/mcidclan/psp-media-engine-mist/blob/5c5743fcfbd237e43b40e783d314a1f8edbe1b60/me-mist.c) uses local syscall structures around 0x003ce870 or 0x0018a210. Its firmware-hosted tasks must yield the core for sleep and other calls. This differs from SF64's custom reset. Those addresses demonstrate competing uses, without proving identical reservations under this bootstrap. |
| Transfers | [MIST source and dmacplus.h](https://github.com/mcidclan/psp-media-engine-mist/tree/5c5743fcfbd237e43b40e783d314a1f8edbe1b60) illustrate directional system-controller/ME transfers with privileged setup. [VME controller research](https://github.com/mcidclan/psp-media-engine-cracking-the-unknown/blob/main/0x440ff000.md) and [our transfer trials](VME.md) demonstrate separate VME transfers involving local and main memory. Neither proves general GE, ordinary DMAC or DAC access to a local C pointer. Prefer ME loads from published DDR for the first small copy. |
| VME | Eight reported 2,048-word rings with 24-bit values exposed in 32-bit slots. BASE 0x44000000 and TOP 0x44020000 are views, control near 0x440ff000. Keep word offsets and byte addresses distinct. Rings, registers and outstanding DMA have one owner. This is separate from the local allocator and from GE VRAM. |

In the unified ELF `meLibOnProcess` reserves 11,688 stack bytes. This is **already local** under the inspected bootstrap. [Envelope storage](../src/psp/audio_envelope.h) includes two 106-word contexts (848 bytes), replay PCM for 24 × 176 × 2 = 8,448 bytes and four guarded 240-sample rows (1,920 bytes). Moving this again cannot save DDR traffic. Each completed group gathers 4 × 176 × 2 = 1,408 useful bytes locally before commit. The first Bolse run's 3,649 groups imply 5.14 MB of useful gather over the window, **not** DDR bytes. The 480-byte row stride means adjacent guards can share a line. Keep transfers serial or pad before overlap. Never recycle a destination after an ambiguous timeout.

Earlier [AGU results](VME.md) measured 192-word input transfers at 3,080 versus 1,218 Count ticks from main versus local and outputs around 511 versus 513. Direction matters. A generic FIR trial spent 31,246 ticks overall for 509 of compute. Those counts are kernel-specific. The current envelope scatters inputs and gathers guarded outputs, so applying the input ratio to the whole job would be misleading.

### The shared path left to improve

1. [audio_pcm.c](../src/psp/audio_pcm.c) selects 128/256/512/1024/2048/4096/6144 KiB ceilings at startup. With the allocation held it probes 4 MiB contiguous reserve through 1 MiB and 12 MiB above. The large generated selection has 116 entries and 5,673,376 payload bytes. Runtime selection requires telemetry. The producer resolves notes, including history, and puts stable DDR addresses into ordinary loads. Prepared data are immutable after initial writeback. See [audio-assets.md](audio-assets.md) for loop restart, pitch splits, changed books and decoder fallback.
2. [audio_synthesis.c](../src/audio/audio_synthesis.c) builds commands. [Audio specifications](../src/audio/audio_context.c) 2/4/10/14 for Titania/Zoness/Bolse/Macbeth have 22 notes, two buffers and six synthesis slices. At full rate the two stereo reverb rings together budget about 28/28/24/26 KiB respectively (window units × 64 × 4 bytes). A full read and write of two rings per 1,056 frames implies 16,896 logical bytes. Count actual commands, wraps and skipped starts. Downsampled configurations can involve CPU updates.
3. [Submission](../src/psp/audio_me.c) scans operands, merges aligned ranges, allows 16 inputs before whole writeback and 512 writes before whole writeback-invalidate on completion. The quiet 64-byte uncached mailbox publishes list address, count, state and ownership flags. The worker scans commands for invalidation, including loads of already prepared data, interprets, then scans for writes and writes back the entire [mixer state](../src/psp/audio_mixer.c). `sRspaStorage` occupies 7,424 bytes or 116 lines, including 7,056 bytes of emulated DMEM. At 30.3 jobs/s the full span represents only 225 kB/s per pass. Dirty evictions, repeated walks and churn are separate. Historical input overflow was frequent. Recount after PCM and at 222 before tuning the limit.
4. Sync orders publication of IDLE before optional notification. A semaphore wakeup alone conveys no ownership. [5913b86f](https://github.com/TheMrIron2/sf64-psp/commit/5913b86fdb270209c4785b108c63798f162b693b) added a 64-iteration idle backoff. Idle polling still accesses a shared uncached line. Reducing service can actually increase idle traffic.
5. [Audio output](../src/psp/audio_output.c) reserves directly into a ring of eight blocks of up to 1,152 stereo frames (37,376 bytes including metadata). Target occupancy is three including the playing block. The blocking SRC path changes length per block. All new Async observations reserve 1,056 frames = 4,224 bytes at 32 kHz, 33.0 ms, every second task call. Output payload averages just 128 kB/s. A two-VI interval is 0.366 ms longer. If free-running, audio phase would traverse a block in about 90 blocks or three seconds. Test phase drift against queue depth and wake times before inferring periodic interference. Historical [capacity data](ME.md#scheduled-scalar-fir) of 2.818/3.383 ms for Aquas/Bolse at 333 with 528 frames cannot certify spare time for these jobs.

No general local heap, local PCM mirror or explicitly resident mixer was found in the production path. There is substantial local stack use, while the largest reusable mutable state still crosses ownership boundaries. Reducing ME DDR bursts could improve concurrent Allegrex tails even if ME service barely changes. The reverse is possible when a faster worker produces sharper bursts.

### What to try locally, in order

First build a **reservation map** for each supported core revision. Identify reset and exception storage, live firmware data, worker stack including interrupt depth, library allocations, DMA buffers and any sleep handlers from actual code. Record SP and high-water marks inside owned storage under worst synthesis, mode switching and faults. Start with a bounded worker-owned allocation in an isolated executable. Test distinct canaries and alias visibility only within known owned pages. Record the model separately from the witness, and verify both. No blind write sweep to discover capacity. Unknown maps, insufficient clearance or failed checks leave DDR in use.

| Candidate | Proposed trial budget, conditional on verified space | Payoff and rejection risk |
|---|---|---|
| Mixer and constant tables | 8 KiB for 7,424 B mixer plus 512 B resample table, guards extra | Avoid DMEM spills and repeated publication. Start with a private copy and copy back per job as a placement control. Then retain across jobs with explicit import/export. Reject if copies dominate or continuity is uncertain. |
| History and reverb | 32 KiB ring trial for these stages, separate capped 8 KiB history trial after census | Translate only complete ME-owned regions by offset. Prove last writer and every reader in load/save, CPU downsampling, reset and effect changes. Reject on aliases, wrap mismatch, unsynchronised CPU access or higher transfer count. |
| PCM | After the small trials, test 128 then 256 KiB for **both** core classes. Consider 512 KiB or 1 MiB only on a verified larger map. | Duplicate hot immutable samples at a quiet boundary. Keep DDR canonical for Sync and fallback. Rank by repeated 64-byte reads avoided per resident byte. Reject if fill or translation increases tail time. |
| Commands and code | First count rereads. Trial one compact command slab or one verified hot leaf at a time | A single copy can replace repeated scans only when misses recur. For code, audit relocations, GP-relative data, jumps, veneers, helpers and interrupt safety. Write back and invalidate I-cache before entry. Reject if normal I-cache already covers it. |
| Stack and VME staging | Already local. Measure stack clearance and row alignment first | Investigate scatter or staging reuse only if transfer traces justify it. Preserve rollback and exclusive ring ownership. |

These are proposed ceilings, not claims about available space. Even the smallest combined layout with a 128 KiB mirror would need 176 KiB plus guards, alignment, lookup metadata, existing stack and all firmware exclusions. No dependence on high-memory hardware. The historical Bolse working set of 914,112 prepared bytes could nominally fit a 1 MiB mirror. The Aquas/Bolse union of 1,272,832 bytes would not. The 5.67 MB selection exceeds either entire local store. A stage transition that refills 1 MiB at even a hypothetical 100 MB/s consumes 10.5 ms before lookup and publication. Never put it on a critical Fresh path.

For PCM, map validated DDR intervals to ME-private offsets including the preceding zero/history frame and rounded tail. Resolve at the ME load only when the entire request is covered. Never place a local pointer in a shared command. Initially skip **only** redundant read-only maintenance for proven immutable, aligned, published spans and preserve all checks for mutable neighbours. The current pool aligns its base to 64 and entries to 32. Consider shared boundary lines when selecting a subset. Preserve CPU mapping for changed books, voice recycling and scalar fallback. Measure address translation overhead against separately removing redundant publication with all data still in DDR.

[Th6uD1nk's VMEGC VADPCM sample](https://github.com/Th6uD1nk/vme2-next-level/tree/f9178abcf9096923ba0361f5f86a5a082928b438/samples/cpp/vmegc-vadpcm) illustrates local residual arrays, predictor grouping, vector precomputation, a short serial history chain on ME and batched reconstruction. The [reference](https://github.com/Th6uD1nk/vme2-next-level/blob/f9178abcf9096923ba0361f5f86a5a082928b438/samples/cpp/vmegc-vadpcm/gen_stream.py) rounds partial products differently from SF64. Its 24 streams, common book and 44.1 kHz workload differ from our cache hits. Feedback can amplify small errors. Only revisit after measuring compressed misses on low-memory devices, with identical streams through loops, clipping and long histories. Keep the existing [scheduled FIR](audio-resampling.md) as the integrated comparator.

### Lifecycle is the main cost of resident mutable state

[OOT's mixer](https://github.com/z2442/oot-PSP/blob/feb5c6ad123550c0c5b997433a3e624e589ae2da/src/port/psp/oot_psp_mixer.c) explicitly retains main RAM after startup hangs with local allocation plus VME enable/wipe. This is a reason for a 2 × 2 isolated cold-boot test (allocation yes/no × enable yes/no), followed by an order test, before combining them with real audio. It does not establish a hardware incompatibility. [OOT recovery](https://github.com/z2442/oot-PSP/blob/feb5c6ad123550c0c5b997433a3e624e589ae2da/docs/psp-suspend.md) separates firmware resume completion, verified worker entry and an actual command round trip.

SF64's linked weak `meLibOnSleep` and `meLibOnWake` are empty return stubs. The existing [retirement protocol](ME.md#worker-retirement-and-ownership) uses a 250 ms watchdog plus 10 ms recovery. That is fault containment, already several audio periods. A future design must handle these cases.

* **Grant.** Publish canonical DDR state with a generation and one owner. Import into the worker only after release. Keep a worker-private state pointer. Do not repoint the shared `sRspa` global into local memory. Include guard validation and auxiliary pointers.
* **Normal return, mode or level change.** Stop new grants, join the last command and all VME/DMA writes, export dirty histories and ring state, write back, sync and acknowledge the generation. Invalidate on Allegrex before Sync uses it. Treat queue commits and device ownership separately. If a data class needs this every job, cost it separately.
* **Sleep.** Quiesce before power loss. Drain or explicitly cancel queued audio and require an acknowledged stop. On resume completion restore clocks and device resources, verify the core and worker anew, rebuild local contents and re-prime the queue. Assume zero retention until tested. Exercise at idle, during gather and during transitions. This needs explicit lifecycle work beyond the current process-lifetime worker.
* **Fault.** No acknowledgement means no reuse of reachable commands, DMA destinations or mixer memory. On confirmed loss of sole-authority local state, restart from a coherent checkpoint or reinitialise audio at a safe boundary. Do not silently resume from stale DDR or repeat already committed saves. Preserve scalar CPU operation when no job was granted. Reject mutable residency until bounded recovery is demonstrated.

## Bounded local memory follow-up

A standalone [PSPLink probe](../experiments/me-local/README.md) verified a
64-byte-aligned, 32 KiB ME stack allocation and measured the cost of overlapping
shared DDR traffic on the PSP Go. The experiment used the installed custom core,
devkit `06060110`, mapper 2 and witness `0x279c637c`. The two-by-two startup
matrix passed at 222/111 with and without the allocation and explicit VME
enable/configure/wipe. The bootstrap ran its minimal VME setup in every arm.
Each arm began at the PSPLink bootstrap after reset. The result covers this cold
application start path on this device. Firmware-hosted tasks, suspend/resume and
the older core image need separate tests.

### Verified allocation and reservations

| Region or resource | Evidence |
|---|---|
| Reset and exception support | The linked reset code copies the bootstrap to `0xbfc00000`. Exception setup uses the shared word at `0xbfc00600` and points CP0 at a handler in shared executable memory. Its frame takes 24 bytes before callbacks. The external interrupt wrapper uses another 8. Production callbacks need their own stack accounting. |
| Core image and mailbox | The mapper reads the image witness at `0x88300018` in shared memory. The probe mailbox and DDR control live in the PRX. Allegrex reaches the ME only through the uncached mailbox. |
| T2 worker stack | Entry observed at `0x803ffff0`, consistent with the bootstrap's `0x80400000` stack top. The compiler reserves 32,960 bytes for the local probe frame. The guarded object starts at `0x803f7f40` and ends at `0x803fffc0` exclusive. Its 32 KiB payload starts at `0x803f7f80`. |
| Cached and uncached views | Distinct per-line values and both guards survived cached writeback to the kernel uncached alias, followed by uncached writes and cached reads after invalidation. The same check passed for the shared DDR control. Explicit VME startup and wipe preserved both windows. |
| IMG and other local pages | The recognized IMG witness is `0x279c1d44` with expected stack top `0x80200000`. This remains a source-level reservation. The probe validates the witness and entry stack before taking its large frame. Only the object owned by that frame was tested. |
| VME rings | The wipe operates on VME registers and ring storage. Production already holds envelope staging in a local stack frame that is 11,688 bytes in the audited ELF. The stack object test leaves the size and lifecycle of the rest of local eDRAM unqualified. |

The initial timing arm reached READY and completed the alias checks, then
timed out during the first register-only job. The accepted binary installs
the exception handler and explicitly initializes Count and Compare, then
checks that Count advances before reporting READY. Both changes went into the
same retry, so the timeout does not isolate a cause.

### Fixed-work DDR interference

The same ME kernel ran identical uncached loads and stores from local eDRAM or
shared DDR, one 32-bit read and write per 64-byte line. The 8 KiB and 32 KiB
working sets issued 1 KiB and 4 KiB of logical read plus write traffic per
burst respectively. Twelve bursts were scheduled roughly 650 µs apart.
Both placements were padded to the same 15.6 ms Count budget. The delayed
control moved the first burst to about 7.8 ms, after Allegrex had finished the
fixed read. The register control kept the same schedule and mailbox protocol.
There was no per-job completion interrupt or game workload. Checksums, guard
checks and HostFS I/O stayed outside the CPU measurement. All 420 timing rows
passed phase, data and overrun checks. The register arm and Allegrex wall clock
gave about 221 and 331 Count ticks/µs at 222 and 333 respectively.

| Reset run | CPU/bus | VME startup | Register control CPU read | 8 KiB overlap DDR − local | 32 KiB overlap DDR − local | 32 KiB delayed DDR − local | 32 KiB overlap − delayed placement effect |
|---|---|---|---:|---:|---:|---:|---:|
| timer-check | 222/111 | Off | 1672.0 | +38.5 | +153.0 | +1.5 | +151.0 |
| boot-222-11 | 222/111 | On | 1671.5 | +38.0 | +154.5 | +1.5 | +152.0 |
| repeat-222-10 | 222/111 | Off | 1671.0 | +39.0 | +156.0 | −3.0 | +162.5 |
| repeat-222-11 | 222/111 | On | 1673.0 | +36.5 | +154.5 | 0.0 | +143.0 |
| screen-333-10 | 333/166 | Off | 1094.0 | +17.0 | +69.0 | 0.0 | +69.5 |

Times are µs. Each effect is the median of twelve paired differences within a
launch. The phase-adjusted effect is calculated within each block before taking
its median. Each 222 run had a positive 32 KiB overlap effect in all twelve
blocks. The smaller dose and 333 control had individual differences of both
signs. These are repeated schedules on one unit. Their ranges are in the
[local summary](../build/experiments/me-local/summary.txt).

Shared DDR traffic can delay Allegrex work even with fixed ME job duration
and no completion IRQ. The effect increases with the tested dose and largely
disappears when traffic is moved outside the CPU interval. The 333 comparison
changes both clock domains and how many bursts the fixed CPU read can overlap.
The experiment deliberately bypasses data caches. It establishes a mechanism
and its size for this synthetic loop. Cached mixing and actual GE submission
still need matched gameplay measurements to apportion the multi-millisecond
frontend difference in Astra's report.

### First game placement trial

Reserve the 7,424-byte mixer state as a typed, 64-byte-aligned object in the
normal worker's lifetime frame. The 512-byte resample table is a separate
candidate. Keep its placement fixed for the initial comparison. Record the
production stack low-water mark across the interpreter, VME calls and exception
callbacks before increasing the worker reservation. Use the existing DDR
interpreter on an unqualified image or if local validation fails.

The mixer struct contains inline DMEM, ADPCM loop data and coefficient and
filter state. Operand histories, reverb, prepared PCM, output samples and
command lists still have their own physical addresses and stay in DDR. The
existing diagnostic `PspAudioMixer_ExecuteCommandListState` temporarily sets
the shared `sRspa` pointer and disables the production envelope argument.
Use an explicit state parameter for the production placement comparison so
the worker and CPU use their own pointers and both ME arms exercise the same
envelope path.

First copy the canonical state into the local object just before interpretation
and copy it back on successful guard and output validation. This keeps the
existing DDR handover and tests placement with the measured cost of two
7,424-byte transfers. Compare state, command stream, history and PCM against
the DDR arm. Measure copy overhead separately from interpreter work before
considering import on Async grant and export on acknowledged release.
Account for timeouts and sleep before giving local state exclusive authority.
A lost worker with newer local state requires an audio restart from coherent state.

Qualify the copy-backed pilot with paired Bolse runs at 222/111, wide GU Fast
and Async. Match work and interpolation in ticks [870,900) and compare
worker service, output-queue lead, Fresh timing and presentation deadline
misses. Confirm 4:3 and Off/Sync/Async transitions. Exercise resume and fault
recovery before any residency change. Delay PCM mirroring until cached mixer
placement and immutable-input maintenance have separate results.

See the [build and PSPLink commands](../experiments/me-local/README.md). The
accepted PRX SHA-256 is
`3384b01881f37cf9ba566bc7b67684fbf341a06d819fbc1a9d452a4ae839fc9f`.

### Copy-backed mixer trial on Bolse

The [gameplay diagnostic](../experiments/me-mixer/README.md) runs the same
state-explicit interpreter, VME envelope and scalar rollback in both arms.
The local arm reserves a 7,424-byte mixer with adjacent guard words. Each job
imports the canonical DDR state, interprets from the local object, validates
the guards, copies back and uses the existing writeback and completion
protocol. The resample table, command operands and output queue remain in DDR
in both arms. Sync on Allegrex still uses the canonical state. The same worker
frame is reserved in both arms and the local branch checks the T2 witness and
stack range.

Both arms used one diagnostic PRX on the PSP Go, GU Fast, Async, 222/111 MHz
and wide 480 × 272 output. Primary timing used seeded Bolse ticks [600,900),
with matched motion signatures, interpolation and list sizes for heavy
Fresh [870,900). Arm order was balanced across six reset A/B blocks. A separate
A/A block measured run-to-run variation with the DDR mixer. ME service is Count
from before input invalidation through output writeback. The copy bracket
contains the two cached transfers. Cache writeback remains in the service
bracket. Conversion uses 220.87 Count ticks/µs from the standalone register
control. Timing captures exclude all digest and duplicate-execution work.

The timing PRX SHA-256 is
`b4cf9714d3c19ea52a4a580c7b60b969392fcdd97f4a9fab4563237997109038`.
The linked worker frame is 19,248 bytes, including the envelope allocation.
The local state address was `0x803fe240` and sampled SP in the execution
wrapper was `0x803fb490`. The interpreter and envelope entry frames add
336 and 72 bytes respectively in disassembly. The runtime sample does not
cover the deepest interpreter, replay or interrupt frame.

| Local minus DDR | Mean paired difference | 95% resampled interval |
|---|---:|---:|
| ME service | +0.118 ms | +0.108 to +0.128 ms |
| Heavy Fresh frontend | +0.458 ms | +0.165 to +0.769 ms |
| Swap interval p99 | +0.199 ms | +0.105 to +0.304 ms |
| Worst 30 swap intervals | +4.151 ms | +1.377 to +7.016 ms |
| Presentation deadline misses | 0 | 0 |

The table resamples whole reset pairs and measures software presentation.
All 180 heavy Fresh comparisons matched on tick, motion signature,
interpolation and GU list size. Every arm hit 21 presentation deadline misses,
with zero simulation misses and zero failed submits. Both placements delivered
about 57.7 swaps/s. The minimum PCM queue observed at reservation was two
blocks throughout the timing matrix. There were 3,647 observed ME completions
and zero reported starvation, output or worker errors. The DDR A/A block
differed by 0.000 ms in mean ME service, −0.077 ms in heavy Fresh and
+0.221 ms in swap interval p99.

The cached copies cost 0.165 ms per job. Interpreter time fell by about
0.054 ms on average, while total ME service rose in every pair. The cached
copy-in can alter which lines are hot at interpreter entry. Its measured
interpreter time cannot stand in for a persistent state design. **Keep the
mixer in DDR for this worker.** The copy-backed layout neither reduced
deadline misses nor shortened the slow presentation burst.

The cross-reset digest audit found zero common starting inputs and state
among 304 jobs per arm. The verification PRX instead ran two passes through
the same job every eighth submission. It backed up all declared mutable
operands, restored them and the starting mixer after the DDR pass, then
published the local pass. All 38 comparisons matched byte for byte in the
mixer state, decoder history, reverb outputs and final PCM, with the same VME
group and voice counts. Each snapshot covered 15,360–16,896 bytes of output
ranges, including duplicate references. This build ran the two placements
back to back within one ownership grant. Its timing stays outside the A/B
table. Verification PRX SHA-256
`9d085cac05ca786272ec909d539ff1805b7a0f8299b1d62a7a760b70ab1c32ed`.

The 4:3 local run kept Async audio active, played 303 blocks and reported zero
starvations or output errors. In both transition arms, Off applied at tick 661,
Sync at 711 and Async at 761. Both played 256 blocks and recorded two
starvations. Both had an empty queue at Fresh dispatch from tick 664 until
refill at 713, around the deliberate Off interval. There were zero reported
ME or output errors. The same-job check covers the verified T2 image on this
PSP Go. Listening, suspend and different core images remain outside the
hardware evidence.

[Timing summaries](../build/experiments/me-mixer/timing.txt) and
[exact replay](../build/experiments/me-mixer/exact.txt) link to capture labels
under `build/experiments/frame-pacing/captures/`.

## ME memory hierarchy and persistent mixer

The [hierarchy probe](../experiments/me-hierarchy/README.md) measured cached
and uncached kernel aliases using the same scalar loops, 64-byte-aligned
windows and 1–32 KiB working sets. The eDRAM window was a guarded stack object
at `0x803f7ec0`. Allegrex slept during the timed kernels. Two PSP Go resets at
222/111 and one at 333/166 produced 672 complete samples with zero checksum or
guard errors. This isolates ME access costs without GE or VME traffic.

| ME operation at 222/111 | Working set | Cached DDR | Cached eDRAM | Uncached DDR | Uncached eDRAM |
|---|---:|---:|---:|---:|---:|
| Warm dependent chase, ticks/load | 8 KiB | 8.00 | 8.00 | 60.71 | 52.03 |
| Warm dependent chase, ticks/load | 16 KiB | 8.01 | 8.01 | 60.78 | 52.03 |
| Warm dependent chase, ticks/load | 32 KiB | 70.19 | 53.78 | 60.92 | 52.03 |
| Warm sequential read, ticks/word | 8 KiB | 4.26 | 4.26 | 41.60 | 20.55 |
| Cold sequential read, ticks/word | 8 KiB | 7.49 | 5.88 | 41.31 | 20.57 |
| Warm sequential read, ticks/word | 32 KiB | 7.40 | 5.83 | 41.52 | 20.54 |
| Update and flush, ticks/line | 8 KiB | 37.12 | 38.62 | 50.20 | 30.96 |
| Update and flush, ticks/line | 32 KiB | 108.07 | 90.83 | 49.94 | 30.69 |

Each cell is the median of eight loops in the first 222/111 reset. The
second reset and 333/166 run had the same cached working-set transition
between 16 and 24 KiB. See the [complete hierarchy table](../build/experiments/me-hierarchy/summary.txt).
The timings include the loop and address-generation instructions. The update
changes one word per line. Its cached result includes dirty evictions and a
final range writeback/invalidate. That pattern favors uncached stores above
the working-set boundary. Sequential reads still favor the cached alias at
32 KiB. The dependent chase gives a higher cost than the sequential average
and shows the whole-line refill cost once its working set spills. The sweep
establishes effective capacity for these layouts at the tested alignments.
Exact cache associativity still needs conflict probes.

Cached hits of this mixer-sized working set cost about the same in either
backing store. The benefit of local residency can come from cheaper
refills, reduced shared DDR traffic and omitting routine state writeback.
The earlier copy-backed arm still imported and exported 14,848 bytes of
mixer state per job. That arm measured placement with a recurring transfer
cost. It did not estimate the cost of continuous ME ownership.

### Resident ownership diagnostic

The [resident gameplay build](../experiments/me-mixer/README.md#persistent-residency)
adds a third placement to the same diagnostic interpreter. During Async the
worker imports the mixer once and marks the DDR copy stale before making
local changes. Each resident job uses the same guarded cached eDRAM object.
The existing command, history, reverb, PCM and VME envelope paths continue
to publish their ordinary outputs. The worker skips mixer writeback during
resident jobs.

At release Allegrex waits for the pending job, then publishes an export
ticket. The worker validates the local guards, exports and writes back the
state, synchronizes, and acknowledges the ticket. Allegrex requires the
matching ticket, a successful export and a current DDR copy before invalidating
and returning the state to Sync. The
diagnostic requests Sync after the recorded Bolse window to bound the grant.
A worker error while DDR is stale prevents scalar fallback. The verification
build can refuse the final export to exercise this branch. Retail suspend,
worker restart and older core images remain outside the experiment.

### Persistent residency results

The PSP Go ran GU Fast Async at 480 × 272 and 222/111 MHz in seeded Bolse
ticks [600,900). The first three reset blocks each ran all three arms in
rotated order. Three additional DDR/resident pairs balanced the order across
the six comparisons to cached DDR. Every timing arm ran the same PRX. The
report compares heavy Fresh [870,900) at matching ticks, motion signatures,
interpolation and GU list size.

| Resident minus comparator | ME service mean | Heavy Fresh frontend mean | Swap interval p99 | Presentation misses |
|---|---:|---:|---:|---:|
| Cached DDR, six pairs | −0.031 ms | −0.120 ms | +0.162 ms | 0 |
| Copy-backed eDRAM, three pairs | −0.185 ms | +0.099 ms | −0.025 ms | 0 |

Across the six DDR pairs, the whole-pair resampled 95% interval was
−0.043 to −0.019 ms for ME service, −0.268 to +0.043 ms for heavy Fresh,
and −0.037 to +0.342 ms for software swap p99. All 180 heavy Fresh comparisons
matched the recorded work signatures. All timing arms missed 22 presentation
deadlines and produced about 57.6 swaps/s, with zero simulation misses,
failed submits, worker faults, starvation or output errors in 4,560 observed
ME completions. See the [DDR comparison](../build/experiments/me-resident/vs-ddr.txt)
and [copy-backed comparison](../build/experiments/me-resident/vs-copy.txt).

Each uninterrupted resident run imported once before capture, copied zero
mixer states across 304 observed jobs, and exported once after capture.
Import averaged about 80 µs and export about 105 µs including writeback.
Residency removed the recurring cost seen in the copy-backed arm and produced
a small ME service gain over cached DDR. The isolated mixer did not improve
presentation cadence in this workload. Keep the resident path as a
diagnostic baseline for assessing larger parts of the pipeline.

In the verification build, all 26 sampled jobs matched mixer state, decoder
history, reverb outputs, PCM, and VME group and voice counts against their
same-job DDR shadow. The Async → Off → Sync → Async run recorded two imports
and two successful exports including the final release. There were two
reported starvations in this transition run, matching the count in both
earlier transition controls. The post-capture rejected-export test recorded
one request and acknowledgement, zero exports, stale DDR, and error −3.
Active mode stayed Async while the diagnostic withheld Sync. See the
[exact replay](../build/experiments/me-resident/exact.txt) and
[fault capture summary](../build/experiments/me-resident/fault.txt).
The 4:3 resident regression played 303 blocks with zero reported worker
errors, starvation or output errors. Its 304 observed ME jobs included zero
mixer copies and the final handover exported once.

The timing PRX SHA-256 is
`4cc6e5e671724aa2d3c0d7f662573af89bbdfeb3d0d2db59189c1903ca5cf5aa`.
The verification PRX SHA-256 is
`3b3273659687b1e084c28b49b3730ef3e017849968f576fee177ee222ac793b8`.
The standalone hierarchy PRX SHA-256 is
`b3e4395277b8629087456d936e51b1684065d009d1b4ed1c872e265f56e685a3`.

### Separate pipeline extensions

The resident mixer and VME staging coexist in eDRAM, but their hot lines
compete with command, PCM and history traffic for the same data cache.
The hierarchy measurements make the refill cost of a larger local pipeline
plausible. They do not predict how often each stage misses in gameplay.

Measure local PCM with a small immutable mirror chosen from observed reuse.
Keep DDR addresses in shared commands and translate complete ranges at the ME
load site. Price initial fill, lookup and any avoided input maintenance
separately. Preserve the existing DDR tier and Sync fallback for every sample
outside the mirror.

Measure local reverb as a separate arm using a proven ME-owned full-rate
ring. Validate load/save coverage, wraparound, initialization and export on
handoff before combining it with PCM. CPU downsampling and rings shared with
other code need their own ownership proof. Compare each arm with the same
resident mixer baseline and unchanged VME work. Combination tests can then
measure changes in cache pressure and transfer demand across the pipeline.

## Fixed local PCM and reverb

The [audio data fixture](../experiments/me-audio-data/README.md) holds mixer
residency fixed and varies only the selected audio data class. The timing PRX
reserves one 128 KiB payload in the verified T2 stack mapping. The compiler
places the payload in its own aligned object with a lower and upper guard.
The probe verifies all 32,768 words through the cached and uncached aliases.
Command addresses stay in the shared DDR namespace. The interpreter resolves
covered operands against the worker's own map.

### Select the static PCM mirror

The census identifies actual prepared `A_LOADBUFF` requests within immutable
DDR allocations. It counts bytes and requests on the original operand spans
including the preceding history frame and padding. It observed a 5,673,376-byte
DDR pool with 116 entries and no requests crossing entry bounds. Only Bolse
training data enters the selection. The solver maximizes requested bytes
within the 128 KiB aligned budget using complete entries.

| Capture | Observed jobs | Prepared load requests | Requests covered | Prepared bytes requested | Bytes covered |
|---|---:|---:|---:|---:|---:|
| Bolse training [600,900) | 304 | 38,368 | 13,866 | 13,568,800 | 6,267,808 (46.19%) |
| Zoness holdout [520,1080) | 566 | 52,732 | 23,231 | 19,096,800 | 11,348,832 (59.43%) |

The three selected offsets are `0x29390`, `0x1f4020` and `0x67d370`.
They occupy 130,816 bytes including 64-byte alignment. The ME fills the mirror
from DDR once before the measured window. The original allocation and the
command addresses stay in DDR. The local mirror persists across audio mode
changes and has no export step.
Its page directory points into complete, bounded spans. The placement
comparison retains the existing ME and Allegrex scans for prepared PCM.
The census reports requested bytes rather than cache misses or DDR traffic.
See the [generated plan](../build/experiments/me-audio-data/plan/pcm-plan.json).

### Keep full-rate reverb feedback local

The reverb arm qualifies the two full-rate Bolse stereo rings. Allegrex still
owns the cursors, slice lengths and effect settings. The renderer and DAC never
receive a local pointer. The ME translates only fully covered ring loads and
saves. It rejects partial overlap and skips its normal DDR cache operations
for the redirected operands. The CPU's existing command-publication scan
stays in place.

On acquisition the ME imports the four rings from DDR. On release it exports
them and writes them back before the mixer ownership acknowledgement.
Allegrex invalidates the exported ranges before Sync may consume them. The
heap-reset boundary joins and releases any local ring state before reallocating
the audio session pools. Rate and ownership checks keep downsampled or
unqualified rings in DDR. The same-job verifier runs reverb's reference pass
against DDR shadows of the actual local feedback state, then compares the
complete rings, history, mixer state and PCM after the resident pass. Exact
feedback is expected because only storage changes.

### Fixed placement on PSP Go

Three reset blocks rotated baseline, PCM and reverb at 480 × 272, GU Fast,
222/111 MHz. Each arm ran 304 ME jobs in Bolse ticks [600,900). Differences
are candidate minus the persistent-mixer baseline. The one-time PCM fill
and reverb ownership transfers took place outside the measured window.

| Resident data | Median change in mean ME service | Range across blocks | Median change in heavy Fresh interval | Presentation deadline misses |
|---|---:|---:|---:|---:|
| Prepared PCM | +0.112 ms/job | +0.090 to +0.114 ms/job | +0.039 ms | 22 in every run |
| Full-rate reverb | +0.059 ms/job | +0.035 to +0.060 ms/job | +0.053 ms | 22 in every run |

Heavy Fresh covers the 30 matched presentation-producing ticks at [870,900).
Presentation cadence ranged from 57.59 to 57.63 swaps/s. All nine steady-state
runs had a minimum audio lead of two blocks, zero audio starvations and zero
simulation deadline misses or failed submissions. The arena began at
`0x803df7c0`, with the payload at `0x803df800`. The resident mixer began at
`0x803dd9c0` and the timing run sampled SP at `0x803dac10`. These
are observed addresses for the fixture's stack layout. The guards and alias
check establish this allocation's bounds on the tested unit.

The same fixed PCM plan covered 59.43% of requested bytes in the separate
Zoness census. In one holdout pair, mean ME service rose from 8.006 to
8.112 ms/job. Heavy Fresh fell by 0.055 ms over 20 of 21 matched ticks,
and presentation deadline misses moved from 37 to 36. Both runs played
566 blocks with zero starvations. The greater coverage reproduced the
service regression and the cadence difference remains a single-pair result.

Independent audit runs matched all 26 sampled jobs per placement. The PCM
run redirected 1,158 loads, filled 130,816 bytes once and retained the mirror
through Off, Sync and Async. The reverb run redirected 668 loads and 668
saves, and completed two imports and two exports of its 24,576 bytes of
feedback across ownership changes. Both audits matched complete feedback,
mixer state, decoder history and final PCM byte for byte. Each had two audio
starvations during the deliberate Off transition, as in the earlier mixer
transition tests. The captures cover audio-mode changes and final release on
one warmed PSP Go. The fixture includes a reverb heap-reset guard. Spec
reentry and sleep/wake remain outside this hardware qualification.

Both 4:3 smoke runs passed the arena and ownership checks. PCM played 304
blocks and reverb played 303, with no audio errors or starvations. Both
returned to Sync at capture completion.

### PCM lookup and cache maintenance controls

A separate same-PRX Bolse block held the baseline mix constant and ran these
five arms. The lookup-only arm filled the mirror and used the same directory
and span checks while returning the original DDR addresses. The immutable
arms skipped Allegrex writeback and ME invalidation for `A_LOADBUFF` reads
wholly within the prepared pool. The startup path already publishes that
cache-line-aligned pool and the samples stay immutable.

| Prepared PCM access | Mean ME service | Presentation deadline misses |
|---|---:|---:|
| DDR with ordinary maintenance | 9.610 ms/job | 22 |
| DDR through the local lookup with ordinary maintenance | 9.781 ms/job | 23 |
| Local mirror with ordinary maintenance | 9.750 ms/job | 23 |
| DDR with immutable reads excluded from maintenance | 9.516 ms/job | 23 |
| Local mirror with immutable reads excluded from maintenance | 9.647 ms/job | 22 |

The lookup added 0.170 ms/job. Switching the same lookup to local backing
recovered 0.031 ms/job. Omitting steady maintenance for the immutable DDR
pool saved 0.094 ms/job, and adding the mirror to that arm cost 0.131 ms/job.
This isolates the cost of the current translation path from the effect of
backing placement. The maintenance bypass is a single-block timing result
and was outside the exact replay. All five arms ran 304 ME jobs with the
same VME group and voice counts, zero starvations and a minimum lead of two
blocks. The results leave PCM plus reverb residency and larger arenas
unmeasured.

Reports and raw captures are stored locally under
`build/experiments/me-audio-data/` and
`build/experiments/frame-pacing/captures/audio-data-*/`.
The [fixture README](../experiments/me-audio-data/README.md#build-and-capture)
records the build, replay and report commands.

## Experiments and decision rules

These are proposed engineering thresholds. They are separate from the measurements above. Begin at 222/111. Use 333/166 to explain scaling, never a lower target.

### P0. Establish a trustworthy time base

* Split period, interpolation, VME selection, seeding, image capture and sampling controls. The included generator separates the first three for the actor fixture. Make copies optional before timing non-Bolse scenes. Preserve identical static allocations across toggles. Compare low overhead, full and counters-only runs with the same layout. Log binary, map and asset hashes, local settings, actual clocks before and after each window, device, firmware, plugins, power state, PCM tier, free memory and live scratch mask. Keep HostFS I/O outside measurement. Repeat on the quiet package with external timing.
* Record one slot ID per intended VI, due VI before scheduler advance, hardware vcount, hcount, wake, task generation, simulation tick, interpolation Q16, dispatch, render start, publish points, GE completion, swap request/return, scanned address and reason for every skipped slot. Distinguish queued from scanned changes. Record unknown samples and longest repeat streak. Validate with a frame-coded marker and high-speed capture in a separate pass. Track input sample to first visible response so an extra buffered frame cannot masquerade as an improvement.
* Use small per-owner rings and batch export. Record CPU running-time deltas alongside wall time and reason-coded waits, plus low-rate cache misses, writebacks and stalls in matched profiling passes. Calibrate counter definitions and interrupt attribution with known loops. Measure empty probes. Drop incomplete windows, reject ambiguous event joins, and retain counts of excluded attempts. If enabling probes shifts p99 by more than 0.25 ms or changes the direction of the result, reduce density and require independent confirmation.
* For every audio job identify producer start, command count and normalized hash, notes, PCM ranges, history writes, publication/overflow, enqueue, worker entry, invalidate, interpret, VME groups/hold/failure, output writeback, IDLE, IRQ, observation, commit, queue depth and blocking return. Reuse [archived audio-capacity](https://github.com/TheMrIron2/sf64-psp/tree/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/audio-capacity) and [VME AGU](https://github.com/TheMrIron2/sf64-psp/tree/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/vme-agu) methods, retired in `d95a37a2`. Separate clean jobs from sampled opcode timings. Unwrap ME Count and Allegrex time independently. At each clock use repeated bracketed mailbox round trips, fit slope and offset over the window, compare median deltas between publishes and report residual and round-trip bounds. Never infer overlap finer than that uncertainty. Log service, actual next-demand margin and queued sample lead separately.

### P1. Distinguish excess work from interference

| Test in priority order | Matched intervention | Prediction and decision |
|---|---|---|
| Late Bolse objects, then Macbeth effects and Titania simulation | Classify Fresh and Replay separately. Count actor IDs, visible instances, calls, state changes, matrix work, retained hit/fallback, vertices, uploads, overdraw proxy and external bytes. Replay identical frozen inputs in a diagnostic, then eliminate redundant transforms, invisible work or duplicate state one class at a time. | Stable cost per unit and a surge in units support load. If counts stay fixed while running cycles rise, investigate cache/traffic. Reject any win that changes simulation, visibility, layering, interpolation or Fast output beyond tolerance. |
| Clock scaling with stable code | Repeat scalar/VME × 222/111 and 333/166 in one PRX. If supported and read back, add 222/166 to change bus at fixed CPU. Measure ME Count rate and GE time independently. | Roughly fixed cycles with time scaling supports budget exhaustion. A faster bus also affects other units. Require an interaction with imposed traffic before calling this contention. Reject unverified clock pairs. |
| Audio decomposition | Compare real Async, same producer with captured PCM output and matched completion timing, output-only at the same cadence, idle worker with/without polling in a standalone harness, and Off. Keep queue lead, interrupt counts, producer allocations and timed input constant where applicable. | If output-only recreates spikes, inspect blocking return and priority. If publication alone does, count maintenance. If idle backoff matters, sweep within measured wake margin. No production sleeps or disabled audio. |
| Equal-time contention test | Replay a fixed CPU/list workload. Run the same ME loop over local or published DDR arrays with identical strides, working sets above cache, consumed checksum, same mailbox/IRQ count and padded duration. Vary read/write volume and randomise start phase inside or outside the object burst. Repeat with GE idle, VRAM and DDR textures. Use a register-only ME loop and a known large DMA burst as negative and positive controls. | Estimate (DDR − local during overlap) − (DDR − local outside overlap) in CPU running cycles and GE completion. Require a reproducible positive difference increasing with bytes, unchanged CPU work and an effect large enough to explain observed tails. A flat response with a working positive control demotes shared traffic for that workload. A failed positive control is inconclusive. |
| GE overlap | Compare immediate streaming, deferred release of identical lists, and RAM/VRAM placement of the same high-reuse data. Keep texture format and list address alignment fixed, verify command equivalence and track time until safe reuse. | Deferred release can shorten the frontend while lengthening total time. Keep only a net deadline win. Reject if earlier release exposes uncommitted data or if texture eviction cancels the gain. |

The decisive follow-up is to reproduce a synthetic interference signature with **real audio**, changing only residency or publication while matching commands, output cadence and draw work. A slower render naturally overlaps more audio. Regressing frame time on the amount of overlap without an imposed phase or independent intervention reverses cause and effect.

### P2. Try low-risk ownership and layout changes

1. Count unique versus repeated cache lines per command, range overflow, whole-cache calls and duration. Compare immutable-load exclusion, coalescing, a larger input list and existing whole writeback separately. Audit every GE and audio consumer before narrowing `osWritebackDCacheAll`. Reject any stale data or if the extra scans exceed saved maintenance. Test the small local mixer only after mapping and boot probes pass.
2. With pinning preserved, vary one hot table or buffer offset by 64/128 bytes, include an 8 KiB same-index control and repeat over multiple placements. Match retired work. Keep gains that move miss counts and survive unrelated link changes. Test batching uncached list writes versus cached construction with explicit writeback before stall update. Preserve ordering, branch targets, inline vertex lifetime and single-writer lines. Reject increased GE starvation or extra copies.
3. Sweep first-draw and subsequent publication intervals, then cache admission for textures with high reuse per byte. Compare compact GE-native vertex layouts or coarse retained batches only after traffic attribution. Measure padding, decode, upload and VRAM eviction. Faithful improvements should work in Accurate as well. Keep N64 interpretation shared.
4. Only if total work fits and repeat gaps persist, compare present-at-next-VBlank with a two-buffer ownership fence and then a spare-buffer trial. [OOT's presentation design](https://github.com/z2442/oot-PSP/blob/feb5c6ad123550c0c5b997433a3e624e589ae2da/docs/psp-frame-presentation.md) keeps queued and scanned buffers distinct. Hold simulation timing fixed. Count extra input age, repeat streaks, VRAM spill and lost overlap. Reject queued latency growth, tearing or a hidden 30 Hz fallback.

### P3. Conditional higher-risk work

Test local history, reverb, PCM tiers and executable placement in the order and budgets above. Consider a separate ME graphics job only after the **minimum** measured next-demand margin covers worst grant, publication, service, cancellation and handback with reserve. Prefer coarse independent preparation for a later frame that can be discarded safely. No synchronous per-mesh wait, no VME sharing during envelope ownership and no GE use of worker storage before publication. If the CPU must join it on the critical path or audio lead drops, stop. A faster isolated kernel alone does not qualify.

### Replication and acceptance

* Preselect ticks and an independent holdout. Include quiet lead-in, late Bolse [870,900), Macbeth 732–758, both Zoness regions, late Titania, Aquas and transition-heavy cases. Seed all RNGs, replay recorded inputs and verify motion, object generation, camera, shields, radio, audio spec, sample requests, command and geometry hashes. Compare matched tick, Fresh/Replay, interpolation and work. Report match rate and unmatched frames separately. Never drop a missed slot from the cadence metric.
* Use at least six independently reset paired blocks per candidate, randomised balanced AB/BA, plus identical A/A controls. Repeat cold and warm cache conditions separately. Estimate paired differences and 95% intervals by resampling whole run pairs, preserving serial correlation. Increase runs if intervals span the decision boundary. A 300-frame p99 relies on about three tail observations. Pool only comparable strata, retain per-run maxima and collect thousands of instances for tail claims.
* A useful screening win beats A/A variation with a paired interval excluding zero and either at least 0.5 ms lower p99 slot lateness or at least 10% fewer missed slots in the target burst. Require consistent direction for worst 30-interval duration and repeats, no material regression elsewhere (investigate any >0.25 ms p99 increase), no hidden workload reduction, and no new latency in the input path. Reject isolated service wins without a system benefit unless they independently fix audio reliability. Inconclusive pairs need more data.
* **Release goal** across repeated complete single-player routes at 222/111 is one distinct, correctly phased image per target VI, no lost simulation ticks or speed change, no deadline misses, repeats or tearing attributable to the port. Report worst 30-interval duration against about 500.5 ms, p95/p99/max signed lateness, worst repeat run and unknown scans. Report loading, menus and transitions separately. Do not round 59.x into a pass. Confirm wide Fast, visual and timing checks in Accurate, 4:3 and secondary-backend smoke.
* Require zero unexpected audio starvation, rejected output, worker faults, guard violations or stuck transitions. Record minimum queue lead and next-demand margin. Separate deliberate drains. Listen to music, radio, panning, dense SFX, loops and reverb. Compare aligned captured PCM against scalar for clipping, dropouts, gain, channel balance and drift. Preserve exact control state and feedback where divergence propagates. Qualify cold start, repeated Off/Sync/Async transitions, HOME, sleep/wake, mission changes, long sessions and recovery on original and later hardware plus fallback on emulator/Vita. Stop on corruption, unsafe reuse or new hangs.

## Reproduction and local evidence

Use an isolated build directory. The [actor makefile](../experiments/actor-geometry/actor.mk) builds generated sources with the normal layout machinery. The [runner](../experiments/frame-pacing/run.sh) writes its own settings, including Off for bit 6. Run from the repository root with a dedicated USBHostFS root, a matching kcall helper and fresh labels. It resets a running game between arms. Reattach Type B if WSL loses it across resets. The stock runner uses the `frame-pacing` subdirectory. The local copies used `memory-probe` to preserve the existing deployment and added a reattach check for bus 8-2. The PSPLink smoke flow alone does not collect these events.

### Current worker

The following verification build regenerated the tested PRX byte for byte. `prepare_latency.py` combines the initial actor generation and local probe edits, with a compile-time mailbox size check. It requires the ordinary quiet ME configuration. Use the rebuilt PRX only for diagnostics.

```sh
set -e
d=build/experiments/memory-vme/verification
python3 experiments/frame-pacing/prepare_latency.py "$d"
make -f Makefile -f experiments/actor-geometry/actor.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
sha256sum "$d/starfox64.psp.prx" build/experiments/memory-vme/starfox64.psp.prx
make -j12 psp > "$d/production.log" 2>&1
python3 tests/psp/test_audio_modes.py
sh tests/psp/run_frame_pacing.sh
git diff --check
sha256sum build/psp/unified/{EBOOT.PBP,starfox64.psp.prx} include/mods.h
```

The two local host suites under `tests/psp` are Git-ignored in this checkout. The audio fixture includes mapper absence and initialisation checks. To repeat the hardware matrix using the maintained runner, set `PSPLINK_HOSTFS` to the active isolated root first.

```sh
export PACE_BUILD=build/experiments/memory-vme/verification
bash experiments/frame-pacing/run.sh repeat-vme-ab B16809984 B83918848
bash experiments/frame-pacing/run.sh repeat-vme-ba B83918848 B16809984
bash experiments/frame-pacing/run.sh repeat-vme-check B16809988 B32768 Z16809984
```

### Recorded runs

The first build used the original worker at f4f439a8. To reconstruct this baseline use a separate source copy at that revision. The first attempted `memory-ab` did not complete and is excluded. No generated files, binaries or ROM-derived data belong in Git.

```sh
d=build/experiments/memory-architecture
python3 experiments/actor-geometry/prepare.py "$d/actor-hooks"
sed -i 's/\& PACE_RETAINED_REPLAY_MIDPOINT/\& (1u << 25)/' "$d/actor-hooks/sys_main.c"
make -f Makefile -f experiments/actor-geometry/actor.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
export PSPLINK_HOSTFS=build/experiments/titania-tier1/hostfs PACE_BUILD=build/experiments/memory-architecture
bash "$PACE_BUILD/run.sh" memory-ab1 B16809984 B50364416
bash "$PACE_BUILD/run.sh" memory-ba1 B50364416 B16809984
bash "$PACE_BUILD/run.sh" memory-screen B32768 B16810048 B16809988
bash "$PACE_BUILD/run.sh" memory-cross B32832 B16810048 B16809984
```

The second build used the revised production worker. These are the original local commands using the generated probe and runner copies.

```sh
d=build/experiments/memory-vme
python3 experiments/actor-geometry/prepare.py "$d/actor-hooks"
python3 "$d/probe.py"
make -f Makefile -f experiments/actor-geometry/actor.mk -j12 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
export PSPLINK_HOSTFS=build/experiments/titania-tier1/hostfs PACE_BUILD=build/experiments/memory-vme
bash "$PACE_BUILD/run.sh" memory-vme-ab B16809984 B83918848
bash "$PACE_BUILD/run.sh" memory-vme-ba B83918848 B16809984
bash "$PACE_BUILD/run.sh" memory-vme-check B16809988 B32768 Z16809984
```

Read local captures without launching the device. Only the `memory-vme-*` captures have extended wait payloads. Zero in an older reserved field cannot establish scalar execution. The latency report requires complete GU swaps with scene events, while the general report is needed for diagnosing incomplete attempts.

```sh
c=build/experiments/frame-pacing/captures
python3 experiments/frame-pacing/report.py "$c"/fast222-sp-*/*/
python3 experiments/actor-geometry/report.py "$c"/fast222-sp-*/*/ --leaves 0
python3 experiments/frame-pacing/latency.py "$c"/fast222-sp-*/*/ "$c"/memory-{ab1,ba1,cross,screen,vme-ab,vme-ba,vme-check}/*/ --ticks 870 900 > build/experiments/memory-vme/verification/latency.txt
python3 experiments/actor-geometry/report.py "$c"/memory-vme-{ab,ba}/*/ --ticks 870 900 --leaves 0 --compare
psp-size build/psp/unified/starfox64.psp.elf
psp-nm -S build/psp/unified/starfox64.psp.elf
psp-objdump -d --disassemble=meLibOnProcess build/psp/unified/starfox64.psp.elf
psp-objdump -s -j .rodata "$PSPDEV/psp/lib/libme-core.a"
psp-objdump -d --disassemble=vmeLibEnable "$PSPDEV/psp/lib/libme-core.a"
```

| Artifact | SHA-256 |
|---|---|
| First diagnostic PRX | `af89f0c834e3f63b1630948cdfe1dde754bf709e5e011d7b5e4bc6d747410d70` |
| Second diagnostic PRX and verification build | `5ede994c88fc2f8ba99a10af292327ce204421bae0b764fc130125b654bb4507` |
| kcall used for both | `3f35bdcea388a5d9a86b672282a35d5a66d8f4ef27fc36190bd07f2a126bab93` |
| Unified production EBOOT, built separately | `47415784aed4d534ce3bb189560c7725615ca563705bfbeb9c8a076abad5765f` |

The hardware numbers belong to the diagnostic PRXs. The production package has no new profiling counters or hardware qualification claim.
