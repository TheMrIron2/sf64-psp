# Corneria Media Engine comparison

Use one PSP and the same controls, clock and display settings for both builds.
The fixture follows the frame pacing experiment's seeded Corneria start,
keeps the Arwing's shields full and leaves the controls neutral. It captures
from game tick 520 through the on-rails section and the first 300 ticks in
all-range mode. The fixture stops at tick 6200 if it has yet to reach that
point. The neutral route does not defeat the boss.

Prepare the isolated unified builds from an initialized PSP checkout.

```sh
python3 experiments/frame-pacing/prepare-corneria-me.py /tmp/sf64-corneria-me-ab
```

Run the two commands it prints. The baseline uses the pre-MIST production
code at `3f10af7a`. The current build uses the checked-out code and tracked
source edits. The script copies the same local `include/mods.h` to both trees
and shares the generated assets and local libraries. Keep the same library
pins for both builds.

Copy each PRX into its own HostFS directory with a fresh save and an identical
`sf64-settings.cfg`.

```ini
version=2
graphics_backend=gu
graphics_quality=fast
audio_mode=async
cpu_clock=222
ge_lighting=powered
ge_side_clip=off
ge_persistent_vertices=on
```

The fixture selects 480 × 272 and 60 Hz presentation on entry. Start each
build after a PSPLink reset or fresh PSPLink boot. Use the PRX's directory as
the working directory so the kernel helper extracted by the game gets its
own path.

```sh
pspsh -e 'chdir host0:/corneria-me/pre-mist'
pspsh -e 'host0:/corneria-me/pre-mist/starfox64.psp.prx'
```

Wait for `cm-profile.done` in the HostFS root. Move the marker,
`cm-profile.bin` and `cm-probe.bin` into that run's artifact directory.
Repeat for `current`.
The game dumps buffered timings only after the capture window ends, and both
builds disable logging, the overlay and the full audio profiler.

```sh
python3 experiments/frame-pacing/report-corneria-me.py \
    /path/to/pre-mist/cm-profile.bin /path/to/current/cm-profile.bin
```

GFX task time measures the renderer call around each display list. A
presentation gap measures the interval between consecutive successful render
returns. ME work measures CP0 count ticks inside the task body, covering
the mixer and its task-local cache work. For MIST the bracket also includes
VME release. The report marks the count unavailable when the hardware reads
return zero deltas. Submission-to-collection time includes the time before the
producer collects a finished batch, so it is sensitive to scheduling.
VME groups count batches of DSP output published by the envelope path.

Allocate the 390 KiB of capture storage after `PspAudioPcm_Init`. The
original static arrays in the fixture at `69ad007c` displaced the 2 MiB
pool on the PSP Go. The first three little-endian words of the eight-word
`cm-probe.bin` record the PCM base address, byte count and tier mask.
Check them with `od -An -tx4 cm-probe.bin` before comparing builds.

## PSP Go clock investigation

The original ME Count samples came back as zeros. The clock experiment uses
Allegrex system time to observe the ME passing five milestones through
uncached memory. One in sixteen jobs ends with the same 120,000-iteration
integer loop on both engines. The sampled jobs include observer overhead.
Use the separate lightweight capture for presentation performance.

Use the isolated snapshots above, based on the production game at
`121454a9` and the legacy game at `3f10af7a`. Apply each mode, run its
snapshot's printed build command and capture the resulting PRX before
applying the next mode. Keep a separate HostFS directory for each run.
The generator caps the PCM pool at the 1 MiB tier selected by the original
instrumented MIST build. The uncapped experiment below measures the
divider change with the pool selected before profiling starts.

```sh
python3 experiments/frame-pacing/me-clock.py legacy-phase /tmp/sf64-corneria-me-ab/pre-mist
python3 experiments/frame-pacing/me-clock.py mist-phase /tmp/sf64-corneria-me-ab/current
python3 experiments/frame-pacing/me-clock.py mist-clocks /tmp/sf64-corneria-me-ab/current
python3 experiments/frame-pacing/me-clock.py mist-speed /tmp/sf64-corneria-me-ab/current
python3 experiments/frame-pacing/me-clock.py mist-speed-full /tmp/sf64-corneria-me-ab/current
```

The first four modes cover ticks 520–1999. Use the phase reader for those
files. A positive final word in a sampled audio row holds the fifth timestamp.
The first observation starts after the trigger returns and can miss the
beginning of the job. The mixer bracket surrounds command interpretation,
and the finish bracket includes output publication and VME release.

```sh
python3 experiments/frame-pacing/me-clock.py report /path/to/legacy-phase/cm-profile.bin
```

The `mist-clocks` mode alternates sets of eight jobs with VME eligible or
forced scalar. The fixed loop always samples a VME-eligible job. Use
`psp-nm` to locate `sCMeMailbox` in the ELF and `pspsh -e 'modinfo UID'`
to get the runtime text base. Read the uncached address with
`pspsh -e 'memdump ADDRESS w'`, where ADDRESS is the symbol offset plus the
base with bit 30 set. Words 4–6 contain the ME register values starting at
`0xbc200000`. The original trial also recorded CP0 Status and Config for
inspection. The retained fixture only reads the three clock words.

The `mist-speed` mode temporarily replaces the observed half-rate ME CPU
setting with the legacy 1:1 ratio. It restores the saved ratio after each
audio batch. The `mist-speed-full` variant removes the phase probes and runs
the original 520–6199 window. Use `report-corneria-me.py` with that file as
the second argument.

For a natural wake test use a separate, fresh source snapshot with the
tracked `include/mods.h`. The manual mode edits just that snapshot's
`src/psp/audio_me.c`. Build the unified EBOOT there with `make -j10 psp`.

```sh
python3 experiments/frame-pacing/me-clock.py manual /tmp/sf64-mist-rate-test
```

Cold boot the candidate, select Async at 222 MHz and check audio during
busy gameplay. Repeat several sleep cycles during gameplay. Check the
same sequence at 333 MHz, switch through Sync and Off, and exit via HOME.

## MIST completion polling

Use the isolated snapshots and settings above. Build the ordinary
`pre-mist` snapshot for the legacy reference. Generate the full-rate
MIST variant in the current snapshot and run its printed make command.

```sh
python3 experiments/frame-pacing/me-poll.py prepare /tmp/sf64-corneria-me-ab/current
```

Stage that same PRX in two fresh HostFS directories. Leave
`host0:/cm-backoff` absent for the 100 µs run. Create an empty file at
that path before launching the second run, then move it into the second
capture directory when done. Only the wait for an active job changes
to 1000 µs. Startup, suspend and resume retain their usual timing.

For the firmware divider controls, regenerate the current fixture with
`--stock`, rebuild and repeat the same pair of launches. Reset PSPLink
between runs. Keep the PRX and settings beside each capture for verification.

```sh
python3 experiments/frame-pacing/me-poll.py prepare /tmp/sf64-corneria-me-ab/current --stock
# after capturing both firmware runs rebuild for the divider check
python3 experiments/frame-pacing/me-poll.py prepare /tmp/sf64-corneria-me-ab/current --half
# after capturing both divider checks
python3 experiments/frame-pacing/me-poll.py report /path/to/poll-normal /path/to/poll-slow \
    --stock /path/to/poll-stock /path/to/poll-stock-slow --legacy /path/to/poll-legacy \
    --half /path/to/poll-half /path/to/poll-half-slow
```

For these MIST captures the third word of each job counts delay calls
in place of CP0 ticks. Use the poll report for these files. Probe words
four and five identify the longer wait and firmware control respectively.
The report checks both flags, the flight window, PRX identity for the
two wait intervals, settings across runs and PCM tier across MIST runs.
Legacy can use a larger pool because it has a different address limit.

The firmware runs leave the ME divider alone. Their clock is unknown.
The default trial applies the clock experiment's conditional 1:1 override.
Only the separate `--half` check records the actual ratio. On the ME it
reads the incoming ratio, switches 511/511 to 1/2 for the mix, and restores
the original value before publishing completion. It leaves all other
values alone. Run this pair in reverse order, starting with the 1 ms wait.
The last three probe words hold the initial ratio, last mixing ratio and
number of unexpected readings. The report requires a stable incoming
ratio, a 1/2 readback during mixing and successful restoration.

On the January 2 run both divider probes returned zero. To reproduce
that report, replace `--half` in the report command with `--zero`.
This keeps the pair separate and rejects captures with a nonzero saved
or active value. No clock rate can be inferred from these captures.

For an unprofiled hardware test, use a fresh isolated snapshot with the
tracked `include/mods.h`. This edits only the snapshot's `audio_me.c`.
Use `--stock` alongside `--manual` to test just the delay change.

```sh
python3 experiments/frame-pacing/me-poll.py prepare /tmp/sf64-poll-manual --manual
cd /tmp/sf64-poll-manual && make -j10 psp
```

Check for clean audio and consistent frame pacing on Corneria, then
repeat the wake and clock checks above.

## First completion check by command count

Use a fresh current snapshot from the setup above. Apply the following
fixture, then build with the current snapshot's printed make command.

```sh
python3 experiments/frame-pacing/me-first-check.py prepare /tmp/sf64-corneria-me-ab/current
```

Stage the same PRX twice with the firmware divider untouched. Run with
no `host0:/cm-backoff` marker for the 1 ms control. Create the marker
before the second launch to enable the adaptive delay. Archive settings,
PRX, profile and probe for both launches as in the polling experiment.
Move the marker out of the HostFS root after capture.

```sh
python3 experiments/frame-pacing/me-first-check.py report /path/to/first-fixed /path/to/first-slow
```

For manual testing, apply the following command to a fresh isolated
snapshot with tracked mods.h and build the unified game.

```sh
python3 experiments/frame-pacing/me-first-check.py manual /tmp/sf64-first-manual
cd /tmp/sf64-first-manual && make -j10 psp
```
