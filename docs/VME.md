# Virtual Mobile Engine research

See [ME](ME.md) for the worker and scheduling contract. Distinguish reverse
engineering, implementation examples, historical hardware tests and new
measurements. The scalar shipping configuration here has PSP_VME and
PSP_AUDIO_VME both zero. The Stage 7 production claim in the local historical
notebook predates this configuration.

## Evidence map

* [Hardware research](https://github.com/mcidclan/psp-media-engine-cracking-the-unknown/tree/f921778663f0c72d929006bacba9f7d0390de49f/the-psp-virtual-mobile-engine)
  describes routing and bitstreams. The earlier mt-mf-vme.md records discovery.
* [Experiments](https://github.com/mcidclan/psp-virtual-mobile-engine-ext/tree/15884a0fd0c71dee14c0f3e87cce3c3db1f0673f)
  include batched matrix products, a second functional unit for clamping,
  context switching and FFT.
* SF64 `src/psp/audio_me.c` contains the smoke, validation and benchmark
  implementations. `src/psp/audio_mixer.c` defines the consumer semantics.
  The local `docs/codex/vme_audio.md` is a historical experiment log.

## Question for the task census

Count complete voices per output segment and measure the share of the entire
ME service spent in each candidate. Require setup, packing, state restoration,
completion and extraction in the same budget. Charge the ME for the time it
cannot service another job. Arithmetic throughput alone cannot answer this.

## Execution model and programming interface

**Reverse engineering.** Read `the-virtual-mobile-engine.md` and
`the-vme-bitstream-and-datapath.md` at the research revision above. The ME
controls a configurable signal datapath. The coarse context supplies routing
and operations. The fine register window at 0x440f8000 lets software update
parameters. Transfer control starts at 0x440ff000. The eight reported ring
buffers use 24-bit values in 32-bit slots, 2,048 words per mirrored ring.
Do not count aliases as extra memory. SF64 addresses BASE at 0x44000000 and
TOP at 0x44020000 with word offsets 0 and 0x8000. Distinguish a byte address,
ring word index, transfer count and instruction count. Align shared DMA
storage to separate 64-byte cache lines, publish before reads and invalidate
after device writes. This is an ownership convention, not a proven minimum
VME alignment.

**Library observation.** [Custom core](https://github.com/mcidclan/psp-media-engine-custom-core/tree/fe871e12754060f3b42fbca6b251bb8ee3ade453)
`vme-lib.h`, `vme-lib.c`, `vme-opcodes.h` and `me-core-mapper.h` are a more
precise contract for those examples than treating the ME's vendor-specific
move instructions as an instruction stream. Program address generators,
functional units, factors, interconnects and iteration counts. Start sets
flow and synchronises. Finish triggers and waits for VME completion.
ProcessAsync triggers separately from FinishAsync. Context loading and buffer
DMA have distinct transfer waits. MemTo16 programs count minus one and
supports deferring that wait. Keep source and context alive until completion.
An outstanding operation permits an experiment with independent scalar work.
There is no demonstrated independent general-purpose thread, automatic
preemption, per-client register isolation or guarantee of free bandwidth.

The FU table includes pass-through 0x00004000, front/back addition with
shift 0x00010000 and immediate addition with shift 0x00024000. Treat an
encoding together with its source routing, shift and output stage. The
research table marks unknowns. Run signed extrema before relying on sign
extension or saturation. The extension's `32bits-precision-output` splits a
saturated result into two halves. It does not establish a general wrapping
32-bit accumulator. `mat3x3-mul-batch-q8` holds a matrix across a vector
batch. Its fixed range and pack cost matter for world coordinates.
`texture-processing` is a better lead for regular packed inputs.
The extension README distinguishes Slim and Phat coverage. MIST's H.264
example uses a separate codec path and is not evidence of VME codec speed.

## Historical physical PSP results

The integrated checkpoint is `bc868f4cc7a40291911501440d207913a11ce74a`.
The Stage 7D, 8A and 9B logs in the local notebook do not uniquely identify
the intermediate source commits, model or clocks. Keep their Count ticks in
their own comparisons. Do not convert them with a later run's calibration.
For a source audit inspect `psp_audio_me_vme_env_transfer_lifetime`,
`psp_audio_me_vme_adpcm_width_audit` and the resident tail in
`src/psp/audio_me.c`. The current `PSP_VME=1` build enables validation and
benchmarks together. It does not recreate each historical probe setting.

| Domain and criterion | Historical evidence | Decision |
| --- | --- | --- |
| Batched envelopes with resident accumulators and matching PCM | 32 transactions, first batch 17 voices, 49,245 capture + 216,830 VME + 5,403 amortised restore versus 310,936 scalar ticks. Cheap restoration every two, full wipe every eight. | 12.7% local saving. The 128 trial stopped on transaction 82. Transfer probes passed through first post-wipe dry execution. Root cause unresolved. Keep bounded research only. |
| Direct ADPCM predictor, including feedback | 16 vectors across four batches, 12 mismatches including opposite clipping signs. Ten small term counts passed. Explicit saturation still failed 12. | The wide sum 8,782,540,802 requires low word 192,606,210. Observed shifted output −1,048,102. Neither an eight-term limit nor simple 24–40 bit wrap explains this. No tolerance for that state error. |
| Scalar decode into fused resident resample and envelope | 256 real handoffs averaging 161 samples, synthetic 17 × 176 tail with four calls. State, accumulators and PCM matched. Per voice 13,198 decode + 1,464 handoff + 59,688 tail versus 13,198 + 30,768 scalar. | Composite estimate +69.1%. No live speed claim. Even free handoff leaves the tail slower. |

**Break-even calculation.** The 17-voice resident transaction cost 1,014,701
ticks. To beat that scalar tail including handoff requires less than
17 × (30,768 − 1,464) = 498,168 ticks. Erasing all 50,151 reset ticks
still misses by 466,382. Source preparation, coefficient preparation and
resample staging alone cost 166,569 + 300,302 + 172,863 = 639,734.
Even infinite reuse of setup cannot rescue that per-voice layout. A new
candidate must change the producer or access pattern. Test a shared phase
schedule and resident coefficient banks only for a measured population of
compatible pitches. Preserve tap-wise rounding, phase carry and history.
Never cross a DMEM overwrite, reverb read, save or accumulator dependency
just to reach a voice count. For a true crossover sweep vary compatible
voices and lengths with a single bounded context owner, count full restores
and compare to the current scalar code. The old 16-voice admission rule is
not a measured universal crossover.

## Native workload check

In the [baseline](ME.md#psplink-baseline-checkpoint) sampled interpreter,
Aquas had 26 of 402 save-delimited segments with at least 16 envelopes,
maximum 17. Bolse had 35 of 568, maximum 23. Both averaged 176 samples per
envelope. These are counts of envelopes within a segment, an upper bound
on compatible groups before checking destinations, flags and intervening
dependencies. A large number of voices per task is not one fusible batch.

## Transfer, scheduling and crossover evidence

**Earlier SF64 console logs, same provenance limits as above.** Values
are Count ticks in each original test. Preserve these as separate trials.

* Stage 3 A_MIXER measured 3,186 calls of 384 samples (28,501 VME /
  7,638 scalar) and 912 of 192 (14,279 / 3,699). Staging, protecting the
  high partial and scalar reconstruction overwhelmed the split multiply.
  There was no crossover at either observed size.
* Stage 5 compared four 2,048-sample batches. All 8,192 outputs matched.
  Staging 131,600, update 481, run 8,282, readback 32,161 and reset
  24,912 gave a reported 197,438 versus 188,331 scalar. Already losing
  at full lane length, this layout needs a different transfer model.
  Four main-RAM DMAs raised staging to 248,108. The Stage 6 transfer
  sweep (four repeats) found main/local input 3,080/1,218 for 192 words
  and 32,087/11,255 for 2,048. Output at 192 was 511/513. Optimise the
  input direction first. Include any extra copy to local RAM.
* Stage 6's optimistic 192-sample envelope model was 9,946 fixed +
  3,860 per voice versus 13,182 scalar per voice. It crosses at two
  voices **before** ramp production, capture and dependent routing.
  The actual single-voice boundary cost 18,053. Stage 7's real 16-voice
  batch with wipes cost 312,145 versus 286,918. A later 17-voice
  persistent version measured 287,601 versus 297,994 before widening.
  These change lifetime and implementation as well as size. They do
  not bracket a universal crossover between 16 and 17.
* Stage 7C asynchronous RAM context switching increased the dependent
  dry/wet context bucket from about 73,286 to 89,742. Local PCM staging
  over two transactions cut 176,258 to 55,958. Expanded ramp DMA raised
  203,545 to 319,425. Generating one wrapping gain per eight samples and
  storing expanded lanes directly cut that bucket to 109,196. These
  differences depend on width, producer locality and dependency order.
  They do not imply that async issue is intrinsically slow.

**Screening estimate for a new topology.** In the new baseline, an
envelope call at 176 samples cost about 46.3 µs. At 331.36 ticks/µs,
17 such calls cost about 261,000 ticks. This is close to or below the
historical 271,478 including restoration. Different machines, grouping
and probes preclude a direct performance verdict. Rerun a complete
capture-to-save comparison before treating a historical win as capacity.
First test whether one AGU can repeat each of 22 gains eight times and
then step to the next value with correct unsigned wrap. If supported,
three 176-word streams become three 22-word streams. Verify the last
group, prologue, output lag and lane wrap before fusing any work. A
failure here concerns ramp topology, not regular texture processing.

**Reverse engineering follow-up.** In the extension's
`32bits-precision-output/main.cpp:setupMAC32`, PE0 masks the low half
through a secondary FU, PE1 uses a shifted saturated result and a separate
write delay, and PE2 combines staged values. Try the historical wide
predictor vectors against the two halves before considering this route.
The upper-half saturation means modulo behaviour cannot be assumed.
Record per-generation encodings and full signed inputs. Recheck mux fields
against research correction `a062fdbc84e92f20f065e34c456361877c2c1d9c`.
No VME code was enabled in the new campaign runs.

## Next experiment in priority order

1. **Envelope gain addresses.** This remains the largest measured mixer
   operation after the decoder change. First prove an address sequence
   with sentinel values 0 through 21, each read exactly eight times, for
   176 outputs. Use a single bounded transaction, guarded output and a
   scalar reference. Check the first and last group, lag, wrap, alternating
   sign and gain overflow. Preserve the accumulator between voices. Stop on
   an unexpected transfer or completion. Do not retry the hanging long run.
2. **Only after the sequence works**, measure one complete save segment
   with unchanged dry and wet dependencies. Sweep 1, 2, 4, 8, 16, 17 and
   the actual maximum compatible voices. Count capture, RAM publication,
   descriptor writes, pipeline fill, stalls, extraction and restoration.
   Compare to the updated scalar code in one binary. Treat a faster kernel
   as tentative until task latency and queue health also improve. If the
   AGU cannot repeat gains cheaply, price scalar ramp generation directly
   into local staging against the same baseline.
3. **Independent opportunity.** Individually rounded resampling costs about
   1.55 ms per Bolse job. Profile coefficient reuse and phase distributions
   before another fused tail. A fixed phase schedule must pay for its own
   classification and preserve carry across tasks.

**Implementation reference, not a hardware specification.** In mcidclan's
custom core revision linked above, `vme-lib.h` indexes four primary and
four secondary FU descriptors at words 0–3 and 4–7, operand pairs at
8–15 and 16–23. The helper shifts cycle count and AGU step by 16 in their
respective words, FU code by 12 and saturation by 7. The reverse engineering
notes report Q23 data and suggest a 64-bit rotating internal accumulator
from shift probes. This does not establish when the datapath truncates.
Use the library mux constants for that revision. The descriptor notes
and header disagree on some selector bits. Preserve the raw context,
firmware, model, clock and observed vectors with each future result.
