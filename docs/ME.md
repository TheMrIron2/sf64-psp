# Media Engine research

[Build and replay instructions](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/audio-capacity/README.md)
include the exact host tests, fixture modes, report commands and quiet
campaign packaging. Use the script in the branch for reproductions.

## Baseline and evidence

This notebook separates implementation observations, historical console data,
new PSPLink measurements and proposals. See [VME](VME.md) for the datapath.
The starting point is native `51ed6b08efd42ddb80f3148923b085afddd5a408`,
also the remote head at branch creation. Existing local campaign and n64psp
changes travelled with it. The preserved GU campaign under
`build/experiments/audio-optimisation/reference/` is the original
`build/psp/campaign-release/` package. Verify with `sha256sum -c sha256.txt`
inside that directory. EBOOT SHA-256 starts `43e1e880f4275d74`, kcall
`3f35bdcea388a5d9`. The newer manual build had the FPS overlay enabled.
It is archived separately as `manual-before`.

## SF64 task contract

Read `src/audio/audio_thread.c:AudioThread_CreateTask`,
`src/psp/audio_me.c:meLibOnProcess` and `src/psp/audio_output.c:psp_audio_output_thread`.
The producer waits before reuse, commits the previous reserved PCM in Async,
handles game commands and builds an ABI list with AudioSynth_Update. Sync mixes
on Allegrex. Off bypasses synthesis. Async publishes the command list and
referenced inputs with writeback, drains the completion semaphore and publishes
RUN through an uncached mailbox. The ME invalidates inputs, interprets, validates
the mixer, writes back outputs and mixer, synchronises, publishes IDLE and
optionally interrupts Allegrex. The consumer invalidates writes. A 32 kHz
stereo queue targets three blocks, including the block held across blocking
output. An empty queue at return is a starvation indicator. It cannot certify
an audible DAC underrun.

Completion observation includes the delay until the next producer demand.
Separately time the ME around input, interpreter and output using its own
Count register. Calibrate against successive Allegrex publication times.
Compare service with both block duration and actual next demand. Keep sampled
opcode timings out of the clean task distribution and export after the window.
Use the seeded frame-pacing fixture with GU Fast at 333 MHz.

## Processor and publication

**External sources.** The [survival guide](https://github.com/TheMrIron2/psp-survival-guide/blob/fe2d4001d1ae92fed9aaf6c5efca550f2de085f2/optimisation.md)
describes the ME as a second MIPS processor without Allegrex VFPU, with
2 MiB local RAM on Phat and 4 MiB on later systems. That includes memory
used by the runtime. Do not equate this with GE VRAM or assume all of it
is allocatable. Scalar integer, HI/LO MADD and scalar FPU use have working
examples in OOT. Preserve FCSR across workload changes. Check the linked
call graph for VFPU, libc copies, profiling, kernel stubs and implicit
compiler helpers. Use explicit ME-safe implementations. A C fallback
executed on Allegrex establishes neither ME instruction safety nor ME speed.

See [custom core](https://github.com/mcidclan/psp-media-engine-custom-core/tree/fe871e12754060f3b42fbca6b251bb8ee3ade453)
`hw-registers.h`, `me-core.h`, `me-lib.c` and `me-core-mapper.h`.
The mapper uses model-specific tables, ME local base zero, main RAM via
the configured mapping and user uncached alias bit 0x40000000. Keep the
64-byte line as the transfer unit including the final padding. A sync
orders access but cannot publish dirty cache contents. A cached stale
writer can undo an uncached update later. Align inputs, outputs, metadata
and allocator strides, assign one writer per line and never invalidate a
line containing unrelated dirty bytes. Publish code before executing a
new image and handle instruction cache independently. Cache capacities,
replacement, contention and cross-model timing remain unmeasured here.

**SF64 implementation history.** Initial worker
`174cd1483f3d42ec1d7190f025d882e607d98860`, range publication and semaphores
`0c49a1dd54a8897ac87e6571b0d8bb2f84bd2ae2`, runtime modes
`2f12fe98e30de5ab6c0316e56ca95d874600b3bd`. See PspAudioMe_Boot and
PspAudioMe_Init in `src/psp/audio_me.c`. The mapped core and kcall start
the BOOTING worker. Allegrex releases it, waits for READY and sets up the
optional completion interrupt. The worker polls when idle. Unoccupied
service time does not imply a sleeping core. The 250 ms watchdog and
10 ms interrupt recovery interval are fault handling, far beyond a block.
STOP leads to HALTED in the worker. A request to stop is not proof of
termination. Current mode switching drains audio and transfers mixer
ownership. A still-running job bars CPU fallback. A future graphics worker
must acknowledge cancellation and release GE references separately.

**Production launch model.** [MIST](https://github.com/mcidclan/psp-media-engine-mist/tree/5c5743fcfbd237e43b40e783d314a1f8edbe1b60)
runs each audio batch as a finite task under the firmware wrapper. The
scheduler verifies the retained task entry after resume. The production VME
envelope path releases its DSP clocks before the task returns to firmware.
See the [build and suspend checklist](media-engine-mist.md). The worker
described above remains available for the legacy VME diagnostics.

## PSPLink baseline checkpoint

Physical Type B via WSL, CPU reports 333 MHz, requested bus 166 MHz,
no independent model identification. GU Fast, neutral controls, fixed seed,
60 Hz target. Captures under `build/experiments/frame-pacing/captures/audio-base`.
The original probe and its build scripts are preserved under
`build/experiments/audio-optimisation/baseline`, PRX SHA-256
`8224495fb0acf22f673ff6437782b8d506f6d977ef3c855df75b89bac0a76e83`.
Production has no probes. The diagnostic uses the same native-world.pak
(SHA-256 `3d2f8f4ca4679b2ba4b8f743b86e2c404f31d8192f4d6c4decc6bb116858ed93`).
These historical commands use the [archived research checkout](https://github.com/TheMrIron2/sf64-psp/tree/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f). Run them from that repository root with one fixture per reset.

```sh
usbipd.exe attach --wsl --busid 8-2
mkdir -p build/experiments/audio-optimisation/hostfs
(cd build/experiments/audio-optimisation/hostfs && usbhostfs_pc)
# In another shell
NATIVE_FRAME_PACING=1 PSP_FPS_OVERLAY=0 NATIVE_MANUAL_BUILD_DIR=build/experiments/audio-optimisation/diagnostic bash experiments/native-bolse/build-manual.sh
AUDIO_TRIAL=original bash experiments/audio-capacity/build.sh
export PSPLINK_HOSTFS=build/experiments/audio-optimisation/hostfs
export PACE_BUILD=build/experiments/audio-optimisation/diagnostic
bash experiments/frame-pacing/run.sh audio-base A
timeout 5 pspsh -e reset
sleep 4
usbipd.exe attach --wsl --busid 8-2
bash experiments/frame-pacing/run.sh audio-base B
python3 experiments/audio-capacity/report.py build/experiments/frame-pacing/captures/audio-base/{A,B}
```

Use a new label on rerun. Check the bus ID first. The runner stages the
matching unified kcall. A and B here mean missions, not code variants.
All times below in ms unless marked. Task wait includes completion
invalidation. ME service brackets input invalidation through output sync,
excluding mailbox dispatch and notification. The sampled interpreter runs
every 17th job with per-op Count brackets. Jobs not sampled use the ordinary
interpreter. Count deltas between successive starts divided by corresponding
publication intervals gave a median 331.36 ticks/µs in both scenes.
The mailbox and reporting probes themselves cost time. Treat short opcode
times as rankings including counter overhead, not isolated instruction costs.

| Physical baseline | Aquas ticks 3740–3890 | Bolse ticks 600–899 |
| --- | ---: | ---: |
| Completed jobs / timed by opcode | 457 / 26 | 607 / 36 |
| Unsampled service mean / p95 / p99 / max | 5.972 / 8.426 / 9.348 / 9.781 | 8.201 / 10.657 / 12.156 / 12.499 |
| Mixer alone mean | 5.799 | 7.989 |
| Duty estimate / longest service margin in 16.5 ms | 36.20% / 6.719 | 49.71% / 4.001 |
| Synthesis / range collection / CPU writeback / invalidate | .545 / .130 / .031 / .018 | .861 / .172 / .037 / .022 |
| PCM statistics scan / producer ME wait | .053 / 6.128 | .055 / 8.360 |
| Commands per job | 516.57 | 634.16 |
| Envelope calls / total time per sampled job | 51.23 / 2.375 | 61.42 / 2.843 |
| ADPCM calls / total | 51.58 / 1.449 | 67.25 / 2.819 |
| Resample calls / total | 51.23 / 1.318 | 61.42 / 1.583 |
| Software swaps/s / frontend mean | 59.363 / 12.007 | 59.892 / 6.559 |
| Estimated fraction of ME span inside frontend wall interval | 71.08% | 37.99% |

All 1,064 waits found work running. The producer asks almost immediately,
so its wait is a dependency, not an available gap before demand. It can
sleep while graphics runs. Overlap uses release plus calibrated service,
not hardware GE occupancy or a CPU run clock. All jobs hit the 16-input-range
limit and used the full publication fallback. Output ranges averaged 22.47
and 26.00. No loss of trace records, empty queue at output return, output
errors, rejects or ME errors. Next compare stereo mixing, scalar predictor
and logging-only PCM inspection within the same executable.

## Comparison protocol and negative control

The quieter seeded Meteo control (2288–2593) recorded 619 Async jobs,
582 unsampled. Mean / p99 / max service 4.820 / 8.369 / 8.936 ms,
29.21% duty, zero output errors or queue empties. The same executable
delivered 59.931 swaps/s Async versus 59.926 Off, frontend wall time
6.245 versus 5.408 ms. This includes preemption and memory effects and
does not isolate a graphics optimisation. Use modes M and O separately.

The comparison rotates original, stereo scalar rewrite, integer MADD
predictor, then both by submission serial modulo four. Never interpret
the four-way average as an optimised build. On every 17th job compare
one live decode and one stereo mix to the old implementation from the
same input, including full mixer storage and the external decoder history.
Exclude those jobs from variant timing. Only for the scan comparison,
odd arms skip reading PCM for diagnostics. Measure errors and queue health
independently of the ME's success code.

**Rejected diagnostic** `audio-ab/B` (PRX `08b80a4eaf97f1c8`). All 264
checks per operation matched, yet 1,024 jobs ran in ten seconds, queue
depth stayed zero and no output completion was recorded. The symbol map
placed ME counters at 0x11bebc0 and Allegrex reservation fields at
0x11bebd8 in the same 64-byte line. False sharing is the leading explanation.
The replacement gives the counters their own complete line and uses a
separate statically addressed shadow instead of switching the live pointer.
The report now rejects missing output. This failure is a reason to audit
the final linked image even if each individual transfer looks correct.

## Rendering literature and requirements

**External implementations.** [OOT-PSP](https://github.com/z2442/oot-PSP/commit/afc762c4d1a30a4f71411720be486c035af3de35)
is the published main tip at inspection. Earlier graphics work
`b6c4ce289290447c9de12c133f5414d979e1afd6` precedes it. Checked all
published heads including subsequent PC_Port
`0e2d3b119bf14edf6076b282689c1bf15bab9d7c`. Relative to that main tip,
the latter changes Fast3D, compatibility definitions and mixer pointer
width / padding in src/port/psp. It does not replace the ME driver or
audio worker. Recheck upstream before implementing.

* In `src/port/psp/oot_psp_me_render.c`, the Allegrex driver runs above
  gameplay priority, publishes inputs, sets RUN, handles service requests
  and updates GE stalls by serial. It sleeps in 100 µs polls. The 64-byte
  mailbox and separate whole-line renderer state, FCSR handover and ME
  writeback protocol matter as much as dispatch. The driver duration
  includes service and polling. Timeout disables rendering and returns
  without proving the worker has released its references.
* Follow `src/port/psp/sched_psp.c:289` to Enqueue. It copies task
  metadata and queues a pointer, with interrupts disabled while claiming
  a slot because the audio thread can also drain that queue. Outstanding
  work includes ordered non-render tasks. The game still limits in-flight
  frames. See `oot_psp_game.c:598` and `oot_psp_renderer.c:39` in the
  same directory for WaitIdle. In `gfx/gfx_psp_submit.c:166–220` the
  list and inline data are uncached. The translation unit override in
  `oot_psp_me_render_tu.h:20` redirects stall updates. Texture sync and
  monochrome service calls cross back in `gfx/gfx_scegu.c:182,518`.
  Copying a task descriptor does not snapshot mutable SF64 storage.
* `src/port/psp/oot_psp_audio_backend.c` polls audio before rendering and
  texture jobs. MeServiceAudio can build the list into private output via
  `src/audio/internal/synthesis.c:AudioSynth_BuildCommandListMe`.
  `src/port/psp/gfx/gfx_fast3d.c` yields every 256 commands. A single
  expensive SF64 native packet can violate a time bound despite such a
  command counter. Check inside material misses and long runs as well.
* `src/port/psp/oot_psp_mixer.c` uses LO-resident predictor sums,
  scalar storage and inactive VME readiness. Compare mixer history
  `74afcdac7b1e65e59789623c0e06d2721f221723`, cache changes
  `72e9cd2fc712d882130256a80bbb5f850d39ffa5` and suspend work
  `49b008d493087a130b36110c109c2ecf12ee2acd`. A historical VME
  startup regression is a reason to separate boot from DSP validation.
  The OOT gap audit in docs/codex identifies the same predictor lead.
* [Perfect Dark](https://github.com/z2442/perfect_dark-PSP/blob/e42ca9b76a2b72cc38da49ac5abb040596ad1cec/port/src/mixer_me.c)
  uses a four-entry sequence queue of command and auxiliary pointers and
  broad cache maintenance around mixerExecCommandList. Queue capacity
  alone does not extend the lifetime of those pointees or provide safe
  lookahead into the next SF64 reverb update.
* Local n64psp and published main match at
  `b65916a7f7ce6e860197e8923c52e1c6474f9834` before local edits.
  `include/n64psp/detail/memory_psp_impl.h` contains VFPU copies.
  Keep Allegrex fast paths off the ME. Good eventual library candidates
  are a scalar fixed-point decoder plus boundary vectors, cache-line
  ownership tests and a worker timing API. Keep scheduling, mutable
  package lifetime and the experiment harness project-specific.

## What the previous renderer trial established

**Historical physical PSP Go**, [scalar feasibility](optimisation.md#scalar-feasibility-on-the-psp-go).
Four Allegrex call sites switched to scalar math, with audio Off and a
VFPU-capable copy path. Aquas rose from 17.700 to 20.544 ms and Bolse from
21.328 to 24.089 ms. Neither was an ME execution measurement. The early
full frontend exceeded one 60 Hz interval before publication, audio or
driver service. Today the native campaign has prebuilt geometry, resident
mission packages and GE admission. New wall times include audio and a
different workload. Recount *remaining* transformed, lit, clipped and
fallback vertices before extrapolating any historical ratio.

**Proposed design.** Keep `src/psp/gfx/gfx_psp_dl.c` backend-neutral.
Split at an owned, immutable task boundary. The event thread must resume
forwarding VI messages while a driver handles the worker. Pin current and
previous interpolation generations, matrices, mutable vertices, texture
sources, segment backing and mission package generations through the last
reader. Snapshot mutable sources or fence them individually. Isolate pool
strides, worker state and GE-visible output by cache line. Let Allegrex
own GU start/finish, kernel calls, GE stall and enqueue, EDRAM operations
and presentation. Publish complete bounded chunks before advancing a
stall. Keep GE references alive beyond frontend completion. On transitions,
suspend and faults require separate producer cancellation, worker-stop
and GE-drain acknowledgements. Verify replay as well as fresh frames.
Start with a discardable packet preparation job. Where GE can consume
native geometry directly, remove software transformation before budgeting
an ME substitute. A shared VME would require a single context owner and
bounded drain before an audio yield.

## Graphics capacity model

A 528-frame block lasts 16.500 ms. For each adjacent pair of publications
with exactly one complete space reservation, subtract the reservation
bracket from the publication interval. This keeps mixer dependency,
handoff, wakeup, commit, generation and preemption in the cycle. Subtract
the result from one block duration. This **model** includes sampled jobs
and treats the whole reservation bracket as elastic, including a little
mutex and probe time. It ignores buffering credit, changes to cache and
bus contention, and future scheduling variation. It estimates the cost
of delaying every audio job. It is not a hardware guarantee.

| Baseline | Cycles | Mean / minimum margin ms | Cycles over one block with 1 / 2 / 4 ms added |
| --- | ---: | ---: | ---: |
| Aquas | 456 | 9.514 / 5.352 | 0 / 0 / 0 |
| Bolse | 605 | 6.878 / 1.656 | 0 / 3 / 24 |
| Meteo | 618 | 10.764 / 6.011 | 0 / 0 / 0 |

Bolse has 8.299 ms mean ME time outside audio but can absorb far less
uninterrupted delay. Start by polling at most every 250 µs including
publication and service, then inject 0.25, 0.5 and 1 ms bounded work with
a discardable result on hardware. Track worst service response and queue
depth through transitions before increasing that quantum. Reserve additional
time for contention. The CPU final GE sync averaged only 52 and 71 µs on
Aquas and Bolse. DIRECT publication can overlap traversal, so these spans
do not establish spare GE bandwidth.

## Scalar trial record

**Hypothesis.** Keep each triangular predictor sum in LO and stop reading
every stereo sample solely for logging. A separate stereo mixer rewrite
tested whether explicit channel temporaries beat compiler scheduling.
The comparison binary `c4a4f80c4d04b06bfc11fe42613b9e3f28d3682221cac5a2c4fbd321b8b4fd88`
(PRX) has the corrected state layout, ME test block at 0x11bcfc0,
shadow at 0x11bd000 and CPU reservation fields starting 0x11bed04.
The PSP was reconnected on 5-10. Always query the actual bus on reset.

For Bolse the four mean timings were 8.263, 8.234, 7.125 and 7.037 ms
(143, 143, 143 and 142 unsampled jobs respectively). Mean command counts
were 636, 636, 639 and 636. Predictor alone cut 1.138 ms, 13.8%, with
p99 10.298 versus 12.013 ms. The PCM scan bracket fell from 55.54 to
1.43 µs (304 and 303 blocks). All 107 cumulative live checks per operation
matched including pre-roll. 607 jobs, no queue empties, output errors,
rejects or ME errors. Rotation makes nearby jobs comparable without
guaranteeing identical voice content. Scan choice is coupled to envelope
choice, so only use the dedicated CPU scan bracket to price that change.

**Consumer contract.** Integer MADD reads LO as an accumulator. The low
word of the sum is independent of carry into HI. The inline constraint
keeps it in LO and declares HI clobbered. Preserve the signed shift by
11, final saturation and the last 16 samples. No approximation is needed.
A one-unit difference in a feedback predictor is not like an isolated
output rounding difference. Signed residual extraction is inherited.
The host fixture uses wrap semantics and disables shift sanitisation for
the existing negative shifts. It exercises the portable implementation.
The live checks exercise actual ME assembly. PCM sample inspection affects
only internal summary statistics. Enabled logging retains both scans.
No phase, reverb, scheduling or cache protocol change is required.

**Other opportunities.** OOT's ResampleSample uses individually rounded
products and final saturation. SF64 already takes that approach. A single
dot product with one rounding changes the filter. Preserve accumulator
carry, history and state[5] alignment in any future variant. The Bolse
baseline prices book loads at only 55 µs per sampled task. The source
pointer in `src/audio/audio_synthesis.c` can change with bookOffset and
streamed content. A persistent cache needs a generation key. Measure
before adding one. LOADBUFF and SAVEBUFF include byte copies. Do not call
Allegrex VFPU memcpy on the ME. Investigate aligned scalar transfers with
an explicit overlap contract.

**Preparation split.** AudioSynth_Update first calls AudioSeq_ProcessSequences
and AudioSynth_SyncSampleStates. Its second loop builds reverb and sample
commands and mutates note and DMA state. Time these two phases separately
before attempting the OOT split. Moving the entire second loop to the ME
also spends the very capacity a graphics worker needs. A better first CPU
test is to avoid repeated discovery of already-covered output lines while
preserving full writeback on input overflow. Verify exact line coverage
including overlapping cache lines. Do not skip input publication on the
assumption that a sample page is still immutable.

Aquas control, envelope, predictor and both averaged 6.062 / 5.992 /
5.284 / 5.255 ms (108 / 107 / 107 / 109 unsampled jobs). The predictor
arm had 506 commands versus 522 for control. Its 12.8% saving includes
some workload variation. p99 fell from 9.176 to 7.898 ms. Scan bracket
52.33 to 1.91 µs, 229 observations each. 694 checks per operation
including pre-roll, zero differences. 457 completed blocks without
queue, output or worker errors. The isolated layout resolved the observed
output failure. It does not identify a particular evicting instruction.

Keep the predictor and gate PCM statistics on existing logging. The
stereo rewrite alone varied by less than 1.2% of full service in both
scenes. Its small change relative to workload variation and mixed tails
does not justify promotion. The [archived capacity trial](https://github.com/TheMrIron2/sf64-psp/tree/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/audio-capacity) retains the patch for reproduction. Individual book and resample paths stay
unchanged. Integer MADD attribution and the published OOT revision are
in the literature section above.

## Preparation trial checkpoint

The selector-free predictor and scan build is archived locally at
`build/experiments/audio-optimisation/selected`, PRX
`36bf17955537c3c8366424cec48a302db37cfe989c34e5dce05c246e27cf838c`.
Bolse Fast Async delivered 607 blocks, mean / p95 / p99 / maximum
unsampled service 6.883 / 8.735 / 9.907 / 10.241 ms. Its ME duty was
41.72%. The shortest producer margin rose from 1.656 to 4.242 ms across
605 cycles. Mean command count changed from 634 to 620. Mean sampled
ADPCM time was 24.78 µs for 322 decoded bytes versus 41.92 for 321
before. Treat these as separate seeded windows. The rotating trial is
the stronger causal control.

**Physical delay test.** B2 in the same PRX held off audio for 166,000
Count ticks after each RUN. The input bracket rose from 120 to 621 µs.
607 completed blocks, mean / p99 / maximum unsampled service 7.450 /
10.769 / 10.986 ms including that delay. Minimum model margin 3.426 ms.
No empty returns, output errors, rejects or ME faults. This establishes
tolerance of about 0.50 ms added response time in this scene without
competing memory traffic. A useful first graphics slice is still 250 µs.
Split an expensive submission or abort it before the next audio request.

**Mode controls.** B1 switched to Sync and Accurate on the PSP, completing
609 blocks without ME jobs or output problems. It reached 42.661 swaps/s.
B3 Fast Off reached 59.898, with no synthesis, output or ME jobs.
B Fast Async reached 59.899. B1 changed two variables, so it only tests
functionality. The worker being initialised in Off is expected.

**Next hypothesis.** Each 0xc0-byte NoteSynthesisBuffers contains a
32-byte decoder and 32-byte final resampler state. Three ticks often
refer to the same addresses. A zeroed per-task table indexed by bits
5–11 of the address can skip the second full range search for both
inputs and outputs on an exact address match for ADPCM, S8DEC and
RESAMPLE. Null already has no effect. Equal indices with different
addresses still take the original path. Coverage only grows until reset.
Handle filters, loads and saves normally. The 512-byte table lives on
the 64 KiB Allegrex thread stack in `src/psp/ultra_reimpl.c`.
No extra ME publication is needed. The isolated test alternates jobs,
including initialisation and CPU writeback in the comparison. The
null and collision cases, overlapping lines and forced overflow passed
4,096 generated host lists. Measure command generation separately from
sequencing and sample state snapshots.

**Aquas confirmation before range changes.** 458 output completions,
431 unsampled services. Mean / p95 / p99 / maximum were 5.277 / 7.445 /
8.349 / 8.637 ms, duty 31.98%. Mean available time outside service
11.223 ms versus 10.528 baseline. Minimum producer margin 6.497 ms over
457 cycles. No empty returns, rejects, output errors or ME faults.
56.714 swaps/s, frontend mean 13.227 ms. The graphics cost in this
window increased relative to the original probe. Check the combined
build and compare layouts before attributing any change to audio.

**Host validation.** `check.py` compares 65,536 pairs including 32,768
consecutive decoder history updates without an INIT or LOOP. The tests
include both encodings, coefficient tables, saturation, gain wrap, channel
overlap and counts near batch boundaries. The compared PCM in DMEM and
persistent state matched, implying zero peak and RMS difference for these
vectors. Reserved and copied output retained the test samples for 1 to
1,152 stereo frames with logging enabled and disabled. This checks memory
contents, not DAC output or subjective listening. Host mode tests passed
100 cycles including fallback and failure handling.

## Per-task state lookup

Recorded `audio-ranges` PRX
`56653f9b733246e102132be2452cbd5a3c6a3132dd4ac004946f66d16a084f25`.
Same settings and windows as baseline. Alternate control and table jobs.
The timings below include table clearing and publication. Command counts
refer to the number of ABI commands, not the time to generate them.

| Scene | Tasks original / table | Commands mean | Lookup µs | Lookup + publication µs | p99 incl publication µs | Sequence + snapshot / build + reverb µs |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Bolse | 303 / 304 | 624.27 / 623.82 | 159.48 / 120.40 | 198.22 / 155.81 | 326 / 241 | 327.64 / 513.90 |
| Aquas | 228 / 229 | 509.90 / 511.24 | 123.02 / 96.31 | 154.86 / 125.41 | 254 / 236 | 245.30 / 292.58 |

Keep the lookup. The inclusive bracket fell 21.4% on Bolse and 19.0% on
Aquas with similar command counts. The 607 and 457 output completions had
no empty returns, output errors, rejects or ME faults. Input overflow
remains universal. No input flush or output invalidation was removed.
This is a preparation saving, not a reduction in the sequence or reverb
work. The latter timings include preemption and a few µs of instrumentation
outside the sub-brackets.

## Combined campaign checkpoint

All changes are relative to the starting revision and local campaign
changes recorded above. Compiler psp-gcc 15.2.0, -O2 and -fwrapv.
The quiet campaign EBOOT at `build/psp/audio-optimisation` hashes to
`8d958f35d593e270c0632955d2b2200e9d5133774ea95f660799c2190736231f`.
Use kcall `3f35bdcea388a5d9a86b672282a35d5a66d8f4ef27fc36190bd07f2a126bab93`.
Its 3,498,804-byte PSAR carries the same 17 packages as the reference.
The build retains the existing four ordinary draw fallbacks due to stale
source evidence in fox_enmy.c and fox_option.c. No layout or renderer
edits were made for this work. The linked decoder contains 49 static
MADD instructions. Check with the following command.

```sh
psp-objdump -d --disassemble=aADPCMdecImpl build/experiments/native-bolse/manual/starfox64.psp.elf
```

For timings use `audio-selected`, diagnostic PRX
`8e289a604c63fd89039ddad59b07aa55f017c6f7f13264774674e5d8a33c8cd8`.
No rotating selector, no injected delay, same physical setup and windows.

The audio changes were subsequently recorded in `fe0bcb50`, fixtures in
`ab2776ce` and hooks in `3caa5b7e`. The binaries predate those commits.
Use the capture hashes for exact replay. The original Bolse trace survived
the interruption. The first Aquas launch had no binary or completion marker
in the capture or HostFS. The replacement under `audio-recovered/A` used
the identical PRX, PBP and helper. Its source-head file records the checkout
at replay.

**Bolse.** 607 output completions and 606 observed ME completions
(the boundaries cut different events), 570 unsampled. Mean / p95 / p99 /
maximum service 7.031 / 9.244 / 10.322 / 10.596 ms. Mean saving 1.170 ms
(14.3%). Mean ABI count 632.92. ME duty 42.61%, leaving 9.469 ms per block
on average. The longest service leaves 5.904 ms before producer costs.
Across 605 complete cycles the mean / minimum margin was 8.167 / 3.847 ms.
A 4 ms delay exceeds the single-block model three times, a 2 ms delay zero.
ME wait 7.190 ms, queue space wait 8.170 ms. No empty returns, output
errors, rejects or ME faults. Swaps/s 59.884 versus 59.892 originally.

## Aquas presentation attribution

Same 151 simulation ticks, GU Fast, Async, 333 MHz. See the reproduction
guide for the paired analysis. The earlier frame-pacing control at
`14918cead0d6ead50571d338ba267c453134d952` used the same three original
audio sources without the additional audio probes. It is a historical
comparison with different non-audio code.

| Capture | Swaps/s | Missed presentations | Fresh / replay frontend ms | Simulation ms |
| --- | ---: | ---: | ---: | ---: |
| controls | 56.605 | 25 | 13.324 / 12.538 | 9.374 |
| audio-base | 59.363 | 5 | 12.428 / 11.793 | 8.785 |
| audio-compare | 59.724 | 2 | 11.659 / 11.065 | 8.860 |
| audio-final | 56.714 | 24 | 13.650 / 12.997 | 9.466 |
| audio-ranges | 56.538 | 26 | 13.355 / 12.748 | 9.238 |
| audio-recovered | 59.042 | 7 | 12.572 / 11.943 | 9.182 |

**What changed.** The 2.6–2.8 swaps/s loss in intermediate builds did
not reproduce with the combined audio path. The remaining difference is
−0.321 swaps/s and two additional presentation misses in one window.
Fresh frontend p99 improved from 15.399 to 14.986 ms. Simulation mean
increased 397 µs. No simulation misses, failed submissions or skipped
renders. The evidence supports accepting audio without claiming an FPS
gain or exact presentation equivalence.

* **Probes.** Removing fresh frames overlapping an opcode sample in either
  trace leaves 135 matched ticks for the combined comparison. Mean extra
  frontend time is 140 µs versus 144 µs over all 151. For audio-final
  it remains 1,232 versus 1,222 µs. The periodic probes cannot explain
  the large change. Common instrumentation and its layout cost remain.
* **Workload.** Replay counts differ. Matching fresh ticks avoids weighting
  them differently. It cannot force identical particle, interpolation or
  voice work. Mean command count fell 516.57 to 507.41. In audio-compare
  the fresh frames nearest predictor-off and predictor-on publications
  averaged 11.731 and 11.643 ms (69 and 72 frames after exclusions).
  This association in one binary gives no indication of a large penalty.
* **Contention.** The combined fresh frames overlapped 51 µs less observed
  producer work and 561 µs less ME service on average. Even audio-final
  had only 4 µs more producer overlap and 235 µs less ME overlap.
  Final GE wait stayed near 52 µs. Shorter overlap cannot rule out bursts
  of bus contention or cache misses. No bus counters were captured.
* **Layout.** The pinned functions are checked at link time. ELF .data
  starts at 0xa16740, 0xa17b80, 0xa16800, 0xa16ac0 and 0xa168c0 for
  base, compare, final, ranges and combined respectively. The quiet
  reference and release use 0xa0f4c0 and 0xa0f780. Different addresses
  change cache placement. This is a plausible contributor, not proof.
  The older control shows similarly low throughput before these audio
  changes. An address-matched build pair with identical probes would be
  needed to isolate the residual. Keep the existing pins.

## Combined capacity and acceptance

**Aquas.** 458 completed blocks, 431 unsampled services. Mean / p95 /
p99 / maximum 5.280 / 7.202 / 8.154 / 8.564 ms. Mean saving 0.692 ms
(11.6%). Duty 32.00%, mean time outside service 11.220 ms, margin after
longest service 7.936 ms. Across 457 cycles the mean / minimum producer
margin was 10.313 / 6.870 ms. ME wait 5.431 ms, queue space wait 10.314 ms.
No empty returns, output errors, rejects or ME faults.

| Per 16.5 ms block | Aquas original → combined | Bolse original → combined |
| --- | ---: | ---: |
| Sum of timed Allegrex preparation and return phases µs | 776.0 → 676.2 | 1145.5 → 1033.6 |
| Mean ME time outside audio ms | 10.528 → 11.220 | 8.299 → 9.469 |
| Minimum modelled cycle margin ms | 5.352 → 6.870 | 1.656 → 3.847 |

These are separate windows. Use the rotating and alternating experiments
for attribution. The preparation estimate excludes waits and is elapsed
time, not a thread CPU counter. Mean ME time outside audio is an upper
bound before graphics publication, contention and driver costs. No safe
uninterrupted graphics budget is certified. Start with a **250 µs poll
interval** including handoff, half the tested synthetic delay. Reserve
audio priority and measure real traffic and transitions before expanding.
The 0.50 ms test used the predictor build and no competing graphics job.

**Release smoke.** Rechecked the package against the embedded PRX,
campaign payload, helper, compile flags and linked symbols. PSPLink
loaded the same PRX beside the quiet EBOOT and kcall. Both modules
appeared in modlist and the 12-second screenshot showed the intro
without overlays. This did not test a Memory Stick launch, suspend or
audible output. The [guide](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/audio-capacity/README.md)
lists commands and remaining checks. Reports and a local trace archive
are in `build/experiments/audio-optimisation` as combined.txt, paired.txt,
presentation.txt and evidence.tar.gz.

## Corrected forced entry and compact envelope validation

The forced jump can leave SFX and voice players faded even with channel
volume restored. Original ABI census gains were zero and the old output
peaks were tiny. Keep the combined measurements above as historical
performance references. They cannot establish full-mix correctness or
serve as matched controls here. See [VME](VME.md#live-envelope-decision)
and the [runner](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/vme-agu/README.md). Both corrected runs
used the same PRX 5193d112e2f15466, GU Fast Async 333 MHz. All three
sources reached synthesis with nonzero pitch and pan volume. Listening
confirmed effects and speech on Bolse.

| Scalar → timed VME | Aquas | Bolse |
| --- | ---: | ---: |
| Jobs | 458 → 429 | 607 → 568 |
| Mean commands | 529.07 → 507.06 | 631.43 → 637.60 |
| Mean service ms | 5.529 → 4.267 | 7.025 → 5.759 |
| p95 ms | 7.421 → 5.936 | 9.024 → 7.262 |
| p99 ms | 8.266 → 6.460 | 9.959 → 7.884 |
| Max ms | 8.456 → 6.812 | 10.280 → 8.314 |
| Mean outside service ms | 10.971 → 12.233 | 9.475 → 10.741 |
| Minimum modelled cycle margin ms by arm | 6.874 → 8.476 | 4.412 → 5.847 |
| Mean CPU synthesis + range + publish + invalidate + output cache µs | 748 → 711 | 1076 → 1083 |
| Swaps/s | 56.650 → 57.951 | 59.884 → 59.891 |
| p99 swap interval ms | 27.892 → 28.047 | 24.464 → 24.376 |
| Mean frontend ms | 13.171 → 13.011 | 6.366 → 6.430 |

Separate windows. The observed 22.8% and 18.0% reductions include
ME entry cache work, interpreter, snapshots and exit publication.
The differing voice populations and command counts limit attribution.
Timed rows exclude 29/38 shadow jobs and one Bolse entry scalar job.
CPU and graphics rows cover the entire windows. Including comparisons,
minimum margins were 6.095 and 3.274 ms. No new empty returns, rejects,
output errors or ME faults. Cumulative empty count already one at entry.
Input range overflow still uses the established fallback.

Longest timed exclusive group from first accumulator staging to neutral
configuration and completed copyback, including intervening scratch
commands, was 408631/600062 ticks (1.233/1.811 ms at 331.36 ticks/µs).
Shadow maxima 678829/939645 ticks (2.049/2.836 ms). Longest timed
individual program or transfer 1700/1724 ticks (5.13/5.20 µs).
The worker does not yield in a group or anywhere in the audio job.
These durations and average outside time do not certify a graphics slot.

As a sensitivity check, [matched.py](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/vme-agu/matched.py)
assigns each timed job the mean scalar cost at its exact command count.
380 Aquas jobs had matches, 5.167 → 4.170 ms (19.3%). 484 Bolse jobs
had matches, 7.004 → 5.686 ms (18.8%). Equal count still permits
different note, decoder and batch composition.

### Integrated acceptance

The final alternating interpreter gate is the stronger attribution test.
Both arms used PRX 7c802ae6b5b5c26a with corrected forced entry.
Modes, clocks, firmware and linked audio workloads match the corrected
comparison above. Checked jobs retain scalar replay after comparison.

| Scalar → compact | Aquas | Bolse |
| --- | ---: | ---: |
| Jobs | 214 → 214 | 286 → 283 |
| Mean commands | 502.79 → 505.50 | 633.01 → 632.82 |
| Mean service ms | 5.245 → 4.305 | 7.031 → 5.840 |
| p95 ms | 7.058 → 5.763 | 8.847 → 7.326 |
| p99 ms | 8.048 → 6.448 | 10.124 → 8.132 |
| Max ms | 8.579 → 7.030 | 10.232 → 8.433 |
| Minimum modelled cycle margin ms | 6.557 → 8.238 | 3.878 → 6.420 |
| Mean outside service ms | 11.255 → 12.195 | 9.469 → 10.660 |

Including 29/38 checked jobs, minimum margins were 5.510/2.758 ms.
458/607 outputs, no new starvation, rejects, reported ME errors or
drops. Mixed-window throughput 59.190/59.876 swaps/s. The firmware and
clock check is on Allegrex before submission and included in cycle
margins. No additional producer-side PCM packing. The earlier group
hold instrument was omitted here. The bounded worker still owns VME
exclusively and cannot service another client mid-job. Handover drains
the outstanding list. Keep the CPU mixer independent of ME state.

**Quiet package.** EBOOT SHA-256
`46bffcd7582871d9125904aa84d7559e1f2cd33dcd0d0475f0e214fb8e651a7f`
and kcall
`3f35bdcea388a5d9a86b672282a35d5a66d8f4ef27fc36190bd07f2a126bab93`
in build/psp/audio-compact. Verified all 17 entries, 3498804 PSAR
bytes, embedded PRX c28e653a8daf8e92, build flags and absence of
trial symbols. Two fresh PSPLink launches of that PRX beside the PBP
and helper, GU Fast with Sync and Async settings, both showed the
intro without overlays and both modules loaded. This checks HostFS
boot. Memory Stick launch and suspend/resume remain unverified.
The previous quiet pair and the separate scalar reference still pass
their original manifests. Raw capture archives, commands, disassembly
and summaries are under build/experiments/vme-agu and the
[reproduction guide](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/vme-agu/README.md).

## Worker retirement and ownership

The producer is serial. main calls Boot before platform Init, which
calls Boot again. Only a cold process clears the mailbox. Accept a
supported table (2 or 3) and release the worker once. Only the worker
publishes IDLE. No mixer access before RUN. The retirement error
survives later successful CPU jobs. No reset, retry or cached READY.
A late startup completion cannot reopen submission. Unsupported
bootstrap, missing helper or unconfirmed startup before any job can
use Allegrex because no task was granted. An unsupported VME profile
uses scalar ME when available. PPSSPP and Vita were not device tested.

AudioThread_CreateTask calls SetAsync before loads, buffer rotation,
pending PCM publication or applying the requested mode. Submit also
checks handover. A completed switch writes back or invalidates mixer
state at the owner boundary. Sync and CPU fallback never call the ME
diagnostic interpreter. The completion semaphore is a wakeup only.
The uncached exit word is worker-owned after bootstrap. A notification
cannot overwrite RUN, cancel a command or establish cache visibility.

| Observation | Action |
| --- | --- |
| Recoverable VME error | Disable issue permanently. The worker's aligned, private gather rows remain reserved even if DMA is outstanding. Replay only the uncommitted group into untouched accumulators on the same ME. |
| IDLE after synchronized writeback | Acquire written ranges. A failed result or retired worker silences the pending block. Preserve committed state and run subsequent jobs on Allegrex. |
| Controlled HALTED | Only before accepting work, at idle stop or in the after-writeback injection. Release a pending block only under this publication contract. |
| FAULT during RUN | The interpreter has stopped touching task data. Dirty cache lines, a partial mixer update or hardware transfers can remain. Pin the task, ranges, output reservation and mixer until restart. No silence write into that storage. |
| No completion | At 250 ms retire, send one interrupt, allow 10 ms. Subsequent scheduler attempts return without resynthesis or repeated interruption. Only a later clean publication resolves the hold. |

Neither sync nor a halt drains autonomous DMA. The worker does not
unwind its stack or recycle a failed transfer target. Never replay
the ABI list. The legacy smoke path also excludes handover during
unconfirmed execution. An exception while idle has no live job.
The race between the last idle check and RUN is conservative. If a
fault wins without a published task result, keep ownership pinned.
Loss of output is preferable to using indeterminate shared state.

The me-exit/B injection after writeback and before IDLE on job 100
(PRX 35884b92) produced Boot and Init −2, 2112 zero bytes, 507 CPU
jobs, 607 outputs and no further empty returns. This is a controlled
exit. No real stall or asynchronous fault was induced. Host fixtures
cover 100 mode cycles, stale progress, late completion, no helper,
clock wrap, direct and delayed unpublished faults, polling and semaphore
waits. SDK sleep/wake hooks and example resets do not publish or drain
SF64 state. Suspend during a job, process teardown with stuck hardware,
live clock changes and automatic recovery remain unqualified. Drain to
Off before deliberate power transitions. Restart after uncertain loss
of ME state. No new reset or wake protocol is assumed.

## Final service and capacity

[Reproduce](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/vme-agu/README.md#corrected-fir-staged-wet-sums-and-residual-capture)
with residual PRX 31f3236ec845dd84. Same executable, corrected music,
SFX and radio, GU Fast, Async T2 06060110, 333/166, one presentation
VI, simulation every three/two VIs. Windows A 3740–3891, B 600–900.
Rotate original compact, full staged and staged with unrolled updates.
The interpreter uses the accepted MADD predictor. Service runs from
worker entry through input acquisition, interpretation, validation,
output and mixer writeback and sync. Count calibrated at 331.364
ticks/µs. Exclude event export, CPU acquisition, shadow and sampled
jobs. Producer margin includes scheduling and handoff. Subtract the
publication interval less one contained output-space wait from 16500
µs, omitting incomplete pairs. This is a model, sensitive to phase.

| Scene and schedule | Clean jobs | Commands mean | Mean / p95 / p99 / max µs | Min margin µs | Max group µs |
| --- | ---: | ---: | --- | ---: | ---: |
| Aquas compact | 126 | 524.41 | 4439 / 5916 / 6447 / 6467 | 8646 | 1228 |
| Aquas staged full | 128 | 528.84 | 4273 / 5771 / 6259 / 6408 | 8803 | 1168 |
| Aquas staged patch | 124 | 536.26 | 4173 / 5723 / 5914 / 6020 | 9310 | 1116 |
| Bolse compact | 168 | 628.74 | 5715 / 7268 / 7909 / 8100 | 6853 | 1810 |
| Bolse staged full | 168 | 617.21 | 5411 / 6775 / 7620 / 7628 | 6736 | 1727 |
| Bolse staged patch | 166 | 628.78 | 5313 / 6520 / 7290 / 7337 | 7169 | 1649 |

Accept staged patch under the existing profile. Mean reductions
6.0%/7.0%. The final arm had slightly more commands on A. The
rotation samples different jobs, with no claim of identical streams.
Time outside mean audio service is 12327/11187 µs per block before
other contention. Maximum uninterrupted VME group ownership includes
intervening scratch commands through final channel publication.
The worker still monopolises the ME for the whole task.

457/606 services, 457/607 outputs. No dropped rows, failed jobs,
additional empty returns or queue depth below three. All-job minimum
margins with extra probes 6133/4052 µs. Full four-channel comparison
on periodic groups against scalar replay gave 32384/33792 compact,
30272/38720 staged full and 30976/38016 patched matching samples on
A/B. Checks compare actual gathered PCM at the mixer boundary.
They do not record the analogue output or compare every final DAC
block. The earlier compact campaign also has user-confirmed gameplay.

### Residual costs and break-even

Event 33 on separate sampled jobs. Entries in µs/job. Columns use
different notes and lengths. Opcode totals include call overhead.
Input/output include cache handling and surrounding worker work.
Interpreter remainder includes the cost of profiling. Neither is
an instruction-retirement count.

| Operation | A compact | A staged patch | B compact | B staged patch |
| --- | ---: | ---: | ---: | ---: |
| Resampling | 1351 | 1369 | 1486 | 1518 |
| ADPCM decode | 931 | 905 | 1624 | 1646 |
| Envelope | 1344 | 1025 | 1450 | 1090 |
| Buffer operations and interleave | 377 | 375 | 447 | 456 |
| Mixer and add mixer including reverb | 231 | 239 | 231 | 238 |
| Setup | 76 | 77 | 82 | 85 |
| Interpreter remainder | 118 | 122 | 133 | 141 |
| Input / output | 104 / 84 | 104 / 85 | 118 / 94 | 121 / 95 |
| Total | 4616 | 4302 | 5664 | 5388 |
| Within envelope, admission, snapshots, scatter and ramps | 546 | 552 | 592 | 604 |
| Programming | 365 | 91 | 401 | 99 |
| Trigger through acknowledgement | 205 | 141 | 226 | 157 |
| Guarded gather, neutral and publish | 180 | 182 | 178 | 177 |
| Of which DMA issue through acknowledgement | 51 | 52 | 50 | 50 |

Clean patched input/output 105/83 and 123/97. CPU acquisition 19/22
outside service. On the 14/19 profiled patched jobs about 4108/5182 µs
elapsed outside trigger and DMA intervals. The latter cover at most
193/207 µs, including issuing instructions, barriers and polling.
Stalls and useful instruction time cannot be separated from Count.
Sampled compact outside those intervals was 4360/5389 µs.

On separate jobs a local integer sphere test against six planes
followed each trigger. Checked the rolling mask against an independent
host implementation. Busy observed before and after 963/963 and
1461/1461 compact tests (83/94 µs of measured work per job), 514/514
and 984/984 staged full (53/64 µs), 748/748 and 903/904 patched
(55/58 µs). Only sum doubly witnessed work. This proves bounded
arithmetic in small fragments, not contiguous availability or renderer
throughput. Keep such work local and disposable. Decoding immutable
command metadata might also fit. Do not touch the live rings, mixer,
DMA targets or a second descriptor. GE traffic, large working sets,
instruction misses and publication can exhaust these intervals.

The measured cost of each eliminated operation is an optimistic
ceiling. Include staging, return, barriers and lost overlap in any bid.

* 744/1119 sampled FIR calls cost about 26 µs each. The fixed schedules
  address only a fraction. See the [FIR decision](VME.md#corrected-fir-decision).
* 746/1241 decodes cost about 17/25 µs each. Separate per-eight predictor
  timing measured 762 of 1015 and 1371 of 1764 µs, including inner
  stamps. Even perfect feedback offload would leave unpacking and
  state. The [split test](VME.md#streaming-review-and-two-pass-production-envelope)
  ruled out that high-lane reconstruction for exact feedback. Keep MADD
  for misses pending an inclusive win with a different decomposition.
* The remaining envelope prep includes the rollback copy. A direct
  producer would have to own transposed PCM, history and fallback
  together to remove it. Only about 91/99 µs of program time remains.
  Do not trade safety for speculative overlapped uploads.
* Buffer operations move or reformat data already in DMEM. An extra
  copy to and from scratch lacks a resident next consumer. Six mixer
  pairs per job allow about 40 µs per pair including reverb state,
  transfers and per-command saturation. Saves, channel ordering and
  subsequent consumers break residency. Reopen with a producer and
  consumer that can share a bank across that boundary.
* Dispatch, setup and cache costs cannot migrate independently.
  Shared range publication is still required. Revisit only with a
  change to task ownership or the command builder.

The quiet package in build/psp/audio-lifecycle has EBOOT SHA-256
01002f4ebf68098f580dcdb09f9d6db95b678c7a864430d05a1e78f1808a5b8c
and matching helper 3f35bdcea388a5d9a86b672282a35d5a66d8f4ef27fc36190bd07f2a126bab93.
17 campaign packages, 3498804 PSAR bytes, PRX 4545fb01bc65738d.
The HostFS launch showed both modules and advanced from the starfield
to the ship and radio without overlays. This qualifies boot only.
Keep the older compact and scalar pairs intact. This closed the lifecycle
investigation. The PCM results below motivate a separate
[resampling investigation](audio-resampling.md).

## Immutable sample input

The [startup cache](audio-assets.md) moves predictor work before the first
worker boot. A successful allocation belongs to the process. The CPU
decodes straight into the pool and writes back all rounded cache lines
before publishing the lookup count. The ME sees ordinary A_LOADBUFF
commands. Note selection, reverse lookup of temporary and persistent
sample copies and the manifest stay on Allegrex. Only audio data crosses
the boundary. Keep command publication, range overflow recovery, ME
invalidation, output commit and worker retirement intact.

The last decoded frame of a cached note is represented by a stable pointer.
When a different codebook needs that history, command order restores it
before A_ADPCM. A CPU store directly into synthesis state could race the
previous job. A loop restart supplies its own history. Zero-input starts
on a recycled note require special care because the original interpreter
does not overwrite predictor history until the first decoder command.

The extra 5,673,376-byte tier decoded in 426,540 µs in the fixed Bolse run.
Its clean service averaged 3.480 ms and its minimum modelled producer
margin was 10.177 ms. The raw control had more active effects, so use the
[fixed results and population checks](audio-assets.md#fixed-mode-hardware)
before attributing the difference. Saved worker time is an opportunity
for future scheduling. It does not grant another owner access to a busy
VME group. See the [reproduction guide](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/audio-assets/README.md)
for the isolated builds and manual checks.

The [hardened comparison](audio-assets.md#review-build-with-the-lookup-guard)
measured clean large-tier means of 3.022 and 3.544 ms in Aquas and Bolse.
That leaves 13.478 and 12.956 ms on average outside measured service
per 528-frame job. Bursts, publication, pending output and group ownership
prevent treating that average as guaranteed schedulable time.

The [paired lifecycle checks](audio-assets.md#switch-and-mission-transition-checks)
found three cumulative empty returns before timing and none added during
either measured window on both paths. Output completion with no successor
also counts during a drain. Individual lead-in events were not traced.
The corrected Meteo to Bolse fixture has a 33 ms deadline for 1,056 frames.
No worker retirement, fault or ownership changes were required.

## Scheduled scalar FIR

The shared [mixer](../src/psp/audio_mixer.c) now uses one scalar MIPS
loop on the ME and Allegrex. It needs no VFPU, DMA, new persistent state,
worker, clock change or VME access. Advance the unsigned Q16 position
relative to the restored source, hide multiply latency with independent
loads and integer operations, then store one saturated sample before
reading the next window. Per-product rounding is observable in subsequent
DMEM consumers. Restore and publish history using signed halfwords.

In [alternating PSP Go captures](audio-resampling.md#hardware-baseline)
matched service fell from 2.887 to 2.744 ms in Aquas and 3.460 to
3.293 ms in Bolse. Clean scheduled means were 2.818 and 3.383 ms.
Maximum clean envelope holds fell to 746 and 967 µs. The same worker
still owns live envelope accumulators across intervening FIR calls.
The 16.5 ms period minus mean service is not a reservation for other
tasks. See the [experiment guide](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/audio-resampling/README.md)
for the private ME and pre-boot Allegrex comparisons.
