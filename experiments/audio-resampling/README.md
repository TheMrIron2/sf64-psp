# FIR research log

## 14 December 2026

* Recovered the accepted PCM tree at ecb0306450fdef94cb40670f49237d9f5f722307 and verified the quiet pair and PSAR report against build/psp/audio-assets/sha256.txt. The local branch initially pointed to 7b59fff6. Use the PCM merge as the comparison base.
* The review captures carry service and opcode timing but no incoming phases. The eleven older command captures cover 94 jobs. They are useful for equality, not a census of the shipped producer. The corrected fir-stream probes and the three-image loss are historical controls only.
* Quiet unified ELF aResampleImpl at 001d7ac8 serves both interpreters. Investigate command-relative unsigned Q16 positions, ordered stores and halfword history. Keep control selectable and count schedules on sampled jobs only. Retain the previous envelope owner.
* Upstream VME2 pinned at f9178abcf9096923ba0361f5f86a5a082928b438 in ignored build/experiments/audio-resampling/toolkit. No SDK installation.

## Contract

The producer consumes the high half of fraction plus twice pitch times length. Pitch zero clears the destination. At changes in the number of parts it adds two or removes four source samples, carries flag 2 or 4 and may decimate and join two parts. Loops may also join multiple loads and clear a tail. A PCM hit supplies the previous frame and complete rounded frames at the same DMEM addresses. A resample is still destructive to input history even on hits. No changes to the producer, cache, interpreter order or envelope eligibility.

The mixer processes eight outputs per rounded 16 bytes, including a full block for a raw zero count. For output j use unsigned position f + 2pj, input offset position >> 16 and row (position >> 10) & 63. A valid DMEM range is far smaller than a 32 bit position can reach. Apply signed (product + 16384) >> 15 four times, then saturate the sum. The independent shifts round a negative half towards zero. DSP accumulators that round only the total fail this contract. The assembly uses byte offsets (position >> 7) & 504 and (position >> 15) & 65534. No output is read early.

Init clears four history words and phase. A continuation with bit 2 first inserts words 8–15 then adjusts the cursor by the saved byte displacement. The original unsigned division by sizeof(s16) effectively clears bit zero of a negative byte displacement on the PSP. Arithmetic right shift by one reproduces that halfword displacement even for odd negative values. Init resets the previous part count, so init with bit 2 cannot occur and would read uninitialised temporary words in the original. Bit 4 has no extra mixer work. State is external to DMEM. After inserting the four history samples, publish the low phase, final four samples, zero or -8-r in word 5 and eight samples beginning r before the final cursor. Here r is (cursor - original input + 4) modulo eight in samples. Preserve words 6 and 7. Capturing the last windows before storing overlapping outputs can corrupt continuation.

## Early checks

The first diagnostic, poly-ref/B, lost all output completions and dropped 16726 rows. The ME selector at 011c5104 occupied the CPU reservation line beginning 011c5100. Reject this capture. Use the existing uncached startup control instead. Check queue events, VME groups, note activity and cache hashes before reporting service. No live-state replay on failure.

## Scalar instruction budget

In the accepted unified ELF, Allegrex entry 001dae14 and ME entry 001dae1c both jump to 001da154. The call at 001da7a8 reaches aResampleImpl. On the common path 001d7c20 through 001d7cc8 inclusive there are 43 instructions per output, plus four per eight outputs. Each multiply issues mult and mflo. The reference branches on negative overflow. The continuation snapshot alone executes four rounds of eight byte loads and stores plus setup and loop control. Final state copies read and write another 24 bytes each. The 56-byte frame saves four callee registers.

| Operation per output | Accepted | Scheduled |
|---|---:|---:|
| Multiply, read LO, bias and arithmetic shift | 16 | 16 |
| Coefficient address and halfword loads | 3 + 4 | 3 + 4 |
| Source halfword loads | 4 | 4 |
| Sum and final clamp | 3 + 5 | 3 + 2 |
| Phase and source cursor | 5 | 4 |
| Output bump, store and branch | 3 | 3 |
| Total before outer loop | 43 | 39 |

These are dynamic instruction counts for that path. They do not assign exclusive wall time to overlapping instructions. The reference issues at least 7656 inner and outer instructions at 176 outputs. About 49 Count ticks per output includes setup, memory stalls, retirement and timing. The paired C build reduced the inner body to 76 instructions per pair but the compiler moved much address arithmetic into the first multiply gap and placed an mflo immediately after a later mult. The scheduled build puts four instructions in every gap and the store in the branch delay slot. Its stack frame is 16 bytes.

## 15 December 2026

Recovered both rotations, the private Bolse comparisons and graph results.
The verification build had completed packaging. Reused it before rebuilding.
The Go reported 132736 matched startup calls in firverify-stress/B/fir-verify.txt.
After integration the stricter Bolse repeat confirmed the gain. Keep the
scheduled implementation. See [measurements and decisions](../../docs/audio-resampling.md).

* The primary rotation uses one PRX (SHA-256 prefix 2776f8bd). Whole jobs alternate by serial. Clean matched service in µs was 2886.56 → 2743.51 for A and 3460.10 → 3292.78 for B. Changing parity may correlate with workload. The independent fixed B pair gave 3375.36 → 3217.75. The integrated repeat (05180820) gave 3572.78 → 3379.20. No lower quality modes or per-rate dispatch.
* The original paired C series (ff21af74) lost matched complete service in both missions. Keep scalar.h only as an experiment. The graph series (b5c357f1) kept staging internal to the arithmetic but lost on transport. Do not select either in the game.
* The Allegrex test (8c3b3dbc) runs stress.c before PCM preparation and worker boot. A failing case returns the negative one-based index. It checks full mixer and history snapshots and guards in private storage. On the ME, firasm-shadow and firverify-stress compare the first five FIRs in each sampled job, 275 each. firfinal-private checks flagged calls and every fourth FIR up to 16 per sampled job, 802 total. All 1352 matched. The reference stays authoritative on shadow runs.
* The assembly uses early clobber read/write constraints for source, row, destination and position. The eight temporary outputs are early clobbers too. Invariant base, table, end, increment and clip bounds must survive every back edge. HI, LO and memory are clobbered. Noreorder keeps the final halfword store in the branch delay slot on both paths. No next-window load precedes that store. The last calculated addresses are never dereferenced by the loop. The largest rounded valid DMEM output is 3528 samples (7056 bytes). Even at maximum pitch the Q16 total stays below 2^31 and the byte cursor below 65536. The caller must supply valid aligned halfword spans for all taps, history and output. The masks do not validate malformed commands.
* audit.py resolves the actual sRspa and resample_table relocations in each ELF before comparing all 185 instructions. This catches changes to register allocation, offsets and surrounding history work. It is intentionally specific to this compiler and series. The diagnostic generates a local function named fir_pair from the production body for schedule, verify and integrated. The quiet binary contains only aResampleImpl.

## Reproduction

Run from the root with the US revision 1 extraction, PSPDEV, local kcall,
[PCM campaign prerequisites](../audio-assets/README.md), prepared
native-world.pak and census data. The accepted sources come from git archive.
The isolated checkout links local inputs and writes diagnostics below
build/experiments/audio-resampling/tree/build/experiments/audio-assets.
The captures link back to build/experiments/frame-pacing/captures.
Never commit that data, the generated code or the binary outputs.
Reuse the existing tree for analysis. prepare.sh requires a new tree.

```bash
d=build/experiments/audio-resampling
bash experiments/audio-resampling/prepare.sh
(cd "$d/tree" && PYTHONDONTWRITEBYTECODE=1 PCM_ASAN=1 ASAN_OPTIONS=detect_leaks=0 python3 experiments/audio-resampling/check.py --paired)
(cd "$d/tree" && PYTHONDONTWRITEBYTECODE=1 PCM_ASAN=1 ASAN_OPTIONS=detect_leaks=0 python3 experiments/audio-resampling/check.py)
```

The first invocation reproduces the earlier paired experiment. The second
extracts the integrated portable path. Both compare to ecb03064 with a
per-command snapshot wrapper. ASan and UBSan cover stress, ASan covers
the producer. Replay uses the existing shared-library harness. See
check.log and integrated-check.log. Only the PSP binaries run the assembly.

## Graph and transport

The [upstream toolkit](https://github.com/Th6uD1nk/vme2-next-level/tree/f9178abcf9096923ba0361f5f86a5a082928b438)
and its [VADPCM example](https://github.com/Th6uD1nk/vme2-next-level/tree/f9178abcf9096923ba0361f5f86a5a082928b438/samples/cpp/vmegc-vadpcm)
are research inputs. graph.py checks these revisions.

| Repository | Commit |
|---|---|
| vme2-next-level | f9178abcf9096923ba0361f5f86a5a082928b438 |
| me-core-mapper | 0197c99ea581d728188af30ccfd9bb5f7afe6280 |
| me-injected-syscall | 68c95326eb54ea448cfa6e77c209d38584181465 |
| me-vme-samples | 6054db2ce60384f436213cedda4b1456bf8f2595 |

The installed and upstream vme-lib.h both identify as 0xBe7a0005 but
their SHA-256 digests begin b59ec011 and 9efe96b9. Keep the installed
runtime. This Ubuntu amd64 environment already had an i386 runtime.
The optional isolated multilib workaround used GCC 15 development
packages 15.2.0-16ubuntu1 and libc6-dev-i386 2.43-2ubuntu2.8.

```bash
git clone --recursive https://github.com/Th6uD1nk/vme2-next-level.git "$d/toolkit"
git -C "$d/toolkit" checkout --detach f9178abcf9096923ba0361f5f86a5a082928b438
git -C "$d/toolkit" submodule update --init --recursive
mkdir -p "$d/multilib"
(cd "$d/multilib" && apt-get download libc6-dev-i386 lib32stdc++-15-dev lib32gcc-15-dev lib32stdc++6 && for f in *.deb; do dpkg-deb -x "$f" .; done)
(source experiments/audio-resampling/multilib.sh && python3 experiments/audio-resampling/graph.py --run)
sha256sum "$d/images.h"
```

Inspect generic and constant .vmeg.cpp sources, transpiled .cpp, .trace
and .dump files there. After the final 0x40 input transfer retain one
0x18 execution, excluding the compiler reset prologue. The images have
29 and 25 nonzero words of 106. Regeneration matched images.h SHA-256
fcf6f79ea976a6c68bdbfc900d969ebd5f7fd24483dff9cf500e54b03dcb7e0d.
The primary and secondary routing is described in the
[VME report](../../docs/VME.md#single-execution-fir-with-vme2).

Grouped VMEE tests cross lengths 8, 64, 160, 176, 184, 192 with pitches
1, 0x4000, 0x5800, 0x8000, 0x9567, 0xffff and phases 0, 0x4def, 0xffff.
All 108 passed. The physical test uses deterministic **synthetic** input
after a real sampled Bolse job. It crosses lengths and pitches once with
phase dependent on the length then repeats 176 another 19 times.
All 55 probes and 8048 samples passed including guard and history checks.
The 275 separate real-input shadows in this build compare paired C.

transport.h builds one context per call, transposes two 4n halfword
streams for arbitrary pitch or stages n+3 contiguous samples with
immediate coefficients for unit pitch. Two grouped uploads or one
shifted upload target lane offset 128. PE1 writes BASE1 at 1024 or
512 respectively. One grouped readback targets a guarded private
buffer. FirProbe needs 3584 bytes of sample storage plus the image,
serial, alignment and comparison scratch. No additional EDRAM is
allocated. Eight intervals cover context construction through state
reconstruction. Guards and comparison are outside the timed span.
The private reference includes a complete paired scalar operation.

| Outputs | Generic scalar / graph ticks | Unit scalar / graph ticks |
|---:|---:|---:|
| 8 | 634 / 6006 | 596 / 5008 |
| 64 | 3123 / 14518 | 3088 / 7216 |
| 160 | 7428 / 28771 | 7452 / 11254 |
| 176 | 8146 / 31246 | 8043 / 11880 |
| 184 | 8560 / 32186 | 8428 / 12040 |
| 192 | 8821 / 33511 | 8858 / 12502 |

Each non-176 row has five generic examples and one unit example.
The 176 row has 20 and five. Use the complete breakdown in vme.txt.

## Build, capture and analyse

The diagnostic build generator runs on copies in the PCM tree. Keep the
same binary across each prefix. Flags 32, 64, 128 and 256 select candidate,
private comparison, graph probe and alternating job arms respectively.
The final diagnostic reads the startup option directly for fixed arms,
including Sync. Other bits follow the [PCM runner](../audio-assets/README.md).
The integrated build uses the same production function body as the quiet
build. All extra paths and traces are diagnostic only.

```bash
bash experiments/audio-resampling/build.sh
FIR_GRAPH=1 bash experiments/audio-resampling/build.sh graph
FIR_SCHEDULE=1 bash experiments/audio-resampling/build.sh schedule
FIR_VERIFY=1 FIR_SCHEDULE=1 bash experiments/audio-resampling/build.sh verify
FIR_FINAL=1 FIR_SCHEDULE=1 bash experiments/audio-resampling/build.sh integrated
```

With PSPLink running, attach the already shared Type B bus (5-10 here)
and serve the isolated root in another terminal. Keep the same server
throughout. The driver resets after completed captures. The following
labels are the ones used here. On a populated checkout analyse the files
directly or choose fresh labels. The runner refuses existing captures.

```bash
usbipd.exe attach --wsl --busid 5-10
(cd build/experiments/audio-resampling/hostfs && exec usbhostfs_pc)
```

```bash
bash experiments/audio-resampling/run.sh fir firgo-ref:B:0:6144:0 firgo-pair:B:0:6144:32 firgo-pair:A:0:6144:32 firgo-ref:A:0:6144:0
bash experiments/audio-resampling/run.sh graph firgraph-probe:B:0:6144:192
bash experiments/audio-resampling/run.sh schedule firasm-shadow:B:0:6144:64
bash experiments/audio-resampling/run.sh schedule firasm-rotate:B:0:6144:256 firasm-rotate:A:0:6144:256
bash experiments/audio-resampling/run.sh verify firverify-stress:B:0:6144:64
cp build/experiments/audio-resampling/hostfs/fir-verify.txt build/experiments/frame-pacing/captures/firverify-stress/B/
bash experiments/audio-resampling/run.sh schedule firasm-ref:B:0:6144:0 firasm-fixed:B:0:6144:32
bash experiments/audio-resampling/run.sh integrated firfinal-private:B:0:6144:64 firfinal-rotate:B:0:6144:256 firfinal-meteo:B:101:6144:32 firfinal-zoness:B:108:6144:32 firfinal-switch:B:0:6144:36 firfinal-transition:B:0:6144:48 firfinal-sync:B1:0:6144:32 firfinal-scalar:B:0:6144:34
```

The final wrapper reported a shell error after its child finished all
eight captures because the wrapper length changed while running. The
child had already printed the final guard result. Rechecked the wrapper
with no fixture arguments and independently revalidated every saved trace.
No post-run change to a PRX or trace was needed.

Event 30 marks ME submission preparation, 23 starts a wait, 31/32 record
completed work, 34 counts hardware output and 44 measures Sync. The
window can cut a wait in half. Event 40 carries serial, maximum envelope
ownership and selected arm. Events 50/51 record sampled FIR parameters
and comparison counts. Events 52–54 carry graph intervals and status.
Reconstruct rows and strides offline. Check totals against event 33.
Use results.py here to split rotations. The PCM report pools rotating
jobs and is useful for whole-window counters, fixed runs and presentation.
Ignore its automatic matches across unlike labels.

```bash
d=build/experiments/audio-resampling
python3 experiments/audio-resampling/census.py firgo-{ref,pair}/{A,B} >"$d/census.txt"
python3 experiments/audio-resampling/census.py firasm-rotate/{A,B} firasm-shadow/B firverify-stress/B firfinal-private/B firfinal-rotate/B >"$d/schedule-census.txt"
python3 experiments/audio-resampling/census.py firfinal-{private,rotate,meteo,zoness,switch,transition,scalar}/B >"$d/final-census.txt"
python3 experiments/audio-resampling/results.py firgo-{ref,pair}/{A,B} firasm-rotate/{A,B} firasm-{ref,fixed,shadow}/B firgraph-probe/B firverify-stress/B firfinal-{private,rotate,meteo,zoness,switch,transition,scalar}/B firfinal-sync/B1 >"$d/results.txt"
(cd "$d/tree" && export PYTHONDONTWRITEBYTECODE=1 && for prefix in firgo firasm firgraph firverify firfinal; do python3 experiments/audio-assets/results.py "$prefix"; done)
```

## Manual release

Build the unified quiet target with the campaign package, check the
binary and launch each backend using the PRX verified inside the EBOOT.
Release smoke needs the same HostFS server and fresh release folders.
The previously accepted audio-assets build stays in its own directory.

```bash
bash experiments/audio-resampling/quiet.sh
python3 experiments/audio-resampling/audit.py
(cd build/psp/audio-assets && sha256sum -c sha256.txt)
(cd build/psp/audio-resampling && sha256sum -c sha256.txt)
bash experiments/audio-assets/smoke.sh --resampling
```
