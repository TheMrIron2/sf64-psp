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
