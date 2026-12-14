# Compact envelope experiment

Research on one T2 PSP with the installed PSPDEV custom core. See
[the notebook](../../docs/VME.md#address-generator-checkpoint-on-audio-optimisation)
for the source pins, exact configurations, failures and limitations.
Nothing in this directory is part of the production build. Use a fresh
PSPLink session and a dedicated HostFS directory. Standalone probes
own the ME and all VME rings exclusively. Never run on an emulator,
a different core or concurrently with the game. Keep the known good
campaign package and its matching helper in place.

## Host and recovery

Commands below run from the project root in WSL. The bus ID here was
5-10. Launch PSPLink first. Skip attach if already attached.

```bash
usbipd.exe list
usbipd.exe attach --wsl --busid 5-10
d=build/experiments/vme-agu
mkdir -p "$d/hostfs"
export PSPLINK_HOSTFS=$PWD/$d/hostfs
(cd "$PSPLINK_HOSTFS" && usbhostfs_pc)
```

Leave that terminal running. Set the same d and PSPLINK_HOSTFS in
the second terminal. Before each new PRX confirm the module list has
USBHostFS and no previous experiment. Between PRXs and after any failure
stop issuing work, preserve the request, reply, logs, PRX and hashes.
Reset once and check for a clean reconnect. The reset command can
time out when USB disconnects. If the device stays unresponsive, stop
and recover it manually. Never automatically retry a failed request.

```bash
timeout 5 pspsh -e reset
sleep 3
usbipd.exe attach --wsl --busid 5-10
timeout 5 pspsh -e modlist
```

## Standalone probe

```bash
bash experiments/vme-agu/build.sh
timeout 6 pspsh -e './probe.prx'
od -An -tx4 "$d/hostfs/ready.bin"
python3 experiments/vme-agu/run.py --bank 0
python3 experiments/vme-agu/run.py --bank 1
python3 experiments/vme-agu/run.py --bank 2
python3 experiments/vme-agu/run.py --bank 3
python3 experiments/vme-agu/run.py --bank 2 --vector 1
python3 experiments/vme-agu/run.py --bank 2 --vector 2
python3 experiments/vme-agu/run.py --bank 2 --vector 3
```

Check a fresh ready nonce, devkit 06060110, table 2 and clocks 333/166.
Issue **one line at a time**. Check status and guards after every reply.
Bank 0 reads ring order, 1 scatters words, 2 gathers words and 3 scatters
halfwords. A linear output is expected only after gather. Inspect archived
responses with `python3 experiments/vme-agu/run.py --read PATH.out`.
The ME limits each wait to 8192 polls and a Count deadline. The standalone
Allegrex supervisor has a 250 ms job deadline. A failing request stops
the session. Avoid zero steps, experimental formats, concurrent ring
writes and wrapping placements recorded in the notebook.

## ABI census and crossover

The native fixture generators share manual-gen with other diagnostics.
Do not run two generators at once. The capture script writes to the
HostFS copy only. Use unused labels and reset between A and B here and
below. The long Aquas lead-in takes about 200 seconds.

```bash
export PACE_BUILD=build/experiments/vme-agu/census
root=build/experiments/frame-pacing/captures
bash experiments/vme-agu/census.sh
bash experiments/frame-pacing/run.sh agu-census A
bash experiments/frame-pacing/run.sh agu-census B
python3 experiments/vme-agu/workload.py "$root"/agu-census/{A,B}
python3 experiments/vme-agu/phases.py "$root"/agu-census/{A,B}
bash experiments/vme-agu/build.sh envelope
timeout 6 pspsh -e './probe.prx'
od -An -tx4 "$d/hostfs/ready.bin"
python3 experiments/vme-agu/run.py --envelope
python3 experiments/vme-agu/run.py --envelope --voices 8 --seed 8
python3 experiments/vme-agu/run.py --envelope --voices 8 --seed 8 --overlap 1
python3 experiments/vme-agu/run.py --envelope --voices 8 --seed 8 --overlap 2
python3 experiments/vme-agu/run.py --envelope --voices 8 --seed 8 --flags 2
```

The ABI census stores two commands per event 39 on sampled jobs. It
substitutes input byte count and incoming phase for each resample state
pointer. The sweep builds a classification prefix from the longest
observed group, removes external pointers and never executes those
commands. It extracts the scalar envelope from the checkout. The probe
generates input separately for each run. After the five commands above,
repeat requests 4, 3 and 2 in that order. Then issue the following
command individually for v in 1, 2, 4, 8, 16, 17, 18, 24 at each of
n = 176, 160, 192, in that order. For n = 176 use f = 0 and s = 201+v.
Otherwise use f = 2 and s = n+v. A session is capped at 32 requests.

```bash
python3 experiments/vme-agu/run.py --envelope --voices "$v" --length "$n" --flags "$f" --seed "$s"
```

For the independent staging check use `--voices 8 --seed 8 --dma 1`
in a fresh session. Overlap 1 and 2 now both use ME-local next gains,
sequential and overlapping respectively. Session 0235d229 request 10
used the retired unsafe ring writer. Do not reproduce it.

[Measurements](measurements.txt) use unsigned decimal words for request
and result, in declaration order from [probe.c](probe.c) excluding
the result arrays. Timings are Count ticks. Context records hold an ID,
a pass number starting from zero and all nonzero register words. The
word count is 106 per pass. The last envelope request word is reserved.
The first session's bank 2 request 03 also includes the full vector.
Archive each session's nonce-prefixed files with its PRX, build hashes
and ready.bin before changing probes.

```bash
python3 experiments/vme-agu/evidence.py "$d"/{transpose,first-env,sweep}
```

## Matched live controls

```bash
bash experiments/vme-agu/census.sh live
export PACE_BUILD=build/experiments/vme-agu/census
echo '640 1' > "$PSPLINK_HOSTFS/agu-trial.txt"
bash experiments/frame-pacing/run.sh agu-levels B
bash experiments/frame-pacing/run.sh agu-levels A
echo '0 0' > "$PSPLINK_HOSTFS/agu-trial.txt"
bash experiments/frame-pacing/run.sh agu-scalar A
bash experiments/frame-pacing/run.sh agu-scalar B
python3 experiments/vme-agu/results.py "$root"/agu-{scalar,levels}/{A,B}
python3 experiments/vme-agu/capacity.py "$d"/reports/agu-{scalar,levels}/{A,B}
python3 experiments/frame-pacing/report.py "$d"/reports/agu-{scalar,levels}/{A,B}
```

Reset between launches as above. Compare PRX and helper hashes across
labels. Limit zero keeps the original scalar interpreter. Arm 1 times
real output with the first three and every seventeenth job checked
against scalar. Arm 0 alternates, 2 checks every admitted job. Event 39
holds arm, failure, groups, voices and longest individual operation.
Event 40 holds active settings, serial and longest group in ticks.
Event 41 stores total and active note counts per player in high and
low halves and the two player fade scales times 1024. The filtered
copies retain the original timing and queue events. Older agu-paired
and agu-shadow runs lacked the post-fade reset and event 41.

```bash
bash experiments/vme-agu/census.sh qualify
export PACE_BUILD=build/experiments/vme-agu/qualify
echo '640 2' > "$PSPLINK_HOSTFS/agu-trial.txt"
bash experiments/frame-pacing/run.sh agu-long A
python3 experiments/vme-agu/results.py "$root"/agu-long/A
```

Extended shadow arm also checks startup through serial 16000. Event
42 gives cumulative jobs, groups, voices, longest hold and failure.
Output remains scalar. Check all records before another run.

## Offline VMEG inspection

```bash
git clone https://github.com/Th6uD1nk/vme2-next-level /tmp/sf-vme2
git -C /tmp/sf-vme2 checkout --detach 579784015203a16e72c3acc80192b1054e71ec67
git -C /tmp/sf-vme2 submodule update --init me-core-mapper
bash experiments/vme-agu/audit.sh /tmp/sf-vme2
```

Inspect generated.c and audit.txt in the experiment build directory.
The unbound TOP0 warning is expected. The audit ELF has no entry
environment, deadline or hardware guards. Never launch it on PSP.

## Rollback and handovers

```bash
bash experiments/vme-agu/census.sh stress
export PACE_BUILD=build/experiments/vme-agu/stress
echo '640 2' > "$PSPLINK_HOSTFS/agu-trial.txt"
bash experiments/frame-pacing/run.sh agu-stress B
python3 experiments/vme-agu/check_stress.py "$root"/agu-stress/B
```

This separate PRX requests Sync and Off during the lead-in, switches to
222/111 while Off and restores 333/166 before resuming Async. Verify
five observed phases. It uses checked groups until window job 100,
then timed output. At job 250 or later the first group of at least
four voices reports a synthetic failure after all four gathers but
before publication. Error 12 means scalar replay matched the four
results. Error 13 or any other error means stop. The rest of the
worker lifetime must have no further VME completions.

## Analysis and build checks

```bash
python3 experiments/vme-agu/matched.py build/experiments/frame-pacing/captures
python3 tests/psp/test_audio_modes.py
sh tests/psp/run_frame_pacing.sh
make -j$(nproc) psp
(cd build/psp/audio-optimisation && sha256sum -c sha256.txt)
(cd build/experiments/audio-optimisation/reference && sha256sum -c sha256.txt)
```

## Integrated release gate

The compact packaging commands below refer to the archived checkpoint.
Do not overwrite that reference with the current worker. Follow the
[lifecycle build](../audio-capacity/README.md#lifecycle-and-quiet-successor)
for the current source.

The original probe PRX and all three pre-integration programs are
archived locally in compact-reference.tar.gz and qualification.tar.gz
under the experiment build directory. Use the integrated generator
for a check of the shipping interpreter. Its extra counters are in
generated copies only. Max hold and single-operation fields are not
instrumented in this variant. The periodic replay comparison excludes
the expensive shadow samples from service estimates.

```bash
bash experiments/vme-agu/census.sh integrated
export PACE_BUILD=build/experiments/vme-agu/integrated
echo '640 0' > "$PSPLINK_HOSTFS/agu-trial.txt"
bash experiments/frame-pacing/run.sh agu-integrated B
python3 experiments/vme-agu/results.py "$root"/agu-integrated/B
NATIVE_MANUAL_BUILD_DIR=build/experiments/vme-agu/quiet NATIVE_CORNERIA_CAPTURE=0 NATIVE_WORLD_CENSUS=0 NATIVE_FRAME_PACING=0 PSP_FPS_OVERLAY=0 bash experiments/native-bolse/build-manual.sh
python3 experiments/audio-capacity/package.py --compact
(cd build/psp/audio-compact && sha256sum -c sha256.txt)
```

For the integrated Aquas gate run the same command with A after a reset.
The host test substitutes a failed or out-of-bounds DMA on each channel
and exercises classifier barriers. It leaves the PSP untouched.

```bash
python3 experiments/vme-agu/test_audio_envelope.py
python3 experiments/vme-agu/results.py "$root"/agu-integrated/{A,B}
python3 experiments/vme-agu/capacity.py "$d"/reports/agu-integrated/{A,B}
for mode in sync async; do
    app=$d/hostfs/compact-$mode
    mkdir -p "$app"
    cp build/psp/audio-compact/{EBOOT.PBP,kcall.prx} "$d"/quiet/starfox64.psp.prx "$app/"
    printf '%s\n' version=2 graphics_backend=gu graphics_quality=fast "audio_mode=$mode" > "$app/sf64-settings.cfg"
done
```

For each of sync and async with a fresh PSPLink connection use the
commands below. Set mode explicitly before each launch.

```bash
timeout 15 pspsh -e "./compact-$mode/starfox64.psp.prx"
sleep 12
timeout 5 pspsh -e modlist
timeout 8 pspsh -e "scrshot host0:/compact-$mode/boot.bmp"
```

The embedded PRX beside the verified PBP exercises HostFS launch only.
For Memory Stick testing use the quiet pair in build/psp/audio-compact.
Check normal boot, mute in Off, music, radio and effects in Sync and
Async, transitions into a second level, then suspend and resume.
Switch clocks with audio Off and resume at 333/166 for acceleration.

## Corrected FIR, staged wet sums and residual capture

See [PROGRESS.md](PROGRESS.md), [VME](../../docs/VME.md) and
[ME](../../docs/ME.md). Use the same physical profile, quiet GU Fast
campaign with pacing enabled only in the diagnostic. A and B restore
SFX and voice playback. Event 41 checks nonzero players. Run from root.
Build one variant at a time because manual-gen is shared. The three
research generators load the archived three-pass image from git at
9f7b2228. The integrated and lifecycle modes use the current header.
Generated copies and logs in build are local evidence.

```bash
d=build/experiments/audio-lifecycle
mkdir -p "$d/hostfs2"
for variant in fir wet residual; do
    bash experiments/vme-agu/census.sh "$variant" > "$d/$variant.log" 2>&1 || break
    cp build/experiments/native-bolse/manual-gen/{audio_me,audio_mixer,audio_thread,audio_synthesis,renderer_bridge,fox_game}.c "build/experiments/vme-agu/$variant/"
done
ASAN_OPTIONS=detect_leaks=0 python3 experiments/vme-agu/test_fir.py
python3 experiments/vme-agu/check_split.py
python3 experiments/vme-agu/check_wet.py
python3 experiments/vme-agu/test_audio_envelope.py
sha256sum "$PSPDEV"/psp/{include/me-core-mapper/vme-lib.h,lib/libme-core*.a}
export PSPLINK_HOSTFS=$PWD/$d/hostfs2
printf '640 0\n' > "$PSPLINK_HOSTFS/agu-trial.txt"
(cd "$PSPLINK_HOSTFS" && usbhostfs_pc > ../usb2.log 2>&1)
```

In a second shell export the same HostFS path. Query usbipd.exe list
before each attach. The observed Shared Type B was 5-10. Substitute the
current Type B ID. Skip attachment if already attached. Check USBHostFS
and absence of game/helper. Between runs issue the reset below, wait
for reconnection, query and reattach. Stop at missing completion, bad
guards, invalid audio or a hardware error. Keep distinct capture labels.

```bash
export PSPLINK_HOSTFS=$PWD/build/experiments/audio-lifecycle/hostfs2
usbipd.exe list
usbipd.exe attach --wsl --busid 5-10
timeout 5 pspsh -e modlist | grep -Ei "USBHostFS|Star Fox|kcall|probe|error|connect"
PACE_BUILD=build/experiments/vme-agu/fir bash experiments/frame-pacing/run.sh fir-stream B
timeout 5 pspsh -e reset; sleep 4; usbipd.exe list
```

The remaining independent launches and reports were as follows.
Recheck the device between each. Use the same binary for both scenes.
The successful FIR rebuild log is fir2.log.

```bash
PACE_BUILD=build/experiments/vme-agu/fir bash experiments/frame-pacing/run.sh fir-stream A
PACE_BUILD=build/experiments/vme-agu/wet bash experiments/frame-pacing/run.sh wet-stream B
PACE_BUILD=build/experiments/vme-agu/wet bash experiments/frame-pacing/run.sh wet-stream A
PACE_BUILD=build/experiments/vme-agu/residual bash experiments/frame-pacing/run.sh residual B
PACE_BUILD=build/experiments/vme-agu/residual bash experiments/frame-pacing/run.sh residual A
python3 experiments/vme-agu/fir_report.py build/experiments/frame-pacing/captures/fir-stream/{A,B}
python3 experiments/vme-agu/service.py build/experiments/frame-pacing/captures/wet-stream/{A,B}
python3 experiments/vme-agu/residual_report.py build/experiments/frame-pacing/captures/residual/{A,B}
```

For wet and residual use 640 0 to rotate per job, or 640 1/2/3 for
reference, staged full or patched. In residual, event 32 field two
marks 0 clean, 1 replay, 2 sampled opcode and VME costs, 3 separate
predictor feedback and six-plane work. First six and every 29th replay,
otherwise every 11th samples and every 23rd tries overlap. Event 33
uses slots 27–30 for preparation/program/trigger, gather/DMA/trials,
busy pairs/ticks/mask checksum and predictor ticks. Check masks from
the independently generated integer planes. A trigger interval includes
polling, barriers and acknowledgement. Slots 0–26 are ABI opcodes.
Event 40 hold in residual ends after copyback on timing jobs, omitted
on replay. The earlier wet capture ended at neutral restore.
Events 46–49 in fir-stream cover schedules and out-of-band captured
comparisons. FIR arm 2 is a shadow. Exclude all checks from clean means.
