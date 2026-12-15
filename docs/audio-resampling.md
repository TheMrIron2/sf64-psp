# Exact FIR resampling on PSP

Keep the generic scheduled integer loop on Allegrex and ME. The two principal workloads gained about 5% in matched complete audio service. The filter, state format, PCM cache and two-pass VME envelope are unchanged. The portable scalar loop covers non-MIPS builds. There is no new runtime selector or VME owner.

See the [experiment log and commands](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/audio-resampling/README.md), [PCM producer](audio-assets.md) and [one-pass VME graph](VME.md#single-execution-fir-with-vme2). The PCM release below is the historical comparison point. Use same-binary controls for deltas.

## Starting evidence

| Hardened large-cache Go run | Sampled resample | Sampled envelope | Sampled PCM load | Clean ME mean |
|---|---:|---:|---:|---:|
| Aquas | 1,351 µs | 964 µs | 98 µs | 3.022 ms |
| Bolse | 1,602 µs | 1,108 µs | 172 µs | 3.544 ms |

Resampling is the largest individually timed operation. Command counters and clean service use different jobs. Never add these columns or interpret their difference as a time budget. Subtracting the clean means from 16.5 ms leaves about 13.48 and 12.96 ms outside measured audio service on average. Pending output, command preparation, bursts, cache traffic and exclusive VME groups limit when other work can run. There is no guaranteed contiguous slot.

## Filter and state contract

* [AudioSynth_ProcessSample and AudioSynth_FinalResample](../src/audio/audio_synthesis.c) track source position separately from the mixer. The producer adds twice the unsigned pitch times output length to the saved fraction, consumes the integer part and saves the low 16 bits. Two-part pitch changes adjust consumption by +2 or −4, interleave decimated parts and carry transition flags. Zero pitch clears the destination. Preserve the existing loop, padding and restart rules. The source cache cannot predict dynamic pitch, incoming phase or note positions.
* The shared Allegrex and ME interpreter uses [aResampleImpl](../src/psp/audio_mixer.c). Round the requested byte count up to 16, emit multiples of eight signed outputs with a minimum of eight and use a 64 × 4 signed coefficient table. On initialisation clear the first four history samples and phase. On continuation read history from the separate 16-word state before replacing it. Flag 2 restores words 8–15 before the original input and adjusts the cursor using the saved word 5 byte displacement. Back up four samples and insert words 0–3.
* Start with unsigned phase from word 4. Before each advance select row `phase >> 10`. For each adjacent tap compute `(input * coefficient + 0x4000) >> 15` with signed arithmetic shift. Add the four rounded products and saturate once to signed 16 bits. A single rounded multiply-accumulate changes results, including ties. Advance by `pitch << 1`, consume the high carry and retain the low 16 bits. At unit pitch and phase zero this is still a four-tap filter.
* Store the final fraction in word 4 and the four samples at the final cursor in words 0–3. With `r = (cursor - original_input + 4) & 7` in samples, store zero or `-8-r` for nonzero r in word 5. Copy eight samples from `cursor-r` to words 8–15. Preserve unused words and the order of writes with overlapping DMEM. The mixer currently writes history into its input scratch. Never redirect those writes into immutable PCM.
* The PCM baseline already used a scalar table, integer carry, eight-output blocks, aligned loads, reduced command generation, deduplicated state publication and the two-pass envelope. ADPCM MADD applies to predictor work. The filter requires per-product rounding. A PCM hit avoids the book, DMA and predictor commands, but still supplies history plus complete frames to DMEM. Uncached notes, synthesis splits, synthetic waves, reverb and fallback still need the common command path.

## What was measured before PCM

The [initial schedule census](VME.md#deferred-fir-opportunities) used muted forced entry. Across 1,383/2,200 calls of 176 outputs it saw 194/505 pitches, 768/964 incoming phases and 1,020/1,446 full schedules in Aquas/Bolse. All 64 rows appeared. Only 11/147 repeated the preceding schedule within a save region. Do not extrapolate those proportions to active dialogue.

The [corrected trial](VME.md#corrected-fir-decision) counted zero-phase unit, half and 0x5800 rates at 6/0/165 of 1,472 Aquas calls and 401/164/0 of 2,293 Bolse calls. Specialised scalar dispatch moved clean means from 4,307 to 4,340 and 5,794 to 5,784 µs with worse p99. Its unit-rate VME shadow broadcast 179 input words, rounded four independent products, added pairs, then summed and clipped. It matched two Aquas and 37 Bolse real cases plus synthetic ties and clipping. Including staging, three programs and executions, extraction, neutral restoration and state cost 10,944 versus 8,517 and 10,753 versus 8,508 Count ticks, about 29% and 26% slower. Cold construction and test copies were already excluded. This rejects that schedule. The [new graph approach](VME.md#vme2-next-level-and-the-dependency-graph) changes which intermediates might stay resident.

Use build/experiments/frame-pacing/captures/fir-stream/{A,B} events 46–49 and [the FIR fixtures](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/vme-agu/README.md#corrected-fir-staged-wet-sums-and-residual-capture). Exclude fir-compact and the early overlap-skipping check. See [test_fir.py](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/vme-agu/test_fir.py) for 65,536 differential calls. For identical input use assets-census/{A,B} and the nine pcm-* census directories under the same captures root. Their commands.bin and samples.bin feed [replay.py](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/audio-assets/replay.py) with local all.pcm and offsets.txt. The 94 jobs include 4,701 resampler comparisons. [producer.py](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/audio-assets/producer.py) exercises the actual note producer, state and final stereo. The review-* traces contain timing and population data, not full command inputs. Historical FIR results used a different command mix and envelope context. The following census measures the active PCM path.

## What the mixer receives

The instrumented PCM control on the PSP Go recorded one job in eleven.
Inputs came from GU Fast with Async audio, music, effects and radio,
the production two-pass envelope and a 6144 KiB tier at 333/166 MHz.
The same game command can have many pitch and phase combinations.
A schedule here includes every coefficient row and source advance.

| Sampled control | Aquas | Bolse |
|---|---:|---:|
| Jobs / FIR commands | 41 / 2132 | 55 / 3336 |
| Outputs, all lengths 176 | 375232 | 587136 |
| Pitches / incoming fractions | 267 / 987 | 676 / 1252 |
| Distinct schedules / repeats of previous FIR in job | 1606 / 21 | 2146 / 163 |
| Unit / half / 0x5800 pitch | 9 / 0 / 235 | 596 / 247 / 0 |
| Phase period at most 16 | 259 | 849 |
| Advances by 0 / 1 / 2 samples | 154832 / 210940 / 9460 | 124151 / 381855 / 81130 |
| Init / continue | 17 / 2115 | 65 / 3271 |
| Overlapping sample spans / later tap reads of earlier stores | 18 / 0 | 295 / 0 |
| PCM loads observed / ADPCM observed / unclassified | 2130 / 0 / 2 | 3336 / 0 / 0 |

All 64 rows and all eight halfword alignments modulo 16 occurred.
The source tag observes commands since the previous FIR or save. It
does not establish byte provenance. In the rotating Bolse run 24 sampled
FIRs followed ADPCM and 3329 followed PCM. All destinations were 0x450
in the control, followed immediately by ENVSETUP1, ENVSETUP2 and
ENVMIXER. The next FIR was at least six commands away. The zero sampled
read hazards do not permit reordering for arbitrary commands.

## Decision by complete cost

1. **Keep the scheduled scalar loop.** Use a cumulative unsigned position for source and row, a single output branch with the store in its delay slot, signed halfword history and four independently rounded products. This applies to every pitch and keeps the interpreter synchronous. A multiply-accumulate with one rounding would change ties and negative results.
2. **Reject paired C.** Sampled FIR fell from 1347 to 1258 µs in Aquas and 1575 to 1528 µs in Bolse. Sampled envelope rose from 934 to 1031 and 1049 to 1177 µs. Matched clean service rose from 2844 to 2959 µs over 260 Aquas matches and 3418 to 3507 µs over 195 Bolse matches. This experiment establishes a net loss without isolating its cause.
3. **Reject direct PCM bypass and cross-voice deferral for this layout.** The immutable pool supplies rounded whole frames. History insertion, partial starts, loop joins, clearing, two-part decimation, saves and immediate envelope reads still happen in mutable DMEM. The sampled PCM load cost was 96/165 µs per job even before subtracting unavoidable work. No safe general copy elimination or batching interval was identified.
4. **Retain the VME2 graph for research.** It kept all arithmetic intermediates on chip. Delivering arbitrary windows and rows cost over three times the paired scalar budget before arithmetic. Even the compact unit case lost. See the [pipeline assessment](VME.md#can-fir-feed-the-envelope-directly) for the limit of amortising configuration across the dry pass.

## Hardware baseline

The same PRX alternated whole jobs by serial. Even jobs ran the accepted
PCM mixer and odd jobs the scheduled loop. The service rows include input
invalidation, interpretation and output writeback. Percentiles use nearest
ranks. Maximum hold measures the longest clean envelope group and margin
is the minimum modelled producer margin over unambiguous clean intervals.
All timing values in these two tables are microseconds.

| Scene | Arm | Clean jobs | Mean | p95 | p99 | Max | Hold | Margin |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Aquas | Control | 209 | 2953 | 3571 | 3761 | 3951 | 765 | 11785 |
| Aquas | Scheduled | 208 | 2818 | 3385 | 3610 | 3751 | 746 | 11827 |
| Bolse | Control | 275 | 3557 | 4535 | 4980 | 5087 | 1042 | 10095 |
| Bolse | Scheduled | 276 | 3383 | 4182 | 4616 | 4805 | 967 | 10225 |

| Scene | Arm | Sampled jobs | FIR | Envelope | Clean synth | Collect | Publish | FIR ticks/call |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Aquas | Control | 20 | 1281 | 936 | 416 | 65 | 29 | 8576 |
| Aquas | Scheduled | 21 | 1131 | 923 | 417 | 65 | 29 | 7624 |
| Bolse | Control | 28 | 1605 | 1093 | 565 | 83 | 36 | 8604 |
| Bolse | Scheduled | 27 | 1382 | 1069 | 552 | 81 | 37 | 7625 |

FIR and envelope timings are separate sampled populations. Per-call FIR
cost fell 11.1% and 11.4%. For service, weight shared strata of sample
requests, four note counts and frames by the smaller population. Aquas
gave **2886.56 to 2743.51 µs** (104 matches, −4.96%) and Bolse
**3460.10 to 3292.78 µs** (99, −4.84%). Also matching misses, command
count, envelope groups and voices gave 2888 to 2747 µs (80) and
3494 to 3321 µs (49). These comparisons reduce workload drift. Only
the differential tests below compare identical inputs.

Every clean job used the accelerator. Control/scheduled totals were
1288/1285 groups and 10289/10279 voices in Aquas, 1651/1656 groups
and 16771/16862 voices in Bolse. Cache request hits were 100% and
99.36%. The traces contained 16355 and 22860 rows with zero drops,
458/458 and 607/607 submissions/output completions, queue minimum
three, unchanged cumulative empty count one and zero recorded faults.
There were 458 and 606 ME completions inside the respective windows.
The last Bolse submission crossed the boundary. Do not equate output
notifications with completions of the same ME jobs.

Fixed-arm Bolse runs in the same binary gave 3375 to 3218 µs (160
matches). Frontend wall time went from 5.744 to 5.560 ms, admission
to swap from 11.255 to 10.963 ms and the update proxy stayed at
16.683 ms. The rotating Aquas window measured 11.941, 22.028 and
22.857 ms respectively across both arms. These are regression indicators
only. A second rotating Bolse run using the integrated source measured
3573 to 3379 µs (74 matches), p99 5088 to 4747 µs and maximum hold
1032 to 962 µs. The 16.5 ms period includes other obligations. No idle
interval is promised to another worker.

## Correctness

The host stress suite compared the portable implementation against the
accepted function for 132736 calls with address and undefined behaviour
sanitizers. The captured-list harness compared the full mixer and all
16 history words at every FIR on both ADPCM and substituted PCM paths.
All 4701 FIR results with history, 5124 decoder results and 1711 saves
matched across 94 jobs. The producer test passed 153485 ticks across
1132 offsets including splits, loops, finishes and history restores.

On the PSP Go the same 132736-call stress sequence passed on **Allegrex
before ME boot**. This covered every pitch, a permutation of all 65536
incoming fractions, all rows, signed rounding boundaries, clipping, zero
counts, unaligned lengths, overlap and chained flag changes including
negative displacements. Each call compared the whole mixer including DMEM
and guards and all 16 history words. On the **ME**, two 275-call private
runs and an expanded 802-call run matched, including 170 overlapping
spans, 66 initialisations and four cases following ADPCM. These are sampled
real commands. The exhaustive pitch sweep ran on Allegrex only.
The [binary audit](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/audio-resampling/audit.py) verified
all 185 instructions of the quiet function against the hardware stress
binary after resolving the three symbol addresses. The quiet ELF has
160 fewer text bytes with identical data and BSS sizes. Stack use in the
function falls from 56 to 16 bytes. No additional EDRAM is reserved.

## Additional Go qualification

These use the integrated function, fixed candidate selection and the
same 6144 KiB tier. Values are in ms. Sync measures CPU list execution.
All other rows use clean ME service. These are functional checks on
different workloads, outside the primary speed comparison.

| Window | Outputs | Mean | p95 | p99 | Max | Period |
|---|---:|---:|---:|---:|---:|---:|
| Meteo | 293 | 2.619 | 3.363 | 3.762 | 3.985 | 16.5 |
| Zoness | 293 | 2.362 | 2.943 | 3.238 | 3.378 | 16.5 |
| Bolse after five mode changes | 607 | 3.335 | 4.106 | 4.384 | 4.477 | 16.5 |
| Meteo to Bolse with audio spec change | 303 | 6.448 | 7.134 | 7.286 | 7.364 | 33 |
| Bolse Accurate Sync on Allegrex | 608 | 5.025 | 6.814 | 7.379 | 7.616 | 16.5 |
| Bolse scalar ME with VME disabled | 607 | 5.003 | 6.384 | 7.109 | 7.209 | 16.5 |

The mode fixture requested Off, Sync, Async, Sync and Async before the
window. The transition loaded Meteo, released it and entered Bolse with
1056-frame jobs. Both windows began and ended with three cumulative
empty returns. Lead-in events were outside timing. The other four held
at one. Queue minimum was three throughout. No trace drops, output
errors, rejected submissions or worker faults were recorded. Zoness
included one completion from before the window. Sync recorded 608 CPU
executions and zero ME jobs. The scalar ME case recorded zero envelope
groups and a minimum modelled margin of 8.083 ms.

## Release and remaining checks

The quiet unified campaign is in build/psp/audio-resampling with
EBOOT.PBP, kcall.prx, the package report and sha256.txt. The campaign
has 17 packages and a 3498804-byte PSAR. The accepted audio-assets
directory still passes its original manifest. The new pair hashes are

```text
e0e26715490deaa76e14d0529d880c04e5e31175341aa7932f4b9025f5560523  EBOOT.PBP
3f35bdcea388a5d9a86b672282a35d5a66d8f4ef27fc36190bd07f2a126bab93  kcall.prx
```

PSPLink launched the matching embedded PRX on both backends. Both
reached the intro with kcall loaded. Audio output thread ReleaseCount
advanced from 639 to 761 on PSPGL Sync and 635 to 757 on GU Async.
This checks startup and progress only.

1. Copy the pair together to a fresh game folder and boot from storage.
2. Listen through busy radio, music and effects in Aquas and Bolse. Check pitch changes, loops and mission changes for clicks or silence.
3. Pause and resume, switch Off, Sync and Async, then exit cleanly.

The Go measurements support retaining the scheduled loop. Manual
listening and acceptance remain with the maintainer. Physical PSP-1000,
Vita and reduced-clock behaviour remain unqualified by these runs.
