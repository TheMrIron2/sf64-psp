# Virtual Mobile Engine research

See [ME](ME.md) for the worker and scheduling contract. Distinguish reverse
engineering, implementation examples, historical hardware tests and new
measurements. PSP_VME and PSP_AUDIO_VME both remain zero in ordinary builds.
These flags select historical probes. The [compact envelope path](#production-implementation-and-limits)
runs independently on supported ME cores with the required mappings.
The Stage 7 production claim in the local historical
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

Historical plan. See [production implementation](#production-implementation-and-limits) for the outcome.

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

## Address generator checkpoint on audio-optimisation

Base `37c1db04`. Keep the [quiet pair](ME.md#combined-campaign-checkpoint)
unchanged. The standalone [probe](https://github.com/TheMrIron2/sf64-psp/tree/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/vme-agu) uses the installed
PSPDEV core. Its vme-lib.h advertises 0xBe7a0005 like the pinned custom
core above but lacks agu_mode. Record hashes with the PRX. The pinned
extension's FFT lowerLegGenerator uses mode 2, step one, inner step one,
period minus one and FORMAT_0 bit 17 to reuse a short twiddle table.
The batched 3x3 matrix example uses mode 4 and bit 17 with a different
inner pair. Neither demonstrates eight consecutive reads per gain. Test
zero normal step with a nonzero inner step and compare against a linear
control. Use an ordinary cycle 6 writer with independent count.

**Completion protocol.** On the connected T2 image PSPLink disassembly at
0x883209b4 and 0x883209d0 passes 0x200 and 0x800 to 0x88321168. After a
halt, 0x883211e8 loops while status AND mask is **nonzero**. 0x88321210
writes 0x80 OR (mask >> 8) to 0x440ff000. The trigger at 0x88320cd8 stores
0x18 to 0x440ff008. These are busy masks when polling. Waiting for set
as a completion indication would reverse the test. Use a finite poll and
separate Allegrex deadline. Direct ring stores avoid transfer commands
during address discovery.

**Initial physical run** `0d309608`, T2, devkit 0x06060110, 333/166 MHz,
PRX `2fd7c4b89aebc503`. PE0 multiply by one (words 0=00204000, 9=1),
28–30=4440/4444/4440, 45–46=84060100/000100af. Zero elsewhere except
TOP0. 33–34=84000020/000100af copied 0..175 to BASE0[256..431] intact
with no prologue words. 0x810 → 0x10. With 33–37=82000020/000000af/
00010007/0/00020000 the isolated zero-step mode 2 stayed at 0x810
through 8192 polls. Stopped without readback or another trigger. PSPLink
reset disconnected USB and reattachment showed a clean module list.
Do not rerun this isolated configuration. Count was not initialised in
this build, so discard timings. A lone mode 2 reader differs from the
FFT topology which also has a normal advancing mode 4 reader.

Session `02f64c51`, PRX `7da119bcd08c3adf` initialises Count and Compare
before each request. Linear control passed (836 configure, 513 execute).
Mode 4 with step one and 35=00010007, 37=00020000 produced a linear
sequence (761 / 430). Changing only step to zero left 0x810 asserted
at 196642 ticks. Stopped, reset and reattached. Exclude zero COUNT steps
from further probes. This implicates zero stride independently of mode.

Session `01b91a46`, PRX `3f28e642bb00f46b`, unit COUNT step only.
Adding a BASE0 mode 4 reader (29=4440, 39=84000000, 40=000100af)
and TOP mode 2, 35=00010007, 37=00020000 reproduced the FFT pattern
0..7 repeated 22 times. Changing 35 to 00080000 held zero for all 176.
Mode 4 alone, COUNT low 21, 35=00080000 gave 0..21 then held 21.
35=00010007 gave four 0..21 passes then held 21 (88 is lcm(22,8)).
Mode 4, COUNT low 175, 35=00010007, 37=00210000 held zero. Mode 2
with BASE reader and 35=00080007 did not complete (0x810 at 196642).
Halted, reset, confirmed clean reconnect. Avoid strides that cannot visit
the terminal count. Keep both active steps at one for further tests.

Session `02199202`, PRX `9be196813c8f58fb`, both steps one. Mode 4 with
22 outer, 8 inner, FORMAT_0 10000 and 30000 both held the final value
after a single linear pass. Mode 2 with 8 outer, 22 inner, FORMAT_0
0/10000/20000/30000 gave linear 0..7 then hold / constant zero /
cycling 0..21 then hold / constant zero. 200000 alone failed to finish
(0x810 at 196642), stopped and reset. Retire this format sweep.

**Alternative** Keep the observed cycle of 22 and transpose the sample
index. Sample 8g+k belongs at ring index 22k+g. A complete block in
this order reads 22 compact gains eight times. The independent DMAC
group fields in pinned vme-lib.h and mat3x3-mul-batch-q8 suggest a
way to do the permutation on the input and output transfers. First
verify each direction independently with guards. Keep accumulators in
that order across voices so only PCM crosses per voice.

### Compact address proof

**Physical result** `05622371`, T2 devkit 0x06060110, 333/166 MHz,
PRX `81d274581e4731e1`. Words 0=00204000, 9=1, 28–30=4440 each,
33=82000020, 34=000100af, 35=00010015, 37=00020000, 39=84000000,
40=000100af, 45=84060100, 46=000100af. Zero all other words 0..105.
TOP0[32..53] carries 22 gains. The writer emits 0..21 eight times at
BASE0[256..431]. No software expansion. **The read AGU cycles, the
transfer AGU transposes.** For n=176, use 0x440ff010=uncached local
address, +14=00af0000, +18=00000100, +20=4 (2 for halfwords),
+24=7, +28=00010016, offsets relative to 0x440ff000. Control 50/52
scattered words/halfwords 1..176 correctly, 58 gathered 32-bit outputs.
Poll 200 clear, acknowledge 82. Request 03 gave 0 eight times through
21 eight times. 05–07 matched alternating 32767−floor(j/2) and
−32768+floor(j/2), (65530+17321j) mod 65536 and (3−12001j) mod 65536.
The ME wraps before publication. No claim of VME 16-bit wrapping.
This reduces **gain writes** from 528 to 66. Input transfer cost matters.

Warm Count ticks for requests 05–07 were 760 programming all 106 words,
426 trigger through poll and ack, 767 gather including invalidate after
DMA (excludes prior clean). Producer 563/431/431 for one stream. Single
input scatter 2512/2252 for words/halfwords excluding publication.
08 with source 2037 and destination 1872 produced the expected initial
runs but reported 528 guard errors. Stopped, archived and reset. Do not
use that placement. Keep an unused margin at both ends.

### Dependency census and envelope checkpoint

Diagnostic `846d062e74f8a34f` on `26443345` (only AGENTS changed since
the initial checkout), GU Fast Async, 333 MHz, event 39 on every 17th job,
no dropped rows. Aquas 27 lists, 1383 envelopes, Bolse 36 lists, 2200.
All 176 samples, 0x450 → 99b1c9e1. Flag 2 on 261 and 769 respectively,
remaining flags zero. Conservative scratch-only classifier stops at saves,
reverb and any unrecognised reach. Maximum compatible sample groups 18
and 24, including with flag 2 excluded. Prefix the longest captured group
for the timing sweep. Compare the real scalar function with generated
nonzero dry and wet ramps, both wrap directions, clipping and seeded PCM.
Do not infer audible correctness from the fixture alone. Bolse returned
zero left and right initial gain on every sampled setup. Earlier audio-base
event 35 maxima were 47/63 in Aquas/Bolse.

**First envelope run** `0235d229`, PRX `59d2464d9412847b`. Three direct
106-word configurations per voice, dry multiply and add with BASE reuse,
wet multiply, wet add. Resident four-channel accumulation in transposed
order, four local gathered outputs, zero descriptor restore without a
wipe. 1/2/4/8/16/17/24 × 176 passed. At eight voices (request 05)
64400 vs 124629 scalar ticks. Local copy + scatter DMA instead of direct
ME scatter cost 75732 (09), PCM alone 22604 vs 11040. Request 10 wrote
the next voice gains to TOP1..3 during the wet add, which has no active
TOP reader specified. 61856 ticks but **345 mismatches**, first dry L
index 8, 32374 expected vs 32767. All triggers reported busy then idle,
guards intact. Halted, reset. Reject concurrent ring mutation. Test only
local scratch generation against an identical sequential producer next.

**Envelope sweep** session `0204303d`, PRX `da8474faa38c9a0b`. Requests
09–32. Each cell gives scalar / inclusive VME Count ticks in one
warm comparison with no mismatches. Seed = length + voices except
176 uses 201 + voices. Flag 2 on 160 and 192. Only 176 appeared in
the measured lists. The classifier sees prefixes of the 24-voice
Bolse group with modified length and flag. Common PCM fixture injection
and setup excluded. ME scatter immediately snapshots the current PCM.
Includes classification, context construction, four accumulator loads,
gain production, three full register programs and synchronous passes
per voice, four guarded gathers and copyback, neutral register restore.
Single owner, already enabled. No other client's context or saved ring
contents. This is a local crossover, pending live task measurements.

| Voices | 160 | 176 | 192 |
| ---: | ---: | ---: | ---: |
| 1 | 14327 / 20118 | 15636 / 21760 | 17146 / 22828 |
| 2 | 28467 / 25919 | 31306 / 27910 | 34198 / 29164 |
| 4 | 56992 / 37850 | 62537 / 40343 | 68450 / 42081 |
| 8 | 113944 / 60818 | 125036 / 64381 | 136694 / 67125 |
| 16 | 227863 / 106792 | 250030 / 112575 | 273195 / 117219 |
| 17 | 241734 / 112576 | 265789 / 118611 | 290213 / 123577 |
| 18 | 256010 / 118394 | 281415 / 124727 | 307171 / 129971 |
| 24 | 341878 / 153989 | 375155 / 162211 | 409849 / 168993 |

The first eight requests include a matched scalar overlap test. Eight
voices × 176, seed 8. Generate next gains in **ME-local** memory, then
publish after completion. Sequential 67261 and 67085 vs overlapped
64637 and 64649 ticks, matching outputs. In request 04 the seven
overlapped preparations took 2324 ticks inside the 3326 tick wet-add
bucket vs 3424 for all eight adds in 03 without that work. Busy was
observed at issue. Direct nonoverlapped production (08) took 64377
overall. A useful overlap exists, but the extra representation consumed
the benefit. Never assume availability of a future voice early.

Both fixture captures show **all** initial dry gains and rates zero.
A timed diagnostic should count actual nonzero setups, verify observed
PCM and compare all four channels before using this as an acceptance
test. Keep trials isolated with a fresh owner and capped service count.

**Live gate** `9566b7ae3919388d`, `agu-shadow/B`. The diagnostic calls
Audio_SetVolume for music, SFX and voice at 99 on forced level entry,
matching the default save settings. 199 of 286 admitted voices now had
nonzero initial dry gain or rate. Five jobs, 30 groups, all four resident
channels matched scalar, 607 completions, no in-window starvation (one
already recorded before entry). The next trial alternates normal jobs
with real VME output and retains periodic scalar comparisons. Its replay
buffer snapshots PCM and parameters in ME RAM in case of failure.
A fault disables subsequent issues. Compare within this binary.

**Alternating trial** `agu-paired/B`, same binary. Of 607 completions,
286 scalar and 283 timed averaged 634.09 and 633.30 commands. Service
mean / p95 / p99 / maximum in µs was 7046 / 8569 / 9966 / 10539 and
5733 / 6899 / 7858 / 8375 respectively. 1701 timed groups, 17252 voices,
10783 with nonzero dry settings, longest individual program or gather
1729 ticks. All 228 shadow groups (2309 voices) passed. Empty count
unchanged at one. **Listening check failed** for SFX and voice despite
audible music. Treat the 18.6% service reduction as provisional.
The forced jump calls Game_SetGameState and Audio_FadeOutAll after
Audio_SetVolume. Only music restores the player fade through that API.
For the next diagnostic, restore both other player levels at frame 240
and count synthesis notes with nonzero pitch and pan gain by player.
Keep commands, game and saved volume settings in the campaign untouched.

`agu-paired/A` had 214 scalar jobs at 5358 / 7633 / 8117 / 8523 µs
vs 214 timed at 4331 / 5995 / 6399 / 6727 µs. Mean commands 512.95
and 515.15. 1272 groups, 10815 voices, 8369 active settings, longest
program or transfer 1534 ticks. 29 shadow jobs passed (173 groups,
1485 voices). Empty count stayed one. No lost events in either capture.
The first prototype starts at two voices. Applying that threshold to
the initial ABI census admits 1368/1383 Aquas and 2200/2200 Bolse
envelopes. 53 Aquas groups had just two voices. No sampled flags outside
the tested set. The largest observed runs are samples, not engine limits.

Raw [measurement rows](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/vme-agu/measurements.txt) include
each distinct context and timing components. Word indices are decimal,
values hexadecimal, omitted words zero. See the [reproduction guide](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/vme-agu/README.md)
for the ABI. Program durations include 106 writes. A zero register image
does not restore arbitrary live VME state.

### Live envelope decision

Diagnostic `5193d112e2f15466` restores the SFX and voice player volumes
once after entry. Bolse `agu-levels/B` now has nonzero pitch and at least
one nonzero pan volume in 11430/11505 linked SFX and 697/702 linked voice
note updates. Applied fade was 1 for both throughout. These counts use
the current parent layer and exclude detached notes. They measure
synthesis inputs, not speaker output. 34806/34880 timed envelopes had
active dry gain or rate. 3418 timed groups. 228 additional groups
matched on all four channels. No guard or completion fault.
568 VME jobs at 5759 / 7262 / 7884 / 8314 µs. A scalar job already
in flight at capture entry is excluded here.

**Decision** Keep the compact domain as a research candidate. The
crossover and inclusive service justify further validation. No change
to the production default. Exact comparisons in these fixtures protect
per-voice clipping and persistent reverb, where errors can propagate.
The normal interpreter still owns setup, decoder and resampler state.
Envelope ramps are local to the command. Only the four channel ranges
are deferred. Copy current PCM and parameters for replay on timed jobs
and publish the four results only after every gather passes. Retain the
buffer for the worker lifetime on a fault. A reset is required before
another trial. Recovery under a real stalled live transfer has not
been validated. No guarantee for another VME client, clock transition,
suspend, or runs longer than the bounded fixture. Keep resampling
separate and first test for reusable schedules in the sampled lists.

### VME2 tooling audit

Isolated [VME2 Next Level](https://github.com/Th6uD1nk/vme2-next-level/tree/579784015203a16e72c3acc80192b1054e71ec67)
at 579784015203a16e72c3acc80192b1054e71ec67 with mcidclan's
[custom core](https://github.com/mcidclan/psp-media-engine-custom-core/tree/0197c99ea581d728188af30ccfd9bb5f7afe6280)
0197c99ea581d728188af30ccfd9bb5f7afe6280. Same library version token
as the installed core, different headers. The installed SDK lacks
vme-fu-opcodes.h. No installation or library swap.

[Direct three-pass sketch](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/vme-agu/compare.vmeg.c) for
flag zero, with independent volatile increments to locate the three
[async slots](https://github.com/Th6uD1nk/vme2-next-level/blob/579784015203a16e72c3acc80192b1054e71ec67/doc/vmeg/blocks.md#1133-the-async-blocks-of-a-call).
Agu(2) count 175 inner0 count 21 step 1 repeat true emits the ring token.
Explicit 9/11/20 dry delays, 6 wet product, 9 wet sum. The compiler
warns about the unbound TOP0 mux in the two disposable wet-sum lanes.
It shares address generators and chooses different interconnect words
(61106110/0/22002200 for dry vs three 3210), so this is not a verified
descriptor replacement. Do not execute the audit ELF.

Linked PSP audit entry 088043e8 enables clocks once. Each clear emits
flow 2,8,3 then sync. Start selects 3 again, then direct register writes.
First trigger at 08804440, ME store at 0880445c, indirect wait at
08804464 via table slot 26. The sequence repeats, then clocks are
disabled. No implicit PCM or context DMA here. No deadline or status
return from that wait. Dropping clear risks stale writers on the wet
pass. Memory mode can build once but reloads contexts through the
transfer path. Extended splits two passes into 1024-word halves with
staging bridges. Pipeline chooses passes and intermediate placement.
Neither guarantees our resident ranges. Keep the handwritten bounded
runner and full descriptor images. Cache the three templates per ME
worker and patch the inversion mux between voices if testing reuse.
Differential writes would also need to clear unused readers and writers.

Async slots execute on the issuing ME. Local bookkeeping, a replay
snapshot from immutable PCM or independent coefficient calculations
are candidates. The next decode can overwrite PCM or consume history.
Do not advance the interpreter speculatively or touch rings in flight.
The measured local gain overlap already paid for an extra representation.
Prefer VMEG for new isolated graph prototypes with routing inspection.
Use vmee single stepping and vmeh buffer dumps as differential checks
before guarded PSP timings. The host lacks 32-bit startup objects for
g++ -m32. No emulator or automated hardware parity claim. Retain the
pinned SDK and bounded waits for this domain.

**Qualification checkpoint.** Recovered both agu-levels captures and
archived the complete control PRX, build inputs and raw evidence in
build/experiments/vme-agu/compact-reference.tar.gz before changes.
Listening confirmed both effects and radio dialogue on Bolse. Extend
shadow comparisons through the Aquas lead-in, with a 16000-job prefix
cap and the normal bounded capture. Count completed checks including
pre-window work. Disable further issue on the first failure.

**Corrected comparison** See [ME service and ownership](ME.md#corrected-forced-entry-and-compact-envelope-validation).
Next test the mode handoff with the ME idle during clock changes, then
inject a failure after successful gathers and before the first
accumulator write. Check replay against all four gathered channels,
then require scalar only to the end of the fixture. No deliberate
hardware hang or cancellation of a pending transfer.

### Deferred FIR opportunities

The initial sampled lists (muted forced entry) contain 1383 Aquas and
2200 Bolse resamples of 176 samples. 194/505 distinct pitches, 768/964
incoming phases and 1020/1446 distinct full coefficient schedules.
Only 11/147 repeat the previous schedule within a save region. Retaining
every schedule until save gives an optimistic 73/374 repeat uses, also
matching relative input positions. All 64 rows were used. Common Bolse
pairs are 0x8000 phase 0 (398 calls, row 0) and 0x4000 phase 0 (160,
alternating rows 0 and 32). Aquas has 151 calls at 0x5800 phase 0,
period 16. Confirm populations with corrected audio before development.
Test a constant bank and contiguous delayed reads first. Row zero
still has four taps. Keep per-product rounding, carry and history.
Every sampled resample was followed by the two setups and envelope,
but direct reuse would require a compatible transposed output and free
ring capacity. No fused kernel or resampler change.

**Extended shadow** agu-long/A, ba35f6203468a4e3. Through forced level
loading and the end of the Aquas window, 11812 checked jobs, 69750
committed comparison groups and 548492 voices. Four channels compared
on each group. Zero differences or hardware faults. Maximum shadow
hold 956237 ticks (2.886 ms). Window 458 jobs and outputs, no dropped
rows or new starvation, minimum margin 5.323 ms including comparison.
The longer check kept scalar output authoritative.

**Rollback and transitions** agu-stress/B d23907d687a0d68e.
939 shadow jobs, 5642 groups, 56996 voices, longest checked ownership
1005888 ticks (about 3.04 ms). All five handover stages observed.
Synthetic failure at capture index 250, replay matched all channels,
356 subsequent scalar jobs, 607 outputs, no new starvation. This
exercises the late precommit branch with completed DMA. Exclude live
clock changes during issue. Never replay a complete job after the ME
itself faults during interpretation since preceding groups, history
and saves may already have been committed.

**Historical integration gate.** Test the normal interpreter with optional ME
envelope storage, prebuilt per-worker descriptors and replay in the
worker. Restrict issue to the measured T2 core, devkit 06060110 and
333/166 clocks. Capture counts and compare periodic scalar replays
against gathered output. Keep the existing package separately and
require a fresh linked campaign boot before accepting this path.

### Production implementation and limits

This section records the compact reference at 9f7b2228. See the [two-pass update](#accepted-envelope-changes) for the current schedule.

The ordinary ME worker now uses [audio_envelope.h](../src/psp/audio_envelope.h).
It retains the existing scalar ABI and supplies optional per-worker
storage to the interpreter. Off, Sync, isolated mixer state, unavailable
ME, incomplete core mappings and incompatible commands do not issue
VME work. The old PSP_VME flag still selects historical diagnostics.
It is zero in the quiet package. It no longer describes use of the
compact path. The production worker now initialises on its first job
with either supported core image if the clock enable, copy and cache
functions are mapped. There is no firmware version or clock filter.
See the [222 MHz hardware checks](memory-architecture.md) for coverage.
Switch clocks only at a completed handover. No competing client may
use these rings.

The production scan uses ABI names and admits two through 24 compatible
176-sample voices at a time. Split longer runs at that cap. Only
0x450 PCM, destinations 99/b1/c9/e1 and low flags 0 or 2. Intervening
scratch traffic must be entirely below 0x990. Flush before saves,
reverb, unknown operations, other lengths and flags. Do not elide
per-voice clamps. Scatter into ring slots k*22+g and stream three
22-word gains. Keep dry products at 256 in BASE0/1, wet products at
512 and accumulators at 256 and 768 in BASE2/3. Reuse the three
descriptor templates across jobs, patch dry inversion on each voice
and program all 106 words per pass. The compact path has no context
DMA, wipe schedule, early publication or concurrent ring mutation.

Use bounded 8192-poll waits on the worker, independent of Count setup.
Retain the existing outer deadline. On a recoverable failure abandon
VME for the worker lifetime, reserve all DMA targets, replay only
the open group into untouched accumulators and continue scalar.
Host injection covers faults and guard damage on all four gathers.
An actual ME halt is different. Report the failed task and disable
the worker without resubmitting its command list. A lost block or
discontinuity remains possible. No real stalled DMA was induced in
the game. The long validation covers one forced level entry. It does
not establish suspend safety, hot clock changes or every campaign
transition. No emulator or Vita performance claim.

The integrated alternating Bolse gate (7c802ae6b5b5c26a) timed
286 scalar and 283 compact jobs, mean commands 633.01/632.82.
Service mean / p95 / p99 / maximum in µs was 7031/8847/10124/10232
vs 5840/7326/8132/8433. Minimum modelled margins 3878 vs 6420 µs.
1704 timed groups and 17230 voices. Each of 228 periodic groups
compared the shipping scalar replay to all four gathered channels.
No errors, 607 outputs. Those 38 extra-cost jobs reduced the
whole-window minimum to 2758 µs.

Integrated Aquas 214 scalar and 214 timed jobs. 1261 groups, 10565
voices, 10507 active. 172 periodic groups matched. See the [final
service table](ME.md#integrated-acceptance). The two-voice rule is
accepted as part of this workload policy. Its standalone crossover
excludes emergency snapshots and is not proof every individual pair
wins. No live threshold sweep was inferred from these windows.

## Streaming review and two-pass production envelope

This supersedes the reference descriptor count above. Credit to mcidclan
for the ME runtime, datapath research, synchronization examples and tools.
The [extension source](https://github.com/mcidclan/psp-virtual-mobile-engine-ext/tree/15884a0fd0c71dee14c0f3e87cce3c3db1f0673f)
and [datapath notes](https://github.com/mcidclan/psp-media-engine-cracking-the-unknown/blob/f921778663f0c72d929006bacba9f7d0390de49f/the-psp-virtual-mobile-engine/the-vme-bitstream-and-datapath.md)
are reverse engineering evidence. In particular treat the rotating wide
accumulator model as a hypothesis. The shift, bit 6 rounding, saturation
field and staging connections need operation-specific tests. Results here
cover one physical T2, devkit 06060110, 333/166 with exclusive VME access.

| Implementation inspected | What transfers to this workload |
| --- | --- |
| switching-ram-context | Triggers operations sharing inputs with different output addresses, waits for context transfers and finally for execution. Our wet pass consumes completed dry samples and the next voice reads both saturated sums. Those dependencies and the single descriptor port remain. No repeat of Stage 7C. |
| mat4x4-mul-host-batching, distributed and vme-ext.h | Preload then change offsets, refresh invariant programs, distribute four rows or share one input. The padded stride and fourth-result gather are real costs. Keep a known image between voices. |
| mat4x4-mul-batch and reset-acc | Cyclic matrices, staging, masked cancellation, four uploads or padded opposing products with delayed reads. Clearing an accumulated dot product cannot recover four independent roundings. |
| mat3x3-mul-batch-q8 and saturate-clamp-second-fu | Route intermediate results into a second FU with explicit arrival delays. Bias and shift once in the matrix case. Clamp a sum at cycle 9 in the simpler example. |
| fft-dif-16-point-radix-2 | Four products, cross-PE butterfly staging, cyclic twiddles and advancing streams, grouped DMA and eight contexts. This suggested keeping wet products in flight. |
| 32bits-precision-output | A masked low lane and a duplicate MAC shifted by 16 with signed saturation, then merged. This cannot supply arbitrary low-word feedback. |

The [custom core](https://github.com/mcidclan/psp-media-engine-custom-core/tree/0668e9770146d66f914c38647758ed8d32f70838)
separates loading a context, triggering asynchronously and waiting.
SendCustomContext waits for transfer before trigger. LoadCustomContext
allows preload. The ICN invalidation path triggers twice. A refresh
does not reconstruct a changed image. Witness selection, reset and
startup wipe are separate from finishing a transfer. The installed
PSPDEV vme-lib.h advertises the same 0xBe7a0005 yet lacks agu_mode,
fu_sat, the complete staging aliases and the newer FU opcode header.
Keep the installed runtime and the earlier VME2 audit. Revisions by
SHA-256 in the order vme-lib.h, libme-core-lib.a, libme-core-mapper.a,
libme-core.a follow.

```text
b59ec0110205c7dc08e9da919daec13214039fd86a9062bbf80c6eab55d1873d
c527c2429d15c7b9cfd8672f676cccb0682685802fdb7ffc3f20b6a3011518d2
674f7157a549f18857be7abe252ef2799f5db86b7035ee4ff7691858c02f8943
afa089ad5ff10c884c31d9356f9686a843c0b9d75ed0efdc7a28b37192c7c636
```

[check_split.py](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/vme-agu/check_split.py) models the
upstream high lane with an ideal wide MAC on the original 16 vectors.
Cases 1–4, 12, 13 and 15 lose word accuracy. Case 1 gives 2147479554
instead of 192606210 but still clips positive. Cases 12, 13 and 15
change clipping sign and hence feedback. Reject before hardware.
This rejects the saturated high-lane reconstruction for exact feedback. A different dependency split or a proven modular dot product remains open.

### Corrected FIR decision

Same PRX 2382d6c0 on both scenes. Counts require zero starting phase
and 176 outputs. Timed means are complete clean service in µs.

| Scene | Unit / half / period 16 / total | Scalar µs per job spent on those calls in samples | Original → specialised mean | p99 |
| --- | --- | --- | --- | --- |
| Aquas | 6 / 0 / 165 / 1472 | 5 / 0 / 146 | 4307 → 4340 | 6685 → 6704 |
| Bolse | 401 / 164 / 0 / 2293 | 271 / 111 / 0 | 5794 → 5784 | 8272 → 8519 |

Equal command counts gave 4174 → 4196 and 5705 → 5702. Reject scalar
dispatch. 65536 host differential calls passed. Sampled jobs restore
the candidate's output and input history before executing the original
once on live state. Compare 176 samples and all 16 history words,
including 128 overlapping Bolse cases. The earlier preliminary check
skipped overlap. Exclude it and the invalid fir-compact trace.

Unit-rate shadow issues after the last group, using captured input
and state. Broadcast 179 contiguous words, four signed immediate taps
with independent rounded shift 15, offset the four product readers by
0/1/2/3, add pairs, then add and clamp. Validate all scratch guards,
history, alignment and PCM. Two Aquas and 37 Bolse actual captures
passed, plus a separate signed tie and clipping vector on each run.
Mean Count ticks, including source history and final state but excluding
test copies, guards and cold image construction, give an optimistic cost.

| Scene | Input | Program/run 1 | 2 | 3 | Extract | Neutral | State | Total vs scalar |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Aquas | 2018 | 1223/439 | 1361/439 | 1302/439 | 2840 | 800 | 83 | 10944 vs 8517 |
| Bolse | 1938 | 1293/439 | 1368/439 | 1185/439 | 2775 | 794 | 83 | 10753 vs 8508 |

The loss is dominated by transfers and programming. Staging pair sums
directly into the last PE could remove one program and execution.
Even removing the most expensive such pair leaves 8946 ticks on B.
The four offset reads still need independently delayed samples. An
ideal zero-cost pair of internal reprograms with all three executions
saves only 308 ticks on B, about 10 µs/job. The dry/wet patch does
not apply to these three unrelated images. A half-rate schedule needs
two interleaved outputs per input or duplication. Period 16 can cycle
coefficients but input advances by floor(11*j/16), beyond a simple
cyclic stride. These measurements reject this three-image schedule and do not price
other decompositions. See the [resampling decision](audio-resampling.md)
for the subsequent single-execution experiment.

Linear BASE output cannot directly feed the k*22+g TOP input. BASE2/3
already carry live sums during intervening resamples. Free offsets
alone do not solve the different banks, transpose, possible DMEM
consumers and rollback snapshot. Skipping the round trip would require
a different ownership contract. Defer that capability.

### Accepted envelope changes

Keep the existing dry product, inversion, delayed sum and per-voice
clamp. Wet PE0/1 products feed PE2/3 through back staging. Delay the
resident wet reads three cycles, clamp on the secondary FUs and write
at cycle 12. This removes the intermediate 512 stream and an entire
execution per voice. Both gain ramps and the four resident channel
sums retain the original layout. Dry products must survive for wet.
A single execution would need two dry multiplies, two dry sums, two
wet multiplies, two wet sums, inversion and saturation with the
required intermediate precision. No validated routing provides that
ordering. More voices cannot run across a save, reverb, conflicting
DMEM access or 24-snapshot boundary. Four BASE banks are occupied.
Keep grouped extraction and atomic publication.

Program all 106 words after the idle check on first dry entry. After
each acknowledged execution write the 35 differing words in wet_update
with an unrolled constant list and barriers. This includes inversion,
FU enables, limits, inactive readers, cyclic extents, tokens and
disabled writers. Mapper, unchanged channel clamps and common address
fields persist. The other 71 words are equal across both complete
images. Verify every word in both directions with check_wet.py.
Restore all zeros on successful group completion. A failed operation
never takes the next differential transition. Future shared use must
reenter through a full load. Never mutate even apparently idle rings
during execution.

PRX bb287b2f on corrected Aquas/Bolse gave reference 4204/5779 µs,
two full programs 4049/5563, indexed differential 4055/5546. This
isolates the gain from staging. The indexed loop barely helped.
See [ME service](ME.md#final-service-and-capacity) for the unrolled
trial, checked production schedule and limitations.

## Prepared audio and future shared use

The [PCM cache](audio-assets.md) reduces work between envelope commands.
It adds no VME kernels. The accepted two-pass implementation still owns
its private descriptors, scratch and DMA destinations through committed
gather. The fixed diagnostic times the interval from first scatter through
commit, including intermediate interpreter work. A shorter interval is
useful scheduling evidence. It does not allow editing an executing ring.
Scalar ME and synchronous CPU consumers use the same prepared data.

Credit mcidclan for the [VME extension](https://github.com/mcidclan/psp-virtual-mobile-engine-ext),
[datapath research](https://github.com/mcidclan/psp-media-engine-cracking-the-unknown/blob/main/the-psp-virtual-mobile-engine/the-vme-bitstream-and-datapath.md)
and [custom ME core](https://github.com/mcidclan/psp-media-engine-custom-core).

### VME2 Next Level and the dependency graph

At revision [f9178abc](https://github.com/Th6uD1nk/vme2-next-level/tree/f9178abcf9096923ba0361f5f86a5a082928b438/samples/cpp/vmegc-vadpcm),
mcidclan’s [C++ sample](https://github.com/Th6uD1nk/vme2-next-level/blob/f9178abcf9096923ba0361f5f86a5a082928b438/samples/cpp/vmegc-vadpcm/main.vmeg.cpp#L591-L895)
makes the dependency chain small. The ME unpacks residuals into separate
EDRAM arrays and groups half-frames by predictor. Two VME pipelines
precompute the state-independent terms for outputs 6 and 7. The ME
walks each stream in order to finish just those two samples, which seed
the next half-frame. Three further pipelines recover rows 0–2, 3–4 and 5
in batches. Inputs survive between related kernels in scratchpad. The ME
mixes the voices. This is a different decomposition from trying to map
the scalar inner product to one hardware accumulator.

The [Python reference](https://github.com/Th6uD1nk/vme2-next-level/blob/f9178abcf9096923ba0361f5f86a5a082928b438/samples/cpp/vmegc-vadpcm/gen_stream.py#L18-L65)
models both arithmetic paths. The VME version rounds individual products
with `(product + 32) >> 6`, adds the scaled residual, then rounds by
`(sum + 16) >> 5` and saturates. SF64 keeps the modular 32-bit sum and
shifts arithmetically by eleven. Feedback makes early rounding observable.
The sample synthesises 24 tracks at 44.1 kHz with a shared four-predictor
book. Its startup comparison uses the same stream for both decoders,
while interactive playback deliberately switches compositions. The
author informally recalled a gain from one voice and about 22–76% versus
ME alone. We have no independent reproduction. Neither the reported
range nor the [fat compiler setting](https://github.com/Th6uD1nk/vme2-next-level/blob/f9178abcf9096923ba0361f5f86a5a082928b438/samples/cpp/vmegc-vadpcm/CMakeLists.txt)
qualifies SF64 or a physical PSP-1000.

Start future work from dependencies and precision bounds. Plan AGU
streams, EDRAM layout, scratch lifetimes and transfers together. Use
[graph bindings](https://github.com/Th6uD1nk/vme2-next-level/blob/f9178abcf9096923ba0361f5f86a5a082928b438/doc/VMEG.md)
and [automatic pipeline scheduling](https://github.com/Th6uD1nk/vme2-next-level/tree/f9178abcf9096923ba0361f5f86a5a082928b438/samples/debug/vmegc-pipeline)
to minimise reconfiguration and spills. Compare the
[emulator](https://github.com/Th6uD1nk/vme2-next-level/blob/f9178abcf9096923ba0361f5f86a5a082928b438/doc/VMEE.md)
with [PSPLink buffer checks](https://github.com/Th6uD1nk/vme2-next-level/blob/f9178abcf9096923ba0361f5f86a5a082928b438/doc/vmee/vmegt.md)
before timing complete operations on hardware. Reuse this method in
later geometry research. VADPCM could help misses on small caches,
but the large PCM runs leave little predictor work. No VME2 dependency
or new kernel is part of this branch.

## Single execution FIR with VME2

The [reproducible graph experiment](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/audio-resampling/README.md#graph-and-transport)
used the pinned VME2 compiler on a different dependency graph. Each output
depends on four input samples and a predetermined phase. Four primary
units independently round signed products shifted by 15. PE0 and PE2
secondary units add staging pairs 0/1 and 2/3 without clipping. PE1
secondary adds staging 4/6, saturates to 16 bits and writes BASE1 from
cycle 12. Seven units, one issue, no externally stored pair sums.
The immediate version replaces the four BASE operands with constants.
This keeps the independent roundings that an ordinary accumulated dot
product would lose. It removes the previous arithmetic decomposition.

The direct configuration uses a 106-word image. We extracted the actual
execution from the compiler trace after the load prologue. A memory
context can move register writes into a transfer. Extended configuration
and pipelining also leave the operand addresses to the AGUs. None of the
tested bindings provides an indirect gather driven by the high bits of
a changing fraction. The 512-byte coefficient table fits easily, even
as four 64-word rings. Capacity is incidental. At arbitrary rates both
the row jumps and the source carry change. Stride and repeat solve only
special subsets. Four primaries already issue four products per output.
Striping outputs across PEs would still need eight products per pair
and a way to deliver both sets of operands.

Both generated contexts matched 176 outputs in VMEE. Grouped halfword
transport matched another 108 cases. On the Go, all 55 independent
after-group probes passed sample, guard and defined state checks.
The generic transfer transposes four source and coefficient lanes.
Unit pitch uses a single contiguous source and four shifted reads.
The following are measured mean Count ticks at 176 outputs.

| Component | Generic (20) | Unit (5) |
|---|---:|---:|
| Build and patch context | 1819 | 1883 |
| Stage and maintain cache | 17154 | 2309 |
| Upload | 9305 | 4736 |
| Program | 845 | 828 |
| Execute | 509 | 453 |
| Extract with cache maintenance | 802 | 827 |
| Restore neutral | 657 | 664 |
| Reconstruct state | 155 | 178 |
| Total from timestamps | 31246 | 11880 |
| Paired C control on same input | 8146 | 8043 |

Counts round separately. The longest timed span across all lengths
was 34116 ticks, about 103 µs. It excludes synthetic fixture construction,
guard setup and validation, real history insertion, eligibility and live
publication. A live implementation would also pay for any displaced
envelope work. The accepted scalar loop subsequently measured about
7624 ticks per 176-sample call in active mixes.

### Can FIR feed the envelope directly?

In the active PCM census every FIR wrote 0x450, followed by both setup
commands and the consuming envelope. No second FIR can reuse that
destination ahead of the consumer without retaining a separate result.
A generic upload uses TOP0–3 and BASE0–3 from offset 128 through 303.
That collides with resident envelope data at 256 even when execution
is idle. The FIR produces a linear BASE1 stream. Dry mixing consumes
transposed TOP input and the envelope failure path needs the voice
snapshot. Keeping the engine configured for FIR across voices would
displace the dry and wet contexts between every pair of FIR commands.

Even granting free setup, program, extraction and neutral restore,
generic staging and upload alone cost 26459 ticks. Unit pitch would
still spend about 7676 ticks including execution and state. Any savings
in the following envelope input copy would need to exceed the remaining
conversion, DMEM visibility and recovery costs. The unit case barely
occurs in Aquas. Prior fused preparation already exceeded the budget.
A future design would need evidence for direct delivery of the compact
source and phase sequence **and** a compatible handoff into the dry pass
with a recoverable PCM snapshot. No measured path does this today.

Keep the production owner unchanged. The probe ran only on the existing
ME after a completed list with zero pending voices. It checked idle,
bounded every wait, used private DMA storage, restored the neutral
context on success and recorded failures through the existing worker.
It published no samples or state and never retried a live mix.
The [scalar decision](audio-resampling.md) requires no additional VME
state, owner or fallback.
