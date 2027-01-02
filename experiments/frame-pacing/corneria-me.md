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

Wait for `cm-profile.done` in the HostFS root. Move the marker and
`cm-profile.bin` into that run's artifact directory. Repeat for `current`.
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
The generator caps the PCM pool at the 1 MiB tier selected on this Go
under MIST. Use separate build directories for the ordinary uncapped fixture
and the clock trials to keep the PCM object separate.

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
