# Lossless sample preparation on PSP

The PSP build prepares a single immutable PCM16 pool at startup. The sequencer still uses the original soundfonts, tuning, positions, loops, effects and voice allocation. Unselected samples continue through the Nintendo decoder. Graphics quality and backend have no role in the decision. There is no setting, external PCM file, gameplay allocation, eviction or added streaming thread.

See the [experiment guide](https://github.com/TheMrIron2/sf64-psp/blob/53f43bc1f492b10a8c3f8095d357cefb9efb5e0f/experiments/audio-assets/README.md) for reproduction. [ME ownership](ME.md#worker-retirement-and-ownership) and the [two-pass envelope](VME.md#production-implementation-and-limits) apply to both representations.

## What is in the US revision 1 banks

The linker embeds the extracted table, soundfonts (122,912 bytes) and sequences (240,880 bytes) in read-only storage at 64-byte boundaries. Table offsets below are relative to the table symbol. Each sample starts on a 16-byte boundary. The declared column sums one header length per distinct offset. The prepared column includes a zero history frame and all final frame samples.

| Bank | Offset | Stored bytes | Offsets | Declared bytes | Logical samples | Length range | Loops | Prepared bytes |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| SFX | 0 | 925,232 | 72 | 924,734 | 1,643,377 | 384–68,608 | 32 | 3,289,888 |
| MAP | 925,232 | 1,046,992 | 60 | 1,046,610 | 1,860,597 | 512–179,040 | 1 | 3,723,936 |
| VOICE | 1,972,224 | 4,813,952 | 967 | 4,807,136 | 8,545,604 | 17–32,241 | 1 | 17,137,344 |
| INST | 6,786,176 | 801,024 | 33 | 612,950 | 1,089,199 | 2,673–95,616 | 22 | 2,179,872 |
| Total | | 7,587,200 | 1,132 | 7,391,430 | 13,138,777 | | 56 | 26,331,040 |

* 33 soundfonts contain 941 populated instrument slots (940 objects) and 479 drums. There are 73 SFX instrument slots. Game-level effect IDs are a different count, with 427 NA_SE definitions, 426 distinct values and 396 bank/index pairs. Instrument zones and drums give 1,732 references through 1,280 sample headers. There are 73 tuning values from 0.109375 to 4.0.
* All referenced samples use nine-byte, 16-sample ADPCM frames and order-two books. There are 1,022 offsets with four predictors and 110 with two, 279 book addresses and 106 distinct coefficient arrays. There are 1,125 distinct hashes over declared payloads. Equal bytes alone are insufficient to merge samples. The generator verifies agreement on book contents, end, loop, restart state and length across aliases of an offset.
* The 24-bit declared size reaches 100,710. The PSP relocation path includes a 16-bit byte swap of the shifted size. Three MAP lengths exceed 65,535. Neither cache sizing nor positioning uses that relocated field. Relative to nine times the ceiling of end divided by 16, 550 declarations are eight bytes short, 532 exact, seven one byte longer, 24 nine longer and 19 ten longer. Read full frames from the verified embedded bank, including padding. Never expand a sample in place.
* Voice requests divide the message number by 1,000 for the bank and send the remainder as high and low bytes through voice player channel 15. Speech uses the normal sampled-note path. Synthetic waves retain their separate duplication path. No census entry uses CODEC_S16. CODEC_S16_INMEMORY uses a specialised stateful transform in func_800097A8. Neither is used as a marker for cache hits.

## Production data path

1. The make rule runs src/psp/audio_banks.py over the extracted banks, table definitions and checked-in offset/tier masks. Only the two verified SHA-256 digests enable preparation. An unknown pair generates an empty include. The manifest contains native offset, end, coefficient offset, book byte count and tier bits. The selected rows are sorted by offset. No audio, predictors or captures are embedded in the policy file.
2. After platform settings and the 333/166 MHz request, before PspAudioMe_Boot, PspAudioPcm_Init tries tiers from largest to smallest. It holds the actual 64-byte aligned pool while testing a second contiguous allocation. Above 1 MiB it requires 12 MiB spare, otherwise 4 MiB. A failed trial releases the candidate. A failed final tier leaves lookup disabled. These reserves are engineering choices for campaign, geometry, interpolation, fragmentation and future renderer work. They do not guarantee future peak demand.
3. PspAudioMixer_Predecode writes a zero frame and decodes directly into each destination. It byte-swaps the verified order-two coefficients and shares the scalar inner loop with aADPCMdecImpl. Nibbles are signed, the shifted residual enters Q11, each predictor multiply-add retains the low 32 bits, and arithmetic right shift by eleven precedes signed saturation. Earlier PCM is predictor history. A bit difference can propagate into all later samples. The decoder reads nine bytes and writes 32 bytes per frame. The build checks every predictor index. The local table has room for eight predictors. The quiet PSP object reserves 344 stack bytes, down from a private mixer of about 7.5 KiB. No global interpreter swap, chunk handoff, profiler call or mixer scratch state is required.
4. The CPU writes back the rounded allocation once before making lookups available. All payload offsets are multiples of 32. The ME still runs normal command range collection, publication, invalidation and completion. Existing overflow handling remains in force. Only the producer reads the lookup table. The allocation lives until process exit, including audio Off, worker retirement and graphics changes. No change to DMA descriptors, VME ownership, pending output or mixer handover is needed.
5. The producer uses the existing 12 bytes of PSP note padding. At initialisation it resolves the embedded address or reverses a persistent or temporary RAM cache mapping, then searches for the relative offset and logical end. Inactive records are ignored. Missing or conflicting reverse mappings and non-cartridge sources decline PCM. The decision stays with the note. For a hit a single A_LOADBUFF supplies the preceding frame and rounded data at the same mixer address. This preserves first-frame skips, split pitch processing, final clearing and loop concatenation. It omits sample DMA, codebook, set-loop, decoder set-buffer and predictor commands. The aligned load uses four words per 16-byte group with a byte fallback. Resampling, phase, stereo, reverb, envelope batching and output are shared.
6. All 56 infinite loops match the stored big-endian restart frame and every subsequent decoded value. Eight starts are frame aligned. At a normal aligned continuation the previous frame is history. At a restart the frame containing the loop start is the supplied history. A zero-frame decode still supplies that frame. Unknown assets require renewed verification before extending the hash gate.
7. Book offsets 1 and 2 or a changed sample disable PCM for the remainder of the note. The next ordinary decode first restores the last prepared 32-byte predictor frame via load and save commands in list order. A loop restart supplies its own history. Offset 3 retains the original book and downstream effect. Each uncached voice loads its own book. A recycled note that requests no initial input must retain the previous predictor frame until an actual decode. A new synthetic wave cannot inherit a PCM selection. The host regression for the zero-input recycle exposed a stale-history error in the first diagnostic and now passes.

## Shared policy

Eleven seeded Go windows produced 182,665 decoder calls over 53 offsets occupying 2,813,920 bytes, all using book offset zero. The first Aquas and Bolse censuses account for 63,288 calls. Their individual footprints were 557,056 and 914,112 bytes, with a union of 27 samples and 1,272,832 bytes. Their earlier combined density ranking covered 88.985% at 512 KiB. That estimate changes materially with the wider sample population.

The offline score is the sum over scenes of measured decoder ticks per job, rounded in thousandths of a tick per scene. This gives each scene equal weight in jobs and retains the higher cost of busy or longer jobs. Venom 2, Andross and ending entry each produce 1,056 frames per job. The other census windows produce 528, all at 32 kHz. For example instrument 0x68cbf0 occurs in ten windows, instrument 0x67d370 in eight and effect 0xb60c0 in three. The ending also has an expensive instrument unique to that window. Dialogue is eligible by measured use. The policy does not preload the entire speech library.

Solve a 0/1 knapsack in 32-byte units, visiting offsets in ascending order and retaining the first optimum on a tie. Each budget gets its own bit. Once all profiled data fits, add remaining instruments then effects by size and offset. The top tier covers every instrument and SFX offset plus profiled dialogue. The PSP does no ranking. The manifest and pointer array occupy 117 × 20 bytes on PSP including the sentinel, plus the count and tier constants. The compressed source remains resident for fallback and all other consumers.

**Estimated decoder ticks removed, percent**. Prefix stops at the first density-ranked item that will not fit. Skip continues searching. Shared uses the actual masks. Ceiling gives each scene its own offline optimum with perfect foreknowledge and no transition cost.

| KiB | Rows | Payload bytes | Prefix | Skip | Shared | Ceiling |
|---:|---:|---:|---:|---:|---:|---:|
| 128 | 5 | 128,768 | 20.621 | 28.403 | 28.423 | 57.877 |
| 256 | 6 | 255,392 | 58.652 | 58.680 | 58.680 | 81.452 |
| 512 | 10 | 515,712 | 74.065 | 75.753 | 75.753 | 96.482 |
| 1,024 | 20 | 1,047,840 | 91.732 | 92.067 | 92.067 | 99.948 |
| 2,048 | 38 | 2,096,160 | 99.336 | 99.354 | 99.354 | 100 |
| 4,096 | 97 | 4,193,632 | 100 | 100 | 100 | 100 |
| 6,144 | 116 | 5,673,376 | 100 | 100 | 100 | 100 |

| Scene | Jobs | Offsets | 128 KiB | 256 KiB | 512 KiB | 1 MiB | 2 MiB | 4 and 6 MiB |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Aquas | 458 | 14 | 4.36 | 13.75 | 25.99 | 71.19 | 99.29 | 100.00 |
| Bolse | 607 | 18 | 43.97 | 62.28 | 69.85 | 94.36 | 97.34 | 100.00 |
| Corneria | 293 | 12 | 22.54 | 35.91 | 65.36 | 90.17 | 97.55 | 100.00 |
| Meteo | 293 | 18 | 25.93 | 34.09 | 63.45 | 83.50 | 98.35 | 100.00 |
| Zoness | 293 | 10 | 73.84 | 85.31 | 85.76 | 99.50 | 99.50 | 100.00 |
| Titania | 294 | 17 | 29.96 | 41.40 | 63.81 | 87.56 | 98.19 | 100.00 |
| Venom 2 | 146 | 12 | 15.54 | 25.54 | 53.38 | 98.60 | 99.58 | 100.00 |
| Venom Andross | 146 | 11 | 59.47 | 74.66 | 90.09 | 99.72 | 100.00 | 100.00 |
| Title | 334 | 3 | 67.56 | 82.84 | 82.84 | 82.84 | 100.00 | 100.00 |
| Menu | 334 | 2 | 0.00 | 0.00 | 0.00 | 43.60 | 100.00 | 100.00 |
| Ending entry | 167 | 11 | 2.44 | 72.81 | 94.27 | 95.71 | 100.00 | 100.00 |

As a sensitivity check, weighting each scene by equal playback time instead gives shared coverage of 30.959, 55.739, 71.415, 89.949, 99.122, 100 and 100 percent in ascending budget order. Reoptimising for elapsed time would raise those figures by at most 1.757 points.

At 512 KiB the scene-specific ceiling is 20.73 percentage points above shared, and the menu has no hits. Small-memory hardware is the strongest reason to revisit two tiers. At 2 MiB the possible gain is under one point. No measurement yet shows that replacing buffers is worth draining commands, retiring or remapping all active notes and publishing a new generation. Keep the startup allocation immutable. The census includes title, menu and ending entry, not entire scripts or player routes.

### Held-out local Versus

One Go window with two local players on Corneria recorded 334 jobs and 14,992 ordinary ADPCM calls across ten instruments and two effects (944,480 prepared bytes). The output queue stayed at or above three, with one cumulative empty return throughout and no reported faults. This fixture had no active radio or network peers. The original eleven-scene policy was frozen before this capture.

| Budget KiB | 128 | 256 | 512 | 1,024 | 2,048 | 4,096 | 6,144 |
|---|---:|---:|---:|---:|---:|---:|---:|
| Requests covered % | 31.163 | 33.865 | 54.649 | 69.364 | 91.022 | 100 | 100 |
| Decoder ticks covered % | 37.339 | 41.043 | 58.170 | 71.097 | 94.396 | 100 | 100 |

These are projections from the uncached trace. The 2 MiB policy missed one instrument, 0x6b8070. This supports retaining ADPCM fallback even with high estimated coverage. No new cache or service benchmark was run for Versus.

## Memory and preparation evidence

The unified quiet campaign ELF has 10,641,740 bytes of text, 6,647,660 data and 5,058,828 BSS (22,348,228 total by psp-size). Its loadable segments begin at relative 0 and 0x00a26278. The packaged PRX is 18,855,194 bytes. The separate 3,498,804-byte DATA.PSAR contains 17 native world packages, with shared plus mission payloads loaded as needed. Its disk size is not a permanent heap charge. The executable requests MEMSIZE=1. The main module uses PSP_HEAP_SIZE_KB(-1) with a 2,048 KiB threshold for networking. The linked banks stay resident. Even an external PCM archive would still need a resident pool and the original fallback.

PSPLink reported partition 2 based at 0x08800000 with 51 or 55 MiB on the Go, depending on launch. A fixed run began with 57,655,296 bytes free. The OS partition query after heap creation measures different space from malloc. The in-game probe records mallinfo used bytes every 32 game frames and separately tries successively larger allocations at the end in 64 KiB steps. There is no continuous high-water guarantee. A PSP-1000 has not been measured. The executable footprint and system reservations alone rule out assuming a given cache size there. Full preparation would permanently add 25.11 MiB, mostly speech. The smaller persistent tier leaves substantially more room for native transitions, network play, GE buffers and concurrent ME work.

| Historical startup test | Bytes | Preparation | Verification |
|---|---:|---:|---|
| HostFS external PCM on Bolse | 5,555,200 | 4,082,961 µs | External directory and per-entry checks |
| Archived boot diagnostic on Bolse | 5,555,200 | 517,569 µs | 111 matching entries, pool 02f68b58 |
| Direct preparation in the corrected large Bolse run | 5,673,376 | 28 + 426,540 + 20 µs | 116 entries, IDs 1a1cd435, pool 1288d087 |

Times in the last row separate allocation, decode and cache publication. Hashing is outside those intervals. Hashes start at 2166136261, XOR each little-endian 32-bit word then multiply by 16777619 modulo 2³². Hash IDs in manifest order and payloads including history and final padding. The first boot capture peaked at 7,570,872 heap bytes with a 20,316,160-byte allocation still possible. Its 433 clean Bolse jobs measured 3.468/4.219/4.612/4.879 ms mean/p95/p99/max. This earlier diagnostic still had window switching. HostFS timing says nothing about the latency of a particular Memory Stick.

## Host correctness evidence

* The scalar converter and restart audit produced 26,331,040 bytes and zero distinct loop tails. The producer test also checks every byte against the prior linear reference. All seven tiers matched ID and pool hashes at the exact reserve threshold. The host allocator fixture checks one-byte shortfalls, failed aligned allocations, empty selection, lookup misses and single publication.
* The original two captures replayed 30 jobs and 3,965 comparisons. Including the additional nine windows gives 94 jobs, 5,124 decoder outputs, 4,701 resampler outputs with history and 1,711 saved buffers. All 11,536 matched. This substitutes commands in captured lists.
* A separate host test compiles the production AudioSynth_ProcessSample, ABI macros, predecoder and scalar mixer. It supplies host storage for bank DMA, cache entries, notes and lookup. It compares two independent note and interpreter states including the logical predictor frame, position, fractional phase, final resampler history, finish state, stereo save and wet channels. The regular and AddressSanitizer runs matched 153,485 ticks across all 1,132 offsets, including 11,072 starts, 572 loop commands, 1,505 finishes, 3,396 zero-frame commands, 1,261 partial counts, 11,676 split ticks and 5,414 history saves. It covers both relocation caches, synthetic waves, alternate books, changed compressed data, two-part transitions, note reuse and a forced exact tick boundary at every loop. This is a producer and mixer test with controlled inputs. It does not simulate the entire game or the ME lifecycle.
* Existing host suites matched 65,536 ADPCM and envelope pairs, 4,096 range lists, output reservations and 100 Off/Sync/Async cycles with late completion, failed boot and pinned pending storage. The existing envelope barrier and atomic publication tests pass.

## Historical rotating experiment

User-recovered results on a physical Go at 333/166 MHz, GU Fast and Async with music, effects and radio. These are clean complete ME mean times in milliseconds. Each job supplies 16.5 ms. Switching jobs and per-command samples were excluded.

| Representation | Aquas | Bolse |
|---|---:|---:|
| Nintendo ADPCM | 3.946 | 5.150 |
| PCM | 3.152 | 3.421 |
| Checkpointed VAG | 3.635 | 4.350 |
| Five-sample hybrid | 3.843 | 3.896 |

PCM reduced mean service by 20.1% and 33.6%. Aquas and Bolse p99 fell from 5.487 and 6.866 ms to 3.886 and 4.685 ms. Bolse maximum fell from 7.109 to 4.786 ms and minimum modelled producer margin rose from 8.024 to 10.562 ms. CPU synthesis fell from 619/872 to 449/575 µs and commands from 515/620 to 389/429. No sampled ADPCM cost remained in the PCM arms. Queue minimum was three, without new empty returns or ME errors. These measurements do not add to earlier VME campaigns.

### Archived VAG research

The local encoder tests five fixed predictors and 13 scales using clipped reconstructed history, arithmetic shift by six, nearest residual quantisation and squared error with extra weight at the loop start and block stream end. Each 16-byte VAG block has two additional signed 16-bit history values. Random seeks skip at most 27 preceding samples. Storage is 20 bytes per 28 samples, 9,413,740 bytes for this padded corpus. The loop endpoint is still the original logical end, independent of block flags. The extra checkpoints add 25% over the VAG blocks. These are local software conventions. No SAS or VME decoder is assumed.

| Bank | RMS error | Peak | SNR dB |
|---|---:|---:|---:|
| INST | 123.35 | 4,746 | 37.63 |
| SFX | 300.93 | 5,874 | 27.41 |
| MAP | 355.74 | 5,512 | 27.74 |
| VOICE | 695.30 | 9,536 | 23.21 |
| Overall | 587.32 | 9,536 | 24.17 |

Loop discontinuity error averaged 177.73 with a maximum of 1,423. The scalar path saved time, but the measured trade-off favours PCM plus original fallback. Keep VAG as research. The local listening and spectrum files support subjective comparisons. No listening acceptance is implied. Useful references include [psxavenc](https://github.com/WonderfulToolchain/psxavenc), [PPSSPP's SAS model](https://github.com/hrydgard/ppsspp/blob/master/Core/HW/SasAudio.cpp) and [PSPSDK SAS](https://github.com/pspdev/pspsdk/blob/master/src/sascore/pspsascore.h).

## Fixed-mode hardware

Physical PSP Go, PSPLink, 333/166 MHz, GU Fast and Async unless indicated. Each process selects one representation at startup. All primary comparisons had active music, effects and radio, normal envelopes and identical binary hashes within a campaign. The earlier preliminary pcm-control and pcm-large fixtures predate the zero-input recycle fix and are excluded. The fixed series uses that fix. The review series adds the conservative reverse-mapping guard and the corrected transition fixture. Keep each series paired with its own control.

### Fixed series

Mean, p95, p99, maximum, minimum modelled producer margin and longest group hold are milliseconds. Hit is the percentage of actual sample requests served by PCM. Averages exclude the separately instrumented one in eleven ME jobs. Hits and CPU statistics cover the full window. Byte uses the previous copy loop. All other rows enable the aligned copy. The two high-memory arms requested a 6 MiB ceiling.

| Scene | Arm | Clean jobs | Hit % | Mean | p95 | p99 | Max | Margin | Hold | Commands |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Aquas | ADPCM | 417 | 0.0 | 3.958 | 5.356 | 5.836 | 6.237 | 9.114 | 1.112 | 518.3 |
| Aquas | ADPCM byte | 417 | 0.0 | 3.973 | 5.546 | 6.020 | 6.333 | 9.011 | 1.130 | 509.82 |
| Aquas | 256 KiB | 417 | 10.608 | 4.101 | 6.049 | 6.442 | 6.656 | 8.431 | 1.065 | 533.37 |
| Aquas | 512 KiB | 417 | 20.976 | 3.923 | 5.425 | 5.629 | 5.749 | 9.465 | 1.029 | 508.74 |
| Aquas | Large | 417 | 100.0 | 2.972 | 3.640 | 3.776 | 3.937 | 11.642 | 0.761 | 359.16 |
| Bolse | ADPCM | 551 | 0.0 | 5.822 | 6.922 | 7.194 | 7.425 | 6.823 | 1.427 | 724.62 |
| Bolse | ADPCM byte | 551 | 0.0 | 5.360 | 6.845 | 7.506 | 7.672 | 6.217 | 1.674 | 631.5 |
| Bolse | 256 KiB | 552 | 53.42 | 4.294 | 5.677 | 6.669 | 6.847 | 7.329 | 1.250 | 538.75 |
| Bolse | 512 KiB | 551 | 66.078 | 4.081 | 5.189 | 5.773 | 5.855 | 8.813 | 1.108 | 505.57 |
| Bolse | 2 MiB | 552 | 97.727 | 3.525 | 4.466 | 4.791 | 4.881 | 10.097 | 1.037 | 437.68 |
| Bolse | Large | 552 | 100.0 | 3.480 | 4.344 | 4.788 | 4.927 | 10.177 | 1.032 | 431.78 |
| Bolse | Large byte | 552 | 99.367 | 3.828 | 4.836 | 5.360 | 5.533 | 9.332 | 1.127 | 442.78 |
| Bolse | ADPCM scalar | 551 | 0.0 | 6.849 | 9.181 | 10.631 | 10.820 | 3.367 | 0.000 | 626.23 |
| Bolse | Large scalar | 552 | 100.0 | 5.263 | 6.994 | 7.571 | 7.706 | 7.086 | 0.000 | 440.53 |
| Meteo | ADPCM | 267 | 0.0 | 3.735 | 4.936 | 5.597 | 5.982 | 9.124 | 1.433 | 455.84 |
| Meteo | Large | 267 | 100.0 | 2.726 | 3.519 | 3.926 | 4.155 | 11.482 | 0.926 | 322.54 |
| Zoness | ADPCM | 267 | 0.0 | 3.646 | 4.774 | 5.317 | 5.400 | 9.880 | 1.372 | 409.81 |
| Zoness | Large | 267 | 100.0 | 2.452 | 3.070 | 3.346 | 3.487 | 12.239 | 0.797 | 290.65 |

Clean lists differ in note population even with the same seeded start. In particular Bolse ADPCM had 39.60 player notes per job versus 35.92 in the large run. Weighting overlapping groups by the smaller population for each four-player note count vector, total sample requests and output length gives the following paired means. Jobs within a group need not use the same samples. The Bolse subset is small. Use identical-input host replay for equality.

| Scene | Overlap per arm | ADPCM ms | Large ms |
|---|---:|---:|---:|
| Aquas | 217 | 3.841 | 2.947 |
| Bolse | 42 | 5.255 | 3.588 |
| Meteo | 222 | 3.715 | 2.708 |
| Zoness | 256 | 3.640 | 2.448 |
| Bolse scalar ME | 151 | 6.584 | 4.969 |

Aquas at 256 KiB had 4,407 active effect observations versus 3,882 in the control. Its full mean and p99 were worse. For the 229 overlapping jobs per arm, service changed from 3.820 to 3.732 ms. At 512 KiB the matched comparison was 3.873 to 3.665 ms over 214 jobs. Treat these tiers as opportunistic, with no universal gain promised. The byte-copy controls are similarly sensitive to population. On 192 matched large Bolse jobs per arm the aligned path took 3.399 ms versus 3.643 ms with byte copies. Sampled PCM loads averaged 172 versus 410 µs. The byte path saw 259 residual requests. The large tier can still miss on other dialogue.

**Breakdown in microseconds per job**. CPU figures are synthesis, input collection and publication. The last four columns come from instrumented jobs. Include the envelope command that completes a group. These are separate populations and timings with counter overhead. Do not sum them to predict clean service.

| Scene | Arm | Synth | Ranges | Publish | ADPCM | PCM load | Resample | Envelope |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Aquas | ADPCM | 594 | 96 | 27 | 916 | 0 | 1,359 | 1,070 |
| Aquas | Large | 415 | 69 | 28 | 0 | 97 | 1,338 | 965 |
| Bolse | ADPCM | 1,027 | 140 | 31 | 1,850 | 0 | 1,878 | 1,357 |
| Bolse | Large | 536 | 82 | 36 | 0 | 172 | 1,583 | 1,102 |

The input range list still reaches its overflow path and falls back to full writeback. The measured publication term did not shrink with command count. The longest hold includes preparation and intervening work through gather. It is not pure VME busy time. There was no second VME owner.

| Scene | Arm | Sampled peak heap bytes | Largest allocation bytes | Mission load ms | Fresh frontend ms | VBlank proxy interval ms |
|---|---|---:|---:|---:|---:|---:|
| Aquas | ADPCM | 2,148,936 | 30,343,168 | 27.530 | 13.080 | 22.097 |
| Aquas | Large | 7,822,360 | 24,707,072 | 26.909 | 13.216 | 20.937 |
| Bolse | ADPCM | 2,015,656 | 30,474,240 | 15.767 | 6.647 | 17.381 |
| Bolse | Large | 7,689,080 | 24,838,144 | 15.545 | 5.564 | 16.683 |

Shared package loading added about 71–74 ms in these four HostFS runs. The graphics numbers include workload and scheduling variation. They do not establish an independent graphics speedup. See fixed.csv and per-run analysis.txt for output counts, startup, memory, full timing distributions, presentation gaps and phase detail.

With Accurate and Sync on Bolse the worker stayed available but received no jobs. Synchronous CPU interpreter mean/p95/p99/max changed from 6.972/9.000/9.805/10.044 to 5.261/6.817/7.821/7.951 ms. Populations differed (38.00 and 36.67 notes per job). Simulating unavailable ME before startup produced 607 outputs, no ME jobs and a 99.361% cache request hit rate. This tests the fallback branch on the Go, not a second hardware profile.

Across the 22 accepted fixed windows there were 11,359 output records, minimum queue three, zero reported ME, output or rejection faults and no increment in empty returns within a window. The switch run observed all three modes before the measured window. The cumulative empty count started and ended at three there, versus one on ordinary launches. The early forced transition issued commands at zero gain after Game_SetGameState faded the sequence players. Its source check failed and the raw fixed-transition trace was retained but excluded. The corrected fixture requests the Bolse audio spec and restores gains after the second entry.

### Review build with the lookup guard

This is the closest instrumented comparison to the quiet producer. Both arms share executable SHA-256 7a9417f1253d1efa532163706d98af87a5fa199607b5853e1c3041659891ed65 for the diagnostic EBOOT. The preceding fixed matrix used 763a02b32fa70278129741c722942c4afa66d9836c8aaad96a4c362cc38bf9df. The extra lookup check rejects ambiguous temporary-cache reuse even when two samples happen to have the same logical length.

| Scene | Tier | Hit % | Mean ms | p95 | p99 | Max | Margin ms | Hold ms | Commands |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Aquas | ADPCM | 0 | 4.020 | 5.555 | 6.158 | 6.293 | 8.830 | 1.129 | 520.52 |
| Aquas | 6 MiB | 100 | 3.022 | 3.983 | 4.160 | 4.270 | 11.322 | 0.770 | 361.50 |
| Bolse | ADPCM | 0 | 5.310 | 6.800 | 7.680 | 7.854 | 6.110 | 1.671 | 632.59 |
| Bolse | 128 KiB | 37.946 | 4.574 | 5.841 | 6.544 | 6.768 | 7.877 | 1.376 | 557.39 |
| Bolse | 1 MiB | 91.984 | 3.719 | 4.673 | 5.351 | 5.430 | 9.198 | 1.057 | 457.72 |
| Bolse | 4 MiB | 100 | 3.542 | 4.530 | 4.879 | 5.076 | 9.812 | 1.063 | 433.64 |
| Bolse | 6 MiB | 100 | 3.544 | 4.373 | 4.950 | 5.036 | 10.204 | 1.057 | 434.18 |

Each Aquas arm has 417 clean jobs and each Bolse arm above has 552. Raw full-window means fell by 24.8% and 33.3% at the top tier. Workload matching gave 3.721 to 2.874 ms in Aquas (237 per arm, 22.8%) and 5.093 to 3.431 ms in Bolse (179 per arm, 32.6%). The radio was active in all four but contributed fewer active observations in the high-memory Bolse run (338 versus 696). The matched and raw differences should be interpreted with the other campaign and identical-input tests.

| Scene | Tier | Synth µs | Collect µs | Publish µs | ADPCM µs | PCM µs | Resample µs | Envelope µs |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Aquas | ADPCM | 602 | 98 | 28 | 924 | 0 | 1,375 | 1,084 |
| Aquas | 6 MiB | 421 | 68 | 28 | 0 | 98 | 1,351 | 964 |
| Bolse | ADPCM | 912 | 120 | 32 | 1,745 | 0 | 1,621 | 1,217 |
| Bolse | 6 MiB | 543 | 82 | 36 | 0 | 172 | 1,602 | 1,108 |

The startup checksum checks succeeded on the Go for all seven caps across the two campaigns. Representative decoder times in ascending order were 9.7, 19.2, 38.2, 78.2, 156.8, 314.9 and 426.6 ms. Large Aquas and Bolse still admitted 24,707,072 and 24,838,144 bytes respectively. Their mission package loads took 26.784 and 15.473 ms. At 4 MiB these windows do not demonstrate any loss relative to 6 MiB. The top tier trades additional startup time and space for coverage of unobserved effects when the larger reserve fits.

Bolse fresh frontend time changed from 6.560 to 5.713 ms and its VBlank proxy interval from 17.201 to 16.683 ms. Aquas fresh frontend time fell from 12.848 to 11.354 ms and software swaps increased from 57.19 to 59.81 per second, but the VBlank proxy interval lengthened from 21.402 to 22.787 ms. The earlier series changed in the opposite direction. Inspect Aquas presentation manually before inferring a repeatable graphics effect.

### Switch and mission transition checks

The recovered review captures pass the same metadata, hash, source, queue and fault checks as the main runs. These are Bolse windows at ticks 600–899 after the specified lead-in. Times are milliseconds. Margin is the minimum modelled producer margin over eligible clean intervals.

| Lead-in | Tier | Frames | Deadline | Outputs | Clean jobs | Hit % | Mean | p95 | p99 | Max | Margin |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Switch | ADPCM | 528 | 16.5 | 607 | 551 | 0 | 5.304 | 6.616 | 7.304 | 7.517 | 6.872 |
| Switch | 6 MiB | 528 | 16.5 | 607 | 552 | 99.358 | 3.560 | 4.478 | 4.848 | 5.116 | 9.880 |
| Meteo to Bolse | ADPCM | 1,056 | 33 | 303 | 276 | 0 | 10.221 | 11.602 | 11.810 | 11.887 | 19.225 |
| Meteo to Bolse | 6 MiB | 1,056 | 33 | 303 | 276 | 99.325 | 6.862 | 7.579 | 7.761 | 7.835 | 23.508 |

* Both switch arms requested Off, Sync, Async, Sync and Async and observed all three modes. Matched clean means were 5.190 and 3.487 ms over 178 jobs per arm.
* The corrected transition requests the Bolse audio spec at Meteo frame 300 and restores gains 60 system ticks later. Matched means were 10.182 and 6.935 ms over 64 jobs per arm. The audio spec doubles job duration at 32 kHz. Compare within that pair.
* All four windows had active music, effects and radio, minimum queue depth three, zero reported errors, rejections or capture drops and **three cumulative empty returns at both ends**. Ordinary launches showed one at both ends. The [output thread](../src/psp/audio_output.c) counts a completion with no queued successor. This includes deliberate draining. The two extra returns had already occurred before the first timed record in both representations. The trace cannot assign them to specific shutdowns or exclude a brief lead-in underrun. There is no evidence of active-window starvation or a PCM-specific regression.

The generated worker passes the same envelope context to the clean and sampled interpreters. Cache metadata never selects the accelerator. Clean group counts for control and large were 2,596 and 2,534 in Aquas and 3,318 and 3,313 in Bolse. Both fixed scalar controls recorded zero. Production has no experiment selector. The archived unpaired fixed switch and rejected silent transition supply no matched comparison.

## Release and scope

The user manually played the quiet unified campaign package through Aquas with no reported audio or behavioural issues. This accepts gameplay. The overlay was disabled and the user did not independently verify performance. The package was retained unchanged. The embedded PRX matches the quiet build, the campaign PSAR is present, and no external PCM file or profiling selector is required. The pair is under `build/psp/audio-assets/`.

| File | SHA-256 |
|---|---|
| EBOOT.PBP | `ab521dd79cfb77b3bd3574387ac086191c0d99ed1f100dda36e5d69e389c7617` |
| kcall.prx | `3f35bdcea388a5d9a86b672282a35d5a66d8f4ef27fc36190bd07f2a126bab93` |

Both quiet PSPLink starts reached the intro after separate resets on the Go. Each used a fresh settings directory, the exact embedded PRX, the paired EBOOT and helper and no external PCM. Both module lists included Star Fox 64 and kcall. The audio output thread release count advanced from 639 to 761 with PSPGL and Sync and from 633 to 756 with GU and Async across two-second checks. This confirms output activity. It cannot establish audible quality or independently confirm the active backend through a quiet overlay. The manual playthrough provides the listening evidence. Startup logs and screens are under `build/experiments/audio-assets/qualification/release-{pspgl,gu}/`.

The scalar frame decoder and its differential vectors are candidates for reuse in n64psp. The bank hashes, soundfont parser, tiers and allocation policy belong to SF64. [VME2 VADPCM](VME.md#vme2-next-level-and-the-dependency-graph) may benefit misses under constrained budgets. Its arithmetic needs independent validation and most measured decoder work is already absent on the Go. [Resampling](audio-resampling.md) is the largest remaining sampled operation. The next investigation starts only after this branch merges.
