# Audio asset experiments

Read [the architecture and results](../../docs/audio-assets.md), [audio capacity](../audio-capacity/README.md) and [the VME experiment](../vme-agu/README.md). Run from the repository root with the usual extracted US revision 1 files, PSPDEV, Python 3 and a little-endian Linux host with cc. No Python packages are needed. All audio, binaries, raw profiles, CSVs and listening files stay in ignored build directories. Keep earlier captures and builds in place. Use a fresh checkout for a complete regeneration.

## Build and manual acceptance

The ordinary production build needs only the checked-in policy and the extracted banks. No profiles, VAG encoder, asset package or host reference is needed. The following isolated stock builds avoid replacing other releases.

```bash
d=build/experiments/audio-assets
mkdir -p "$d"
make -j12 PSP_GFX_BACKEND=unified BUILD_DIR=$d/unified psp
make -j12 PSP_GFX_BACKEND=pspgl BUILD_DIR=$d/pspgl psp
```

The campaign build also needs the existing native world inventory and package. If starting without the latter, use the native campaign generator after preparing its inventory. The build scripts share manual-gen, so run them sequentially.

```bash
NATIVE_MANUAL_BUILD_DIR=$d/package-seed PSP_FPS_OVERLAY=0 bash experiments/native-bolse/build-manual.sh
bash experiments/audio-assets/quiet.sh
(cd build/psp/audio-assets && sha256sum -c sha256.txt)
```

The seed step can be skipped with a prepared manual-gen/native-world.pak. The quiet script regenerates production hooks, builds both backends with the world PSAR, verifies the embedded PRX, package signature, helper hash, feature flags and absence of probe symbols, then stages build/psp/audio-assets/EBOOT.PBP and kcall.prx. It replaces that destination. Use a fresh checkout for a rebuild and preserve the [accepted pair](../../docs/audio-assets.md#release-and-scope). Copy the pair together to a fresh game folder. No sf64.pcm is needed.

* Boot from cold. Listen for missing attacks, clicks, speech truncation and sustained loops through title, options and gameplay.
* Play Aquas, Bolse and another mission through a transition. Exercise radio over effects and music, pause and resume, then Off, Sync and Async during busy sound.
* Restart with PSPGL and GU, test Fast and Accurate, and confirm exit to XMB. Check Versus with peers separately. Try actual low-memory hardware before making hardware-specific claims.

## Host reference and regression tests

Use the first three commands only to generate new local research artifacts. The converter writes the archived linear reference, VAG banks, directory and comparison package. The policy generator only writes build/experiments/audio-assets/priority.txt. Review the diff before copying a new policy into src/psp. The game generator independently checks hashes, ranges, books, predictor indices and tier bounds.

```bash
python3 experiments/audio-assets/banks.py
python3 experiments/audio-assets/convert.py
python3 experiments/audio-assets/quality.py
python3 experiments/audio-assets/decoder.py
python3 experiments/audio-assets/producer.py
PCM_ASAN=1 ASAN_OPTIONS=detect_leaks=0 python3 experiments/audio-assets/producer.py
ASAN_OPTIONS=detect_leaks=0 python3 experiments/audio-capacity/check.py
python3 experiments/audio-capacity/test_audio_modes.py
python3 tests/psp/test_audio_modes.py
sh tests/psp/run_frame_pacing.sh
python3 experiments/vme-agu/test_audio_envelope.py
```

The host compiler uses non-PIE storage for command addresses. The producer uses the actual production functions and scalar mixer, with substitutes for bank DMA and lookup. The cache fixture separately runs the real allocator and binary search against a bounded test heap. The replay fixture translates recorded PSP addresses and substitutes decoded input. Keep all three checks. For host-only work without profiles, an existing all.pcm and offsets.txt are sufficient for the producer.

## PSPLink and campaign census

Start with Type B in PSPLink and inspect the current USB device. Use the actual shared bus reported by usbipd on WSL. Skip attachment when already attached. Start USBHostFS in the indicated directory and leave it running in its own terminal. Do not start a second server.

```bash
usbipd.exe list
bus=$(usbipd.exe list | awk '/054c:01c9.*PSP Type B.*Shared/ {print $1}')
if [[ $bus =~ ^[0-9]+-[0-9]+$ ]]; then usbipd.exe attach --wsl --busid "$bus"; fi
lsusb | grep 054c:01c9
mkdir -p build/experiments/audio-assets/qualification
(cd build/experiments/audio-assets/qualification && usbhostfs_pc)
```

In a second terminal use a fresh PSPLink shell or a completed capture. The runner resets the previous game between successful launches, queries attachment again, saves meminfo 2, deploys the isolated PRX, PSAR and matching helper, then verifies each capture. It refuses to overwrite a scene directory. Inspect failures before resuming with new labels. A file named pause-audio-assets under the captures root stops the series after the current verified window.

```bash
pspsh -e modlist
bash experiments/audio-assets/build.sh census
bash experiments/audio-assets/run.sh census assets-census:A:0 assets-census:B:0
bash experiments/audio-assets/build.sh campaign
bash experiments/audio-assets/run.sh campaign pcm-corneria:B:100 pcm-meteo:B:101 pcm-zoness:B:108 pcm-titania:B:112 pcm-venom:B:119 pcm-andross:B:109 pcm-title:B:120 pcm-menu:B:121 pcm-ending:B:122
python3 experiments/audio-assets/rank.py
python3 experiments/audio-assets/policy.py
diff -u src/psp/audio_priority.txt build/experiments/audio-assets/priority.txt
python3 experiments/audio-assets/cache.py
python3 experiments/audio-assets/replay.py A B ../pcm-{corneria,meteo,zoness,titania,venom,andross,title,menu,ending}/B
```

The labels above are the inputs used by the analysis scripts. Reuse existing raw captures for an exact regeneration. Timing variation in new runs can change the policy. The campaign selector adds 100 to the level number for ticks 480–624. Selectors 120–122 instead capture title, options and ending entry at system ticks 330–494. Selector 123 exercises a local two-slot Versus setup in a separate validation window. These windows are short. Music alone in a title window does not qualify as a three-source workload.

## Fixed timing

```bash
bash experiments/audio-assets/build.sh final
bash experiments/audio-assets/matrix.sh fixed
python3 experiments/audio-assets/results.py fixed
```

The build uses MANUAL=1, PACING=1, GU, PSP_FPS_OVERLAY=0 and the production envelope worker. The generator edits only isolated copies. Use the second argument of build.sh for an alternate output directory when archiving a repeat. The matrix uses the final directory and takes a fresh capture prefix. The diagnostic reads two numbers from host0:/pcm-mode.txt before worker boot. The first is a KiB cap, including zero for ADPCM. Flags in the second number are additive.

| Flag | Effect |
|---:|---|
| 0 | Production copy and envelope selection |
| 1 | Original byte copy |
| 2 | Force scalar ME envelopes |
| 4 | Request Off, Sync, Async, Sync, Async before the Bolse timing window |
| 8 | Simulate unavailable ME before startup |
| 16 | Enter Meteo first and request Bolse via Game_SetGameState at tick 300 |

Each run.sh argument is label:fixture:selector:cap:flags. For example, the following commands capture a new Bolse pair.

```bash
bash experiments/audio-assets/run.sh final repeat-ref:B:0:0:0 repeat-large:B:0:6144:0
python3 experiments/audio-assets/results.py repeat
```

Use the corrected frame-180 jump, seeded RNG, full music, effect and voice volume and restored SFX and voice player gains at frame 240. A measures Aquas ticks 3740–3890 and B measures Bolse 600–899. B1 selects Accurate and Sync. A new process prepares each tier before gameplay. The fixture never rotates an active note. Jobs divisible by eleven in the window use command instrumentation. Report these separately. An aligned load in the instrumented build consults an immutable uncached control word. The quiet build has no such branch.

The full raw record is build/experiments/frame-pacing/captures/PREFIX-ARM/FIXTURE. results.py verifies a common executable hash, metadata, counters, IDs and pool checksum. It writes PREFIX.csv and reports/PREFIX-ARM/FIXTURE/analysis.txt under build/experiments/audio-assets. The latter includes the usual graphics report, filtered only for new audio event IDs. Keep the unfiltered raw traces for analysis.

* Events 29–32 carry synthesis, range collection, publication, service phases and completion. Convert ME ticks using the median consecutive start ratio and include input invalidation, interpreter and output writeback. Clean percentiles use nearest ranks. Match the CPU and ME jobs by list order and command count. A margin is the job duration from event 29 (16,500 µs for 528 frames or 33,000 µs for 1,056 at 32 kHz) less the submission interval after subtracting one fully enclosed output wait. Exclude ambiguous intervals.
* Event 33 holds sampled operations. Opcode 28 is the timed subset of A_LOADBUFF sourced in the pool. Do not add it again to total loads. Envelope opcode cost includes completion work when that command finishes a group. Event 40 measures the longest interval from first scatter through committed gather. It includes intervening work.
* Events 34, 39, 41, 43 and 44 report output counters, ME failures and groups, active sources, actual PCM and residual requests, and synchronous CPU service. Request coverage counts calls. The selection model uses decoder time. Check both. Input range overflow uses the existing full-cache writeback fallback. Capture row loss, worker faults, output errors and rejected submissions are independent counters.
* The matched comparison groups clean jobs by total sample requests, four player note counts and output length. Weight each group mean by the smaller of its two counts. This controls gross workload differences without asserting identical command inputs. Raw means, matched counts, per-command samples and identical-input replay answer different questions.

## Review and release checks

For the archived runs, analyse the existing files without launching a game. The original fixed-transition capture failed its source guard after the fade. Keep it intact. Only use this exclusion with that historical series. The review series contains the corrected transition pair.

```bash
python3 experiments/audio-assets/results.py fixed --exclude fixed-transition
python3 experiments/audio-assets/results.py review
(cd build/psp/audio-assets && sha256sum -c sha256.txt)
```

For a fresh reproduction in an empty build and capture tree with the prerequisites above, run the following. Preserve the same executable across both invocations. The two switches use the same five requests at frames 60, 150, 240, 330 and 420. The transition requests AUDIOSPEC_BO and restores gains after 60 system ticks. The analyser pairs these arms only with their corresponding controls. Check the [recovered results](../../docs/audio-assets.md#switch-and-mission-transition-checks) for the different deadlines and the limits of the cumulative queue counter.

```bash
bash experiments/audio-assets/build.sh final review
bash experiments/audio-assets/run.sh review review-transition:B:0:6144:16 review-ref:B:0:0:0 review-large:B:0:6144:0 review-128:B:0:128:0 review-1m:B:0:1024:0 review-4m:B:0:4096:0 review-ref:A:0:0:0 review-large:A:0:6144:0
bash experiments/audio-assets/run.sh review review-switch-ref:B:0:0:4 review-switch:B:0:6144:4 review-transition-ref:B:0:0:16
python3 experiments/audio-assets/results.py review
```

For one optional held-out window, use the local two-player fixture. Skip the build when campaign-vs already exists. Keep this window out of policy.py. The release check uses the archived quiet PRX, matching package and helper. It needs the qualification HostFS root above. It launches PSPGL with Sync then GU with Async in fresh directories. Both scripts refuse existing destinations.

```bash
bash experiments/audio-assets/build.sh campaign campaign-vs
bash experiments/audio-assets/run.sh campaign-vs pcm-versus:B:123
bash experiments/audio-assets/smoke.sh
```

Inspect `qualification/release-{pspgl,gu}/` under build/experiments/audio-assets. Both Go launches reached the intro, loaded kcall and passed the advancing audio thread check in output-1.log and output-2.log. The screenshots and thread activity cannot verify audible quality. The user manually accepted gameplay and sound through Aquas with the overlay off.

Reproduce the [held-out projections](../../docs/audio-assets.md#held-out-local-versus) from the uncached capture without changing the policy. Selector 123 uses system ticks 330–494. The generic end_tick field contains the game frame counter, which resets at entry. Do not subtract these two clocks.

```bash
PYTHONPATH=experiments/audio-assets python3 - <<'PY'
from pathlib import Path
from rank import capture
rows = capture('../pcm-versus/B')
masks = dict(tuple(int(x, 0) for x in line.split())
             for line in Path('src/psp/audio_priority.txt').read_text().splitlines())
assert all(flags >> 24 == 0 for _, _, _, _, flags, _ in rows)
for i, budget in enumerate((128, 256, 512, 1024, 2048, 4096, 6144)):
    hits = [r for r in rows if masks.get(r[2], 0) & (1 << i)]
    print(budget, round(100 * len(hits) / len(rows), 3),
          round(100 * sum(r[1] for r in hits) / sum(r[1] for r in rows), 3))
PY
```

The audio-capacity comparison extracts the shared frame function alongside the decoder. The VME residual probe instruments its own copy so startup preparation stays outside the interval. Use archived executables for historical measurements. Rebuilding an older experiment against current production sources can change the input command mix.

## Archived rotation and codec research

Preserve boot, trial, census, the old rotation.txt and existing HostFS captures. The following commands build under fresh directories. The rotation needs the output of convert.py and an sf64.pcm beside the HostFS executable. The current boot generator follows the current manifest. For the historical 111-entry hash use the original boot binary and manifest. report.py is for those older rotating or window-selected traces only.

```bash
python3 experiments/audio-assets/verify_boot.py
bash experiments/audio-assets/build.sh trial trial-repeat
bash experiments/audio-assets/build.sh boot boot-repeat
python3 experiments/audio-assets/report.py build/experiments/frame-pacing/captures/assets-rotate/{A,B}
python3 experiments/audio-assets/report.py build/experiments/frame-pacing/captures/pcm-startup/B
```

Local quality.txt and quality.csv contain error metrics. The listening subdirectory has WAV pairs and waveform and spectral CSVs for strings, sustain, effect, drum and radio. These and all generated sound data remain local.
