# Media Engine suspend testing

The unified PSP build uses MIST for Async audio. Sync and software fallback
mix on Allegrex. The production MIST mixer uses VME for compatible envelope
groups and runs the rest of the audio command list on the ME.

## Build

Install [psp-media-engine-custom-core](https://github.com/mcidclan/psp-media-engine-custom-core)
for its `me-core-lib` and `me-core-mapper` libraries, then install the pinned
MIST revision with its embedded kernel PRX.

```sh
git clone https://github.com/mcidclan/psp-media-engine-mist.git /tmp/sf64-mist-upstream
git -C /tmp/sf64-mist-upstream checkout 5c5743fcfbd237e43b40e783d314a1f8edbe1b60
cmake -S /tmp/sf64-mist-upstream -B /tmp/sf64-mist-build -DPRX_FREE=0
cmake --build /tmp/sf64-mist-build --parallel
cmake --install /tmp/sf64-mist-build
make -j"$(nproc)" psp
```

The standard EBOOT is under `build/psp/unified`. Its working directory must
be writable for the embedded `kcall.prx`. Include the
[MIST license](../LICENSE-MIST.md) when distributing the EBOOT.

`PSP_VME=1` still builds the legacy VME diagnostics and needs the custom-core
library. Gprof builds use Allegrex audio because the ME cannot run gprof
hooks. `PSP_AUDIO_PROFILE=1` measures MIST with scalar mixing.

## PCM memory on PSP Go

The first rebased hardware run stalled on an Async batch that referenced
predecoded PCM above `0x0a000000`. The MIST build now tries smaller PCM pools
when an allocation crosses that boundary. Samples without a retained PCM pool
use the normal command-list decoder. The firmware-managed ME completed Async
batches on PSP Go with that limit in place.

## Frame-time spot check

On the PSP Go, the logging and tracing build recorded GFX peaks of at least
80 ms in both Async and Sync. A no-logging build with the usual pinned layout
and scratchpad path recorded peaks up to 25.2 ms in Async and 23.4 ms in Sync.
These are one-second overlay windows from the running demo. The scenes were
not matched frame for frame, and the builds also differ in graphics placement
and cache handling. The samples show that the long hitches can occur while
Allegrex mixes audio.

## Test on PSP

1. Cold boot the unified EBOOT and select Async in Settings.
2. Sleep and wake at the title screen and in a busy stage such as Bolse.
   Repeat several times and check audio playback and frame pacing after wake.
3. Switch between Sync, Async and Off, then exit through HOME.
4. Keep logging disabled for frame-time qualification.

The scheduler holds a PSP power lock while a MIST job is pending. Suspend and
resume callbacks pause ME submissions. After resume completes, the first Async
request checks the firmware image and runs a probe through the retained MIST
entry. The audio thread resumes ME mixing after the probe succeeds, and uses
Allegrex for the rest of the session if the probe fails. The wake path leaves
the firmware and its syscall table in place.

A mix timeout releases the power lock and reserves the command list and mixer
state until the ME confirms completion. Audio can stall if the ME never
returns.

## VME lifetime

An eligible group enables the VME inside its MIST task. The first group that
changes the accumulators is checked against scalar replay after each mixer
handover, including after wake. The scalar output is kept for the check. Later groups
can commit the guarded DSP output. A failed transfer, guard check or sample
comparison disables VME for the session, while the ME continues scalar
mixing. Transfer destinations stay reserved. The task releases the DSP
clocks before returning to firmware, and the next task rebuilds its VME
context as needed.
