# PSP campaign audio census

Run commands from the repository root with the usual extracted US assets and PSPDEV. See [measurements](../../docs/ME.md) for interpretation.
The original source is read from git at 51ed6b08. All builds share manual-gen, so build sequentially. The campaign build has its own output directory. The diagnostics reuse one incremental build directory.
Archive the PBP, PRX, kcall and package report before changing variants.

The original package commands below are historical. Keep the existing
scalar and compact directories intact. For current builds use the
[separate lifecycle package](#lifecycle-and-quiet-successor).

## Host and build commands

```sh
ASAN_OPTIONS=detect_leaks=0 python3 experiments/audio-capacity/check.py
python3 tests/psp/test_audio_modes.py
sh tests/psp/run_frame_pacing.sh
export PSPLINK_HOSTFS=build/experiments/audio-optimisation/hostfs
export PACE_BUILD=build/experiments/audio-optimisation/diagnostic
mkdir -p "$PSPLINK_HOSTFS"
AUDIO_TRIAL=original bash experiments/audio-capacity/build.sh assets
```

The assets argument regenerates the campaign archive and builds the base fixture before adding probes. Omit it when reusing the current archive.
The four-way trial uses the production predictor and the archived experimental stereo patch. The production diagnostic keeps task probes,
uses the selected mixer without the comparison selector and samples opcode cost on every seventeenth job. The quiet release contains none of these hooks.

## PSPLink

```sh
usbipd.exe list
usbipd.exe attach --wsl --busid 5-10
(cd "$PSPLINK_HOSTFS" && usbhostfs_pc)
```

Use the connected Type B bus ID. If it is unshared, bind that ID once from elevated Windows. The original bus was 8-2, followed by 5-10 after
a cable and port change. Use another terminal with the exports above for launch. The runner uses a new directory per label and mode. Leave controls
neutral. Reset and reattach **between** launches when WSL releases the device. An example sequence follows.

```sh
bash experiments/frame-pacing/run.sh audio-base A
timeout 5 pspsh -e reset
sleep 4
usbipd.exe attach --wsl --busid 5-10
sleep 2
bash experiments/frame-pacing/run.sh audio-base B
```

| Build command | Label | Modes in run order |
| --- | --- | --- |
| `AUDIO_TRIAL=original bash experiments/audio-capacity/build.sh` | audio-base | A B O M |
| `bash experiments/audio-capacity/build.sh` | audio-compare | B A |
| `AUDIO_TRIAL=predictor bash experiments/audio-capacity/build.sh` | audio-final | B B2 B1 B3 A |
| `AUDIO_TRIAL=ranges bash experiments/audio-capacity/build.sh` | audio-ranges | B A |
| `AUDIO_TRIAL=production bash experiments/audio-capacity/build.sh` | audio-selected | B A |

The audio-final capture used production before adding the state table.
The predictor mode recreates that configuration. For exact binary replay, set PACE_BUILD to the archived directory under build/experiments/audio-optimisation.
In table order these are baseline, compare, selected, ranges and diagnostic. Check the PRX against the capture's sha256.txt before running.

A is Aquas, B Bolse, M Meteo, O Meteo Off. For predictor and production only, B2 adds 166,000 ME Count ticks before input invalidation in every
task, B1 selects Sync and Accurate, B3 selects Off. The other modes use Fast and normal Async unless marked Off. Check the completion metadata,
as the runner records the initial settings file before the boot override. B2 charges delay to the input bucket. Wait until the done file is complete
before resetting. The end-of-window export can interrupt gameplay.

## Analysis and release

```sh
root=build/experiments/frame-pacing/captures
python3 experiments/audio-capacity/report.py "$root"/audio-base/{A,B,M,O}
python3 experiments/audio-capacity/report.py "$root"/audio-compare/{A,B}
python3 experiments/audio-capacity/report.py "$root"/audio-final/{A,B,B1,B2,B3}
python3 experiments/audio-capacity/report.py "$root"/audio-ranges/{A,B}
python3 experiments/audio-capacity/report.py "$root"/audio-recovered/A "$root"/audio-selected/B
python3 experiments/frame-pacing/report.py --csv "$root"/audio-final/{A,B}
python3 experiments/frame-pacing/report.py "$root"/audio-{base,compare,final,ranges}/{A,B} "$root"/audio-recovered/A "$root"/audio-selected/B
make -j$(nproc) psp
NATIVE_CORNERIA_CAPTURE=0 NATIVE_WORLD_CENSUS=0 NATIVE_FRAME_PACING=0 PSP_FPS_OVERLAY=0 bash experiments/native-bolse/build-manual.sh
python3 experiments/audio-capacity/package.py
(cd build/psp/audio-optimisation && sha256sum -c sha256.txt)
```

The ordinary make command checks unified GU and PSPGL. The last three commands produce and verify the quiet GU native campaign. Use its EBOOT
and kcall together. The checker verifies the executable, all 17 package entries, the native payload and instrumentation flags. Keep the saved
reference in build/experiments/audio-optimisation/reference untouched.

## Trace keys

Records extend the frame-pacing fixture's seven little-endian words. The first two are low system time in microseconds and event number.
Each row below describes the remaining five. Counters wrap at 32 bits.

| Event | Payload |
| --- | --- |
| 29 | Synthesis elapsed µs, command count, frames, rate, audio mode |
| 30 | Range scan µs, publish µs, input and output range counts, overflow bits |
| 31 | CPU publication timestamp, ME start Count, input, interpreter and exit ticks |
| 32 | Return invalidation µs, sampled flag, commands, job serial, probe round trip |
| 33 | Opcode, calls, work, ticks, job serial. Opcode 31 is a summary with segment count, maximum envelopes and segments with at least 16 |
| 34 | Output cache µs, queue depth including playing block, cumulative empty returns, errors and rejects |
| 35 | PCM scan µs, frames, nonzero count, peak, arm. Absent in production diagnostic |
| 36 | Arm, cumulative decode checks, envelope checks, mismatched words, serial |
| 37 | Sequencing and sample snapshot µs, command generation including reverb µs, command count, two reserved fields |
| 38 | Range selector, discovery µs, writeback µs, command count, zero-based job serial |

Work is defined by psp_audio_profile_command_work. ADPCM and buffer transfers count bytes, resampling and envelope count samples. The worker
exports its result through the uncached mailbox. The CPU records rows 31–33 and 36 after completion. For overlap use the embedded publication timestamp and calibrated service duration.
The event timestamp itself is a later observation.

## Recovery and comparison

The first audio-selected/A launch was interrupted before export. Keep it
as launch evidence. Use the completed replacement audio-recovered/A for
the two analysis commands above in place of audio-selected/A. Only the
capture name changed. Compare the three hashes before combining reports.
The recovery command used the exports above and a clean PSPLink session.

```sh
bash experiments/frame-pacing/run.sh audio-recovered A
cmp "$root"/audio-{selected,recovered}/sha256.txt
python3 experiments/audio-capacity/report.py "$root"/audio-recovered/A "$root"/audio-selected/B
python3 experiments/audio-capacity/consolidate.py "$root"/audio-{base,compare,final,ranges,recovered}/A
python3 experiments/audio-capacity/consolidate.py "$root"/audio-{base,selected}/B
python3 experiments/frame-pacing/report.py "$root"/{controls,audio-base,audio-compare,audio-final,audio-ranges,audio-recovered}/A "$root"/audio-selected/B
for variant in baseline compare selected ranges diagnostic; do
    psp-readelf -SW build/experiments/audio-optimisation/$variant/starfox64.psp.prx | grep -E ' (\.text |\.bss |\.data )'
done
(cd build/experiments/audio-optimisation/reference && sha256sum -c sha256.txt)
```

The two lines per comparison cover all matched fresh frames and then
those without sampled ME overlap in either trace. Producer time counts
intersections with space-return to wait-entry and ME result event to
space-request. These wall brackets include preemption and omit some
completion work. ME intersections start at publication using the calibrated
331.36 ticks/µs. Neither estimates bus occupancy. Arm association uses
the publication closest to frame entry, excluding sampled jobs and frames
overlapping them. It is a check for large effects, not a randomised graphics
trial. Prep sums mean synthesis, range discovery, writeback, return
invalidation and PCM inspection where present. It excludes blocking,
output-thread work and general queue bookkeeping.

For the rejected stereo trial, the default compare build applies
`mixer.patch` only to a temporary source. Use the four arm report above.
For the failed counter layout, inspect the archived `rejected-lines` PRX
and `audio-ab/B` trace. The following report should fail the output check.
The loose current-copy.c is a later intermediate, not the failed source.

```sh
python3 experiments/audio-capacity/report.py "$root"/audio-ab/B
```

For release validation, confirm the verified pair boots from Memory Stick,
listen for clipping and gaps through scene changes, toggle Off, Sync and
Async, and compare Accurate and Fast in Aquas and Bolse. Check suspend
and resume separately from PSPLink resets.

## Quiet HostFS smoke

After packaging, stage the exact embedded executable beside the PBP and
helper. Use the same reset and attach sequence as above between sessions.

```sh
app=build/experiments/audio-optimisation/hostfs/quiet
mkdir -p "$app"
cp build/psp/audio-optimisation/{EBOOT.PBP,kcall.prx} build/experiments/native-bolse/manual/starfox64.psp.prx "$app/"
printf '%s\n' version=2 graphics_backend=gu graphics_quality=fast audio_mode=async ge_lighting=powered ge_side_clip=off ge_persistent_vertices=on > "$app/sf64-settings.cfg"
timeout 15 pspsh -e './quiet/starfox64.psp.prx'
sleep 12
timeout 8 pspsh -e 'scrshot host0:/quiet/boot.bmp'
timeout 5 pspsh -e modlist
```

## Lifecycle and quiet successor

Use the [VME guide](../vme-agu/README.md#corrected-fir-staged-wet-sums-and-residual-capture)
for the corrected paired runs, HostFS and bus checks. Preserve the
per-variant PRX, generated sources and matching helper. The local
evidence directory is build/experiments/audio-lifecycle. The host
fixture in this directory travels with the research sources.

```bash
d=build/experiments/audio-lifecycle
mkdir -p "$d"
ASAN_OPTIONS=detect_leaks=0 python3 experiments/audio-capacity/check.py
python3 experiments/audio-capacity/test_audio_modes.py
python3 tests/psp/test_audio_modes.py
sh tests/psp/run_frame_pacing.sh
make -j$(nproc) psp > "$d/unified-final.log" 2>&1
make -j$(nproc) PSP_VME=1 BUILD_DIR="$d/legacy" "$d/legacy/src/psp/audio_me.o" "$d/legacy/src/psp/audio_mixer.o" > "$d/legacy-final.log" 2>&1
```

The legacy objects are a compile check only. The physical lifecycle
run below used the previous three-pass compact schedule. Its source
and PRX are preserved under build/experiments/vme-agu/lifecycle.
The current generator uses the two-pass worker. Use a fresh label
when repeating. This exits only after synchronized output writeback
at job 100. Do not induce a real stall.

```bash
bash experiments/vme-agu/census.sh lifecycle
export PSPLINK_HOSTFS=$PWD/build/experiments/audio-lifecycle/hostfs2
echo '640 1' > "$PSPLINK_HOSTFS/agu-trial.txt"
PACE_BUILD=build/experiments/vme-agu/lifecycle bash experiments/frame-pacing/run.sh me-exit B
python3 experiments/vme-agu/check_lifecycle.py build/experiments/frame-pacing/captures/me-exit/B
echo '640 0' > "$PSPLINK_HOSTFS/agu-trial.txt"
```

Build and package sequentially. The checker reads the just-generated
archive and verifies the embedded PRX and diagnostic exclusions.

```bash
NATIVE_MANUAL_BUILD_DIR=build/experiments/audio-lifecycle/quiet NATIVE_CORNERIA_CAPTURE=0 NATIVE_WORLD_CENSUS=0 NATIVE_FRAME_PACING=0 PSP_FPS_OVERLAY=0 bash experiments/native-bolse/build-manual.sh > "$d/quiet.log" 2>&1
python3 experiments/audio-capacity/package.py --lifecycle
for p in build/psp/audio-{compact,optimisation,lifecycle} build/experiments/audio-optimisation/reference; do
    (cd "$p" && sha256sum -c sha256.txt)
done
app=build/experiments/audio-lifecycle/hostfs2/release
mkdir -p "$app"
cp build/psp/audio-lifecycle/{EBOOT.PBP,kcall.prx} build/experiments/audio-lifecycle/quiet/starfox64.psp.prx "$app/"
printf '%s\n' version=2 graphics_backend=gu graphics_quality=fast audio_mode=async > "$app/sf64-settings.cfg"
```

On a fresh checked connection with HostFS serving the parent directory
of release, the final launch commands were

```bash
timeout 15 pspsh -e './release/starfox64.psp.prx' > "$d/launch.log" 2>&1
sleep 12
timeout 5 pspsh -e modlist > "$d/modules.log"
timeout 8 pspsh -e 'scrshot host0:/release/combined.bmp'
timeout 8 pspsh -e 'scrshot host0:/release/intro.bmp'
timeout 5 pspsh -e reset; sleep 4; usbipd.exe list
```

On Memory Stick use build/psp/audio-lifecycle/EBOOT.PBP beside
build/psp/audio-lifecycle/kcall.prx. Check menu, normal play, music,
radio, effects, transitions across Async/Sync/Off and return to Async.
Keep the overlay off. Check suspend separately after a drained Off
transition. Restart on a failure. HostFS did not test these steps.
