# Parallel rendering on the PSP

Study based on `ge-optimisation` at `33897614`. The control includes
`d5127585` (mapper eligibility and persistent VME envelope even at 222),
`3ef84cf5` (current controller sample and queued display), GE far clipping,
tile conversion and retained material restoration. The four subsequent
commits on the separate `me-edram` branch are absent. The diagnostics use
the existing custom core, stack, mixer and VME context. Only the build
copies in [the experiment](../experiments/parallel) change.

**Keep Allegrex in charge of ordered GU submission.** Producing a complete
water packet on the audio ME during simulation shortened the paired
Zoness Fresh path by 0.462 ms at 222 MHz. The gain survived reversing the
test order. Both runs still repeated 11 selections and the worst window
was below 53 changes/s. Leave this as an experiment. A second command
writer and general matrix offload have no demonstrated payoff here.

## Where the dependencies are

* [The scheduler](../src/sys/sys_main.c) consumes VI notifications forwarded
  by main. The graphics thread samples the pad, updates actors, advances RNG,
  animation and mutable assets, and builds the simulation display list.
  Generation of that list can itself have game side effects. One tick normally
  buys two VIs, about 33.37 ms. The two pools, acknowledgement and shared
  input lock prevent recording over either interpolation operand. Catch-up
  remains bounded. A dispatch can be Fresh or a render-only Replay.
* [Interpolation](../src/psp/frame_interpolation.c) joins identities by
  draw site and view, checks invalidations and repeated limb counts and
  resolves matrices lazily. The normal Fresh sample is halfway between
  ticks. Replay uses the endpoint. Matrix correspondence can run separately
  once both generations close. First use of a world matrix is a real
  dependency. A full previous-frame delay would add input age even on a hit.
* [The frontend](../src/psp/gfx/gfx_psp_dl.c) follows ordered state,
  segments, matrix stack, material and texture changes. A retained hit can
  still require a guard decision, a streamed span, or restoring skipped
  material state. First-use uploads and invalidations affect later draws.
  Static position, normal, UV and color streams frequently go directly to
  the GE. Reconstructing those streams on another processor duplicates work.
  Dynamic water, terrain and particle records offer a different boundary.
  Position packing and conservative bounds need their own immutable source.
  Visibility, texture scroll, near clipping, blend order and viewport are
  needed only at consumption. The HUD can call a cached sublist on Replay.
* [GU](../src/psp/gfx/gfx_psp_gu_device.c) publishes the first draw then
  typically every eight draws. Other GU operations can publish too. The GE
  executes in parallel, transforming, lighting and rasterizing. CPU input
  release after traversal does not retire GE pointers. Finish and successful
  sync retire list references. Overlay completion precedes a NEXTFRAME
  request. The active, queued and spare RGB565 surfaces rotate only after
  checking the previous latch. A request can wait for surface ownership
  even if rendering finished early. Neither a swap nor a GE finish is a
  displayed generation.
* [Audio](../src/psp/audio_me.c) has its own Allegrex command producer,
  asynchronous cache handoff, persistent polling ME, completion interrupt,
  semaphore and [blocking PCM output](../src/psp/audio_output.c). The worker
  checks audio first. It invokes the existing command interpreter with
  the VME envelope and writes back output before advertising idle. The CPU
  can be preempted during rendering. The normal two-VI fixtures reserve
  1,056 stereo frames at 32 kHz, **33 ms**. Aquas runs a three-VI
  simulation and reserves 528 frames, **16.5 ms**. Neither period from
  the [capacity models](ME.md) can be applied universally.

[Earlier timing and counters](codex/workload-222.md) separate several
effects. Macbeth and Bolse instrumented Fresh traversals took 21.84 and
20.92 ms wall versus 19.76 and 18.71 ms thread time. Memory stall clocks
were 62.3% and 64.0% of CPU clocks. These counters overlap. They cannot
assign a delay to DDR arbitration, cache misses, GE or audio separately.
[Controlled DDR transfers](memory-architecture.md) establish interference
under simultaneous traffic. There is no basis for treating every lost
millisecond as parallelizable computation. [Coarser GE publication](presentation.md)
saved 0.607 ms of Fresh traversal but exposed 1.528 ms more GE tail on Bolse.

## What transfers from other ports

* [RE4's design history](https://github.com/bruder-grimm/re4_psp/blob/dfdac86fd864e84cd9be7631a86d62beb3f62453/docs/me.md)
  includes both the firmware dispatcher and the newer reset-vector loop.
  [The producer](https://github.com/bruder-grimm/re4_psp/blob/dfdac86fd864e84cd9be7631a86d62beb3f62453/port/glue/me.c)
  reserves a ring entry and per-list output. [The clipper](https://github.com/bruder-grimm/re4_psp/blob/dfdac86fd864e84cd9be7631a86d62beb3f62453/port/glue/gx/guard_band_clipper.inl)
  can insert a CALL before committing the slot. The fence is its position
  in the main list. [Every kick](https://github.com/bruder-grimm/re4_psp/blob/dfdac86fd864e84cd9be7631a86d62beb3f62453/port/glue/gx/ge_command_list.inl)
  must stop before the earliest unfinished CALL, including behind unrelated
  jobs. Drain before list close and check GE completion before arena reuse.
  [Rigid and skin submission](https://github.com/bruder-grimm/re4_psp/blob/dfdac86fd864e84cd9be7631a86d62beb3f62453/port/glue/gx/mesh_draw.inl)
  can continue on Allegrex. Capacity failure before reservation can use
  the ordinary clipper. [The worker](https://github.com/bruder-grimm/re4_psp/blob/dfdac86fd864e84cd9be7631a86d62beb3f62453/port/glue/me_task.c)
  services mix requests between jobs and publishes geometry and short
  returning command lists before advancing completion. Control lines have
  separate writers. Publishing at the data producer can remove redundant
  cache operations. The older MIST dispatcher needed wake coordination
  and serialization with firmware audio. [Sleep and restart](https://github.com/bruder-grimm/re4_psp/blob/dfdac86fd864e84cd9be7631a86d62beb3f62453/port/glue/me_worker.cpp)
  depend on the reset path. A timeout and a software read index alone
  cannot transfer ownership. Do not copy timeout repair into SF64.
* RE4's [measurements](https://github.com/bruder-grimm/re4_psp/blob/dfdac86fd864e84cd9be7631a86d62beb3f62453/docs/performance.md)
  show the cost of switching mixers, eligibility checks and frequent
  recording of changing models. Its route shortlist barely moved cadence,
  sprite prep shifted cost earlier and static collision filtering lost time
  despite high coverage. Large clipped meshes have a much stronger case.
  SF64's accepted Bolse path already eliminates the six arc walks and
  most ground fallback. The [previous SF64 trials](optimisation.md)
  lost on synchronous per-mesh lighting and added 1.27–2.90 ms on Fresh
  for per-mesh CALL replay.
* [OOT's current design](https://github.com/z2442/OOT-psp/blob/feb5c6ad123550c0c5b997433a3e624e589ae2da/docs/psp-me-render.md)
  overlaps the next game's update with the previous interpreter.
  [Driver and mailbox](https://github.com/z2442/OOT-psp/blob/feb5c6ad123550c0c5b997433a3e624e589ae2da/src/port/psp/oot_psp_me_render.c)
  mediate stall publication, drains and CPU-only services. It captures
  segments and sample pairs, isolates writable sections, uses scalar
  replacements and stages VRAM transfers through the GE. Current normal
  synthesis runs on Allegrex during ME rendering even though the interpreter
  retains audio yields. That changes both sides of SF64's workload.
* The [custom core](https://github.com/mcidclan/psp-media-engine-custom-core/blob/0668e9770146d66f914c38647758ed8d32f70838/me-core-custom.c)
  and its [cache routines](https://github.com/mcidclan/psp-media-engine-custom-core/blob/0668e9770146d66f914c38647758ed8d32f70838/me-lib.c)
  explain reset, exception setup and 64-byte range walks.
  [MIST](https://github.com/mcidclan/psp-media-engine-mist/blob/5c5743fcfbd237e43b40e783d314a1f8edbe1b60/me-mist.c)
  uses a firmware syscall and separate trigger protocol. There is no need
  to hand SF64's existing audio worker back to firmware for these jobs.

## Choice of boundary

| Model | Independent work | Cost and disposition |
|---|---|---|
| M1 coarse jobs | Whole-world correspondence and transform generation, or complete dynamic geometry | Test both. A tight first-use deadline can erase a fast producer's advantage. |
| M2 simulation overlap | Freeze world metadata, use the previous generation and run during early traversal | Test this limited snapshot. Advancing the entire game requires isolating mutable textures, stars, segment backing, current and previous pools, mission residency and transitions. It also consumes input latency budget. |
| M3 parallel GE inputs | Produce vertices and bounds early. Bind only completed output in the original order | Test a full water grid including software fallback vertices. AOT mesh hits already require little geometry generation. Material, lighting and eviction dependencies make a second command writer expensive. A pending CALL would require controlling every SDK publication including HUD spill and finish. |
| M4 interpreter migration | Free Allegrex for game work while ME handles traversal | Defer. Scalar-only controls previously added 2.84 ms in Aquas and 2.76 ms in Bolse on Allegrex with audio off. ME would also lose scratchpad and VFPU paths, need driver calls and compete with synthesis. No equivalent current ME speed is implied. |

## Two implemented jobs

Both build variants add a single asynchronous slot to the existing
[worker loop](../src/psp/audio_me.c). Audio submission and the completion
interrupt keep their original protocol. There is no graphics syscall,
secondary dispatcher, graphics interrupt, per-mesh wait or new VME user.
A separate word is checked on the existing idle backoff. Thus even the
zero-job control carries the idle check, timing writes and diagnostic
layout. It selects the original graphics algorithm in the same PRX.
Cross-binary comparisons with a retail build cannot isolate these effects.

1. [World transforms](../experiments/parallel/producer.inc.c) submit at
   PreparePresentation only when interpolation is eligible. The producer
   copies up to 384 keys and matrices, reusing the previous immutable bank
   only if epoch and generation agree. Identity and draw-site addresses
   serve as opaque labels. [One job](../experiments/parallel/kernel.h)
   builds ordered chains, joins both worlds, rejects ambiguous multiplicity
   and prepares all matched non-wrapped transforms. Wrapped interpolation
   stays in the original resolver. The renderer tests once at first actual
   world use. A miss runs the original matcher on its original pools. Replay
   normally needs no batch. The diagnostic topology bit at render begin can
   predate the result, so the comparison masks that bit only and retains
   the signature, class, Q16 sample, span and fallback flags.
2. [Zoness](../experiments/parallel/water.inc.c) submits while recording
   the ground, well before finishing other game work. This job takes a
   289-vertex source and index permutation, produces 289 native vertices,
   the fallback vertex copy, 64 group bounds, 16 row bounds and the tile
   bounds. Texture and list pointers are carried unchanged. Bind chooses a
   finished packet before any reference can enter GU. All three tiles reuse
   it, as does Replay. The GE reads the selected vertices directly. The
   renderer still chooses groups, interprets the scrolling texture prefix,
   clips the exceptions, orders draws and manages GU state. No patch to
   the active command list is required. The CPU and ME build the same
   packet in the two experimental arms. The third experimental mode also
   builds a CPU reference and checks every output byte.

### Ownership and failure

* Per launch the producer writes only its input lines, writes them back,
  publishes a sequence through the uncached alias after a barrier, then
  goes on working. The ME invalidates input ranges, works with its own
  scratch, writes back successful output, synchronizes, then publishes
  completion on a different line. Allegrex acquires, invalidates a
  line-rounded result and consumes it. No hardware coherence is assumed.
  Matrix batches reserve 86,848 bytes for the job plus separate scratch
  and control. Two water slots reserve 70,784 bytes total in the two-pool
  diagnostic. These are shared RAM costs in addition to the base program.
* The initial arms with Async active require the live mixer, idle audio state, at least
  8,448 queued bytes and less than 30 ms since the latest audio release.
  Recheck after copying. Excluding the currently playing block leaves about
  33 ms at the observed block size. The 30 ms gate leaves roughly 3 ms
  before a projected 33 ms release. This is a conservative predictor with
  jitter, not a guarantee of the next release. ME work has a nominal
  2 ms budget from entry and checks for audio or cancellation every
  16 history records, 32 water vertices or one row of bounds. A bounded
  collision chain prevents pathological lookup. The worker abandons
  partial output at a yield and services audio first. Cache operations
  and final acknowledgement also cost time. The period variant reads the
  actual audio reservation, requires two such blocks and subtracts
  3 ms from that period. It declines unknown sizes.
* A saturated slot, missing credit, disabled worker or excessive size
  immediately selects CPU processing. If the consumer arrives early it
  issues cancellation and computes into independent memory. A worker
  timeout, interrupt or exit alone never clears the outstanding sequence.
  A hung writer can therefore strand the slot indefinitely. No retry
  overwrites it. Matrix fallback reads the original game inputs, while
  water fallback shares only read-only input. A selected water buffer also
  remains locked through successful GU sync. No host reset or suspend is
  used as a graphics fence. The harness resets between completed runs.
* These are single-fixture, fixed-mode diagnostics. There is no hot worker
  restart or production suspend handler added here. Before supporting
  arbitrary transitions, close admission, change the worker epoch, drain
  or quarantine published storage, prove worker stop and GE retirement
  independently, then reinitialize mappings and caches. A late interrupt
  cannot establish either condition. In particular do not enable a second
  worker on the same buffers after wake. Keep the emulator and Vita CPU
  paths independent of all experimental state.

## PSPLink measurements

The [runner and reproduction notes](../experiments/parallel/README.md)
identify the binaries and captures. One physical PSP, devkit 06060110,
TempAR loaded, unified GU Fast, widescreen 480 × 272, Async, warm 222/111
unless specified. Each trial resets via PSPLink, seeds both generators,
keeps the normal interpolation phase and uses the existing VI observer.
Timing runs omit image copies. [The analyzer](../experiments/parallel/analyze.py)
rejects missing events, ownership errors and inconsistent clocks.
Changes/s and repeats use adjacent recognized selections. Worst uses the
longest time covering 30 changes in an unbroken run. The controller metric
is time since the sampled input, excluding physical button-to-poll and LCD
latency. See [the presentation protocol](presentation.md).

The ME Count register was stopped in the first validation PRX. The timed
builds initialize Count and Compare after exception setup using the
[existing probe](../experiments/me-local/probe.c). No local allocation
or VME reconfiguration is added. Unwrap against consecutive audio jobs.
Fit one affine clock per capture, constraining each measured start and
end to lie between CPU submission and observation. The graphics lower
bound uses producer entry, with timestamp rounding allowance. Choose
the midpoint feasible slope then midpoint feasible offset. At 222 the
rate was about 220.909 ticks/µs. The feasible offset width at the chosen
slope was 36 µs on Bolse, 3.6 on Macbeth and 27 on Zoness ME. Queue
estimates below include final producer checks. Do not rank differences
smaller than clock uncertainty. The ME service window includes cache
work and stalls. Intersection with simulation or traversal is concurrent
wall time. It does not show simultaneous retired instructions or isolate
bus stalls. Only accepted jobs count towards useful overlap.

### Distinct presentation

These are whole windows. P99 is in ms. Ready starts at render entry,
after simulation and batch publication. Poll ends at the first selection
for the tick. The last two columns have different origins.

| Fixture and arm | Changes/s | Repeats / known | Misses | Worst 30/s | Ready p99 | Poll p99 |
|---|---:|---:|---:|---:|---:|---:|
| Bolse original | 58.74 | 12/598 | 12 | 47.31 | 19.881 | 41.925 |
| Bolse inline | 58.64 | 13/599 | 12 | 47.31 | 19.217 | 42.390 |
| Bolse ME | 58.74 | 12/598 | 12 | 47.31 | 19.563 | 42.774 |
| Macbeth original | 57.37 | 48/1118 | 48 | 41.82 | 21.272 | 41.056 |
| Macbeth inline | 57.04 | 54/1118 | 54 | 40.87 | 20.766 | 40.738 |
| Macbeth ME | 57.15 | 52/1118 | 52 | 40.86 | 21.079 | 40.947 |
| Zoness original | 59.19 | 14/1118 | 14 | 51.38 | 18.109 | 40.242 |
| Zoness inline | 59.13 | 15/1116 | 16 | 51.38 | 18.008 | 41.023 |
| Zoness ME | 59.35 | 11/1118 | 11 | 52.88 | 18.150 | 39.171 |
| Zoness reverse ME | 59.35 | 11/1118 | 11 | 52.87 | 18.111 | 40.651 |
| Zoness reverse original | 59.14 | 15/1118 | 15 | 51.37 | 18.086 | 40.499 |

### Critical path

Mean milliseconds in original / inline / ME order, on the three-way
intersection of simulation signatures and interpolation samples. The path
begins at simulation start and ends before taking the display ownership
fence. The heavy ranges use the same fixed tick numbers in each arm.

| Metric | Bolse | Macbeth | Zoness |
|---|---:|---:|---:|
| Fresh / Replay matches | 300 / 275 | 556 / 449 | 560 / 523 |
| Fresh traversal | 9.539 / 9.508 / 9.459 | 15.169 / 14.809 / 15.168 | 12.743 / 12.802 / 12.675 |
| Replay traversal | 5.323 / 5.323 / 5.307 | 10.574 / 10.603 / 10.605 | 9.048 / 9.269 / 9.192 |
| Fresh path | 17.296 / 17.393 / 17.234 | 20.867 / 21.191 / 20.885 | 20.612 / 20.702 / 20.158 |
| Heavy ticks inclusive | 870–899 | 732–757 | 1049–1070 |
| Heavy Fresh matches | 30 | 24 | 22 |
| Heavy Fresh path | 26.679 / 26.815 / 26.546 | 25.491 / 25.750 / 25.729 | 24.252 / 24.471 / 23.736 |

* Bolse had just 38.3 slots per interpolated presentation on average.
  The original join took 85 µs on average. Inline packing and execution
  took 240 µs. ME submission or fallback averaged 86 µs plus 16 µs
  consumption on hits. No cadence improvement. An average heavy Fresh path
  of 26.55 ms leaves only 6.82 ms in the tick for Replay and all other costs.
* In Macbeth inline reduced Fresh traversal by 0.36 ms while adding
  0.65 ms to preparation. Of 559 interpolated attempts, 163 had no
  credit and 195 of 396 publications missed first use. A successful
  asynchronous job overlapped roughly half a millisecond of traversal.
  The snapshot alone averaged 199 µs. The existing matcher averaged
  207 µs, and a late job can still require the whole original path.
  Keep VFPU resolution on Allegrex. Moving the first-use wait into
  traversal would stall this critical path.
* In Zoness the ME path saved 454 and 469 µs across 560 paired Fresh
  samples in each order. Every nonoverlapping 40-tick block had a lower
  mean in both comparisons. Matched Replay traversal rose by 148 and
  164 µs on 537 and 535 common samples. Inline also showed a Replay
  penalty. Placement and different interrupt phases remain candidates.
  The two orders are replications on one unit, not independent samples
  from multiple devices. Both reduced repeats. Poll p99 moved in opposite
  directions and the worst window still missed the target.

### Worker occupancy and transfer cost

Times in µs. Mean service and cache columns include unsuccessful work.
Max gap is the longest observed interval between instrumented checks,
excluding the completion stores. The final graphics bookkeeping can also
delay audio. A mean overlap per opportunity includes all fallback cases
as zero useful work.

| Job | Used / published / opportunities | Prepublish to start | Service mean / p99 | ME cache mean | Max gap | Overlap per hit / opportunity |
|---|---:|---:|---:|---:|---:|---:|
| Bolse transforms | 219 / 219 / 300 | 26 | 171 / 439 | 20 | 64 | 88 / 65 |
| Macbeth transforms | 201 / 396 / 559 | 10 | 639 / 701 | 57 | 77 | 506 / 182 |
| Zoness water | 373 / 373 / 560 | 20 | 686 / 705 | 44 | 90 | 686 / 457 |
| Zoness water reverse | 374 / 374 / 560 | 21 | 686 / 706 | 44 | 90 | 686 / 458 |

The first water run averaged 93 µs to snapshot and 12 µs to write back.
Consumption including acquisition averaged 25 µs, p99 22 µs with a
1,322 µs outlier. Producer time including misses fell from 729 µs to
383 µs. Inline cost 815 µs. Input and output cover about 5,248 and
15,040 bytes of line ranges per admitted tick. These are footprint estimates.
Cache hits, write allocation, GE reads and arbitration affect actual DDR
traffic. The original GE stream still has to be read. The extra copying
and CPU invalidations make the result smaller than ME execution time.

### Audio and polling

At 222 the following measurements include graphics traffic. The queue
column is the minimum and mean at frame dispatch, including the playing
block. The release delay includes polling and clock fit uncertainty.
A graphics-only blocking interval cannot be inferred by subtracting
the maxima of different runs.

| ME arm | Services | Service mean / p99 / max ms | Max release delay µs | Queue ms | GE sync mean / p99 µs |
|---|---:|---:|---:|---:|---:|
| Bolse | 304 | 9.503 / 10.674 / 10.709 | 24 | 66 / 91 | 207 / 572 |
| Macbeth | 566 | 8.194 / 10.774 / 11.052 | 5 | 66 / 92 | 178 / 534 |
| Zoness | 566 | 8.021 / 10.532 / 10.746 | 20 | 66 / 94 | 232 / 1509 |
| Zoness reverse | 566 | 8.023 / 10.537 / 10.743 | 93 | 66 / 94 | 228 / 1481 |

Mean service in the first three original controls was 9.500, 8.191 and
8.022 ms respectively. The ME still had the VME envelope context on
each measured job. This marker establishes eligibility. It cannot count
VME instructions. The active path still signals Allegrex on audio
completion. Graphics completion is consumed at a dependency without
waking another thread.

On Macbeth ticks 700–819 with graphics jobs disabled, increasing idle
backoff from 64 to 1,024 iterations changed estimated mean audio start
delay from 16 to 31 µs, maximum from 18 to 44 µs and mean service from
8.668 to 8.670 ms. Mean Fresh path was 22.24 versus 21.97 ms and repeats
19 versus 18. These are exploratory runs with clock offset widths of
29 and 37 µs. A polling cost is plausible but there is no reliable
throughput win here. Retain the existing backoff and interrupt. Idle
power and DDR transactions were unavailable. Private scratch remains
in ordinary RAM. A local-memory trial would have to beat snapshot and
consumer costs that moving private scratch cannot eliminate.

### What ran concurrently

The two [reproducible timelines](../experiments/parallel/README.md#read-the-captures)
show why moving the job earlier matters. Times below are µs relative to
the return of the producer. The ME times use the fitted clock. Gaps on
the ME have no recorded synthesis or graphics, which allows idle polling
and bookkeeping. Blank CPU intervals can include uninstrumented work.

| Zoness job 783 | Allegrex | ME | GE and display |
|---|---|---|---|
| −3806 to +2746 | Simulation and recording, publish near zero | Water +16 to +702 | Previous sync already complete |
| +3057 to +20595 | Fresh traversal, acquire packet by +3933 | Audio +6735 to +17481 | GU stream, VBlank +4345, no GE sampler |
| +20628 to +21021 | Sync to +20769, acquire, swap returns +20812 | No marked work | Next VBlank +21021 |

The producer has over 3 ms of spare time between job completion and
receipt. All 747 accepted jobs across both 222 timing runs fit within
the recording interval. This advantage comes from parallelism between
Allegrex and ME **before** the GE needs this geometry.

| Macbeth job 732 | Allegrex | ME | GE and display |
|---|---|---|---|
| −5388 to −230 | Simulation and recording | No marked work | Previous sync complete |
| 0 to +754 | Fresh starts +109, observes result +754 | Transform +6 to +693 | Running sample +231 |
| +754 to +20574 | Fresh continues | Audio +7585 to +15472 | VBlanks +2051 and +18701, twelve stall samples |
| +20605 to +20808 | GE sync then swap | No marked work | Sync returns +20764 |

The Macbeth probe uses a separate Allegrex thread, which preempts the
game to ask the driver for state. At +231 the frontend is in progress
and the ME job is live. This is overlapping work at the interval level.
A sample cannot demonstrate that three processors retired instructions
on the same cycle. The job still leaves almost the entire traversal
ahead of it. The scene benefits more from eliminating work there.

### GE status and observer cost

The [driver's polling path](https://github.com/uofw/uofw/blob/master/src/kd/ge/ge.c#L2240-L2283)
compares the recorded stall pointer with the GE list address. The
first probe returned running 4,436 times and stalled zero times despite
a 16.87 ms average live list and 0.27 ms final sync. The SDK publishes
an uncached pointer. For a control we wrapped only the stall update,
masking its address to the physical alias. The CPU continues to write
through the uncached alias. The same binary allows both settings.
No changes to list order, command contents or publication cadence.

With the mask and randomized 550–2,597 µs sleeps, Macbeth had 1,591
stalled, 273 running, 22 done and two invalid-ID samples near retirement.
Multiplying fractions by 15.216 ms mean list wall gives roughly **12.82 ms
at the stall and 2.20 ms running**. These are sample estimates. The
latter includes any wait inside an executing command. It is an upper
proxy for useful drawing. Two running and 16 stalled observations landed
within consumed transform jobs. During synthesis 60 were running, 408
stalled and eight done. The submitting thread accrued 13.221 ms run time
per list including memory stalls, with 22.2 interrupt preemptions.
The remaining time includes yielding, other threads and final sync.

Leaving the pointer unchanged in that same binary yielded 1,876 running
and zero stalled samples. Both runs submitted 209 frames and missed
31 deadlines. The more frequent first probe missed 52. This is strong
evidence of an alias-sensitive status query and a costly observer.
Do not infer production utilization from these percentages. The results
favor keeping early publication while reducing producer work between
draws. No GE status call is needed in the candidate or production path.

### Other workloads and controls

* **Titania** at ticks 3250–3799 consumed 366 of 400 transform
  submissions in 550 opportunities. Mean queue estimate was 9 µs,
  service 446 µs including 47 µs of cache work, with 213 µs useful
  overlap per opportunity. Maximum yield gap was 82 µs. Mean audio
  service was 7.874 ms, maximum 10.878, with at least 66 ms queued.
  Mean Fresh and Replay traversal was 11.210 and 8.043 ms. Mean Fresh
  path was 16.673 ms, rising to 23.236 ms on the last 18 ticks.
  Six misses and six repeats in 1,098 pairs gave 59.61 changes/s,
  worst 52.88. Ready and poll p99 were 17.400 and 33.193 ms.
  The archived `w222-final` control measured 59.72 with four repeats
  and a 22.250 ms heavy path. Different binary layouts preclude
  attributing the difference to the job.
* **333/166 Zoness** ran at 59.94 changes/s with zero repeats or
  misses in 1,118 pairs and a worst window of 59.93 in both arms.
  The ME completed all 432 published packets, averaging 457 µs.
  Fresh path fell from 12.580 to 12.378 ms, while Replay traversal
  increased from 5.689 to 5.751 ms. Spare time absorbed both changes.
* **Aquas** at ticks 3740–3890 exposed two separate limits. The fixed
  lead rejected 158/158 opportunities. At 528 frames, the dispatch
  queue usually holds 33–49.5 ms, below the original 66 ms threshold.
  The live period then admitted 104 of 156, including opportunities for
  intermediate Replay. **All 104 missed first use**. The snapshot alone
  averaged 513 µs plus 30 µs writeback. Queue estimate was 24 µs,
  service including cancellation 655 µs, ME cache 83 µs, check gap at
  most 57 µs. Audio still ran in 4.351 ms mean, 5.584 maximum, with a
  maximum fitted release delay of 20 µs and at least 33 ms queued.
  This was a useful negative control. The builds and sample mixes differ.

| Aquas period | Changes/s | Repeats | Misses | Worst | Sim / Fresh / Replay ms | Fresh path ms | Ready / poll p99 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| Fixed | 34.12 | 193/448 | 196 | 27.24 | 14.37 / 22.38 / 16.28 | 37.58 | 28.46 / 57.29 |
| Live | 33.32 | 199/448 | 201 | 26.06 | 14.44 / 23.00 / 16.48 | 38.35 | 29.19 / 59.14 |

Aquas needs three presentations in 50.05 ms. Using the fixed run's
observed means gives roughly 69.3 ms for simulation and three traversals
alone. This is a scale estimate using the surviving Replay workload.
The missing Replays could have different costs. Even free matrix
correspondence cannot bridge that gap. All 150 observed simulation
steps in each run still advanced by three VIs.

### Validation

The initial Bolse comparison checked 220 accepted batches and 7,192
resolved transforms. Indices and multiplicity decisions were exact and
all checked matrix elements passed the relative plus absolute tolerance.
Zoness verified 381 complete packets in Fast widescreen (110,109
vertices) and 419 in Accurate 4:3 (121,091 vertices) with zero byte
differences. Five paired widescreen Fresh captures at ticks 540, 925,
1040, 1060 and 1070 had zero differing pixels out of 125,760 per image
below the overlay. Ticks 540, 1040 and 1060 consumed ME output. The other
two exercised fallback. Validation runs duplicate computation and copy
images. The 4:3 run is a correctness check only.

The host suite compares 5,000 randomized world pairs with the production
matcher and tests cancellation and dense collisions. The packet harness
forces late completion, stale acknowledgement, GE pinning, wrap, bad
output, cancellation and insufficient credit. Pacing, scanout, display
ownership and audio transition tests passed. The normal unified
`make -j12 psp` succeeded. The EBOOT SHA-256 remained
`c2bdb16f3e91837a7b6605ac1482b3b6aca7ab00b4733f4742e360e69fff87ca`.
All generated data, captures and builds stay under the ignored build tree.

## Macbeth and aspect ratio

[Three arms of one PRX](../experiments/parallel/README.md#macbeth-aspect-and-clipping-controls)
ran ticks 540–1099 in GU Fast with Async and no graphics jobs.
The shield-assisted route, clock, seeding and camera inputs were held
fixed. Column times are whole-window means and include preemption.

| Aspect and ground | Changes/s | Repeats / 1118 | Worst 30/s | Simulation ms | Fresh / Replay traversal ms | Ready p99 ms |
|---|---:|---:|---:|---:|---:|---:|
| 4:3 standard | 44.93 | 280 | 32.11 | 5.31 | 19.25 / 15.33 | 25.51 |
| 16:9 standard | 57.58 | 44 | 41.82 | 5.37 | 14.97 / 10.85 | 20.38 |
| 16:9 without side tiles | 58.33 | 30 | 42.81 | 5.46 | 14.08 / 10.62 | 21.71 |

Macbeth is **faster in widescreen**. On 524 common Fresh samples,
4:3 spends 0.673 versus 1.120 ms on ground but 12.717 versus 8.168 ms
on objects. Actors alone rise from 5.614 to 8.862 ms and scenery from
2.492 to 3.800 ms. The GE tail stays at about 0.18 ms. On 270 common
Replays, objects cost 11.618 versus 6.676 ms. Matching uses position,
path progress, player state, shields, tick and interpolation. It does
not fingerprint every particle or cache hit.

[Background recording](../src/engine/fox_bg.c) submits two backdrops
in both modes. The two central ground strips each gain two copies at
x = ±8000. Each [ground list](../src/assets/ast_macbeth/ast_macbeth.c)
contains six vertices and four triangles spanning x = ±4000. Thus the
four additions extend coverage and issue 24 vertex loads and 16 triangles.
The omission control leaves the widescreen projection intact. Ground
falls 1.110 → 0.658 ms on 559 matched Fresh and 1.047 → 0.635 ms on
497 Replays. Removing it also changes matrix counts and downstream
timings. In the 25 matched heavy Fresh samples ground saves 0.33 ms
while objects rise 2.53 ms. The small cadence gain does not establish
a fix for the burst.

### Where the extra time goes

The [viewport resolver](../src/psp/gfx/gfx_psp_dl.c) can label a
4:3 projection centered UI because its ratio is below 1.5. The
[GU backend](../src/psp/gfx/gfx_psp_backend_gu.c) maps that policy back
to full in pillarbox mode. Its mesh side guard tests the original policy.
The [retained decision](../src/psp/gfx/gfx_psp_retained_mesh.inc.c)
therefore tests a side limit of one instead of eight even for a
perspective mesh that could be protected by the active scissor.

The audit samples five Fresh frames in ticks 724–765. Every arm
averages 153 object list visits and 3,597 commands. The following
counts isolate the work inside them. Audit timers are excluded from
the presentation results.

| Arm | Persistent visits total | Clip fallback total | CPU vertices loaded / lit per Fresh | Clipped triangles per Fresh |
|---|---:|---:|---:|---:|
| Wide | 308 | 7 guard | 16.6 / 16.6 | 5.2 |
| Wide without sides | 308 | 7 guard | 16.6 / 16.6 | 5.2 |
| 4:3 | 240 | 71 viewport | 402.8 / 395.0 | 72.4 |

In the wide timing control, across the full 26 ticks at 732–757,
the workload changes even with the normal guard. The original transforms
PRX measured 18.481 ms Fresh traversal inside versus 15.014 outside.
Effects and shots contributed 3.251 versus 1.225 ms, scenery 3.399
versus 2.565 and backdrop, stars and HUD 3.253 versus 2.455. Actor
time fell from 5.847 to 5.511 ms but was still the largest individual
category. Ground fell from 1.094 to 0.983 ms. The 25.534 ms mean
simulation-to-ready path leaves 7.83 ms of a 33.37 ms tick. Surviving
Replays needed 16.030 ms to ready. This is a burst on an expensive
object workload with too little time left to present the endpoint.
Aquas costs more per Fresh and runs at a different simulation rate.

### Isolating the 4:3 decision

One further same-binary pair changes only the side-guard eligibility
of retained centered perspective draws which GU maps back to full.
The normal subviewport, HUD scale, guard and scissor checks still
apply. Both runs included the same three framebuffer copy points.

| 4:3 | Changes/s | Repeats / 1118 | Misses | Worst | Fresh objects ms | Fresh traversal ms | Replay traversal ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| Original | 44.12 | 295 | 296 | 31.00 | 12.978 | 19.519 | 15.504 |
| Effective viewport | 56.62 | 62 | 62 | 39.96 | 8.501 | 14.899 | 10.873 |

There were 509 common Fresh and 251 common Replay samples. Ground
averaged 665 and 666 µs on Fresh. Objects explain 4.477 ms of the
4.620 ms change. That isolates the primary aspect penalty. All six
images had black borders below the overlay. However, ticks 548, 820
and 1090 differed by 3,313, 2,258 and 1,399 scene pixels. Of these
61, 206 and 222 exceeded one RGB565 unit in a channel. Keep the change
experimental pending an edge, depth and lighting review. The evidence
supports correcting eligibility independently of ME scheduling.

### Opening camera versus gameplay

The first attempt armed on the title counter. The corrected intro
PRX (`99caefaf05ea`) waits for the level counter reset. Both runs
report intro state on all 92 simulation ticks. The gameplay audit
records active state. Same-tick comparisons below exclude the top ten
overlay rows and use identical player signatures and sample phases.

| Camera | Tick | Changed RGB565 pixels without sides | Inclusive changed region |
|---|---:|---:|---|
| Intro | 32 | 0 | None below overlay |
| Intro | 70 | 1058 | x 0–36, y 10–65 |
| Intro | 106 | 4 | x 0–1, y 10–12 |
| Active | 732 | 32 | x 396–422, y 92–93 |
| Active | 745 | 124 | x 415–477, y 109–110 |
| Active | 756 | 115 | x 405–479, y 113–115 |

The pan exposes a substantial left-edge region. The sampled gameplay
differences are much thinner and near the right horizon. These results
support the reported opening gap and show a small gameplay contribution
too. Keep coverage. A better experiment would independently reject
each side tile only when its bounds are outside the interpolated frustum,
including turns, rolls and cutscenes. A blanket gameplay switch risks
visible seams and would leave the main burst intact.

All 35 completed analyzed runs reported live Async audio, nonzero
signal on every sampled block and zero starvations, audio errors or
ME errors. The separate short leaf audits perturb pacing. The 4:3 and
omitted-side audits recorded two and one simulation misses respectively.
Timing runs recorded no simulation or submit misses.

## Recommendation and hardware checklist

Keep the existing GE publication rhythm, interpolation pools, VFPU
resolver, interrupt-driven audio completion and persistent audio worker.
Prefer removing expensive state changes, redundant geometry and
avoidable fallback before adding another command producer. For work
that survives elimination, look for a producer early in recording
with a compact immutable source, several milliseconds to first use
and multiple consumers. The water packet is a working example. Its
cadence improvement is too small to justify shipping a second lifetime
protocol without additional transition tests.

Keep job admission tied to sample lead and release history. Preserve
bounded audio yields in addition to the predictive gate. The main
timing traces showed no fitted audio releases inside graphics service.
That measures the workload under admission and leaves worst-case
collision behavior unqualified. No direct power, DDR bandwidth,
optical input latency or listening test was available. The reusable
parts for n64psp are a line-separated ownership channel, release and
acquire helpers, optional packet retirement at successful GE sync
and an alias-aware list sampler. Keep mission recipes, identity rules,
packet formats and audio deadlines local until a second caller exists.

Before production use on PSP hardware

- Repeat paired 480 × 272 Fast runs at 222/111 with Async, including
  the busiest windows. Require unique eligible selections and inspect
  both simulation steps and interpolation progression.
- Inspect water seams, train silhouettes, terrain edges and pillarbox
  borders in Accurate and Fast. Check opening and gameplay separately.
- Listen through radio and scene transitions. Stress short audio
  reservations, cancellation, queue pressure and delayed completion.
- Verify pause, HOME, suspend, resume and scene changes with outstanding
  work after implementing the retirement protocol. Exercise the CPU
  fallback on emulator and Vita. These lifecycle tests remain open.
