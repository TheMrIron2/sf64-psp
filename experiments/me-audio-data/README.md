# Fixed ME-local PCM and reverb

The [hardware results](../../docs/memory-architecture.md#fixed-placement-on-psp-go)
cover the Bolse comparisons and the Zoness PCM holdout.

All timing arms use the [persistent mixer](../me-mixer/README.md#persistent-residency).
The PCM and reverb arms use the same fixed 128 KiB payload in the T2 worker's
stack. They use it independently. The bootstrap checks the address range and
exercises all payload words through the cached and uncached aliases before
starting audio. Both guard lines remain reserved for the worker lifetime.

The census counts actual `A_LOADBUFF` requests wholly inside each immutable
prepared PCM entry, including requests that read a preceding history frame.
The host selects complete entries under the aligned 128 KiB budget, maximizing
observed requested bytes and breaking ties by request count. Bolse is the
training scene. Zoness is a holdout. The generated plan stores offsets, never
audio data. The ME fills the mirror once from the already published DDR pool.
The command list retains its DDR addresses. The interpreter translates only
complete covered requests through the page directory and per-entry bounds.
PCM remains in local memory through Sync and needs no export. This comparison
retains the ordinary publication scans for prepared PCM.

The reverb arm qualifies only the two full-rate Bolse stereo rings. Allegrex
continues to own the ring cursors and emits the same DDR operands. The ME
translates both loads and saves and excludes mapped rings from its ordinary
DDR operand maintenance. It imports the rings at grant and exports them
before ownership leaves Async or before the audio heap can reset. Partial
overlaps abort the diagnostic. Downsampled rings remain in DDR. The output
buffer, note history, and PCM pool retain their original placement.

## Build and capture

From the repository root, use PSPLink with a dedicated HostFS root. Replace the
bus ID with the shared Type B device reported by `usbipd.exe list`.

```sh
out=build/experiments/me-audio-data
build_trial() {
    make -f Makefile -f experiments/actor-geometry/actor.mk \
        -f experiments/me-mixer/mixer.mk -f experiments/me-mixer/resident.mk \
        -f experiments/me-audio-data/data.mk \
        "$@" -j16 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
}
d=$out/census
python3 experiments/me-audio-data/prepare.py "$d"
build_trial
mkdir -p "$out/hostfs"
```

Start HostFS in a separate shell with
`(cd build/experiments/me-audio-data/hostfs && usbhostfs_pc)`. Run the census
and select the fixed plan from the build shell.

```sh
out=build/experiments/me-audio-data
c=build/experiments/frame-pacing/captures
export PSP_BUSID=8-2
AUDIO_DATA_BUILD="$out/census" bash experiments/me-audio-data/run.sh audio-data-census census census-zoness
python3 experiments/me-audio-data/select.py "$c"/audio-data-census/B1090682880/audio-data-census.csv \
    "$out/plan" --holdout "$c"/audio-data-census/Z1090682880/audio-data-census.csv
```

Build the placement PRXs using the same preset plan and normal unified
geometry layout. Reuse the `build_trial` function above.

```sh
for variant in timing verification controls; do
    d=$out/$variant
    mkdir -p "$d"
    cp "$out/plan/pcm-plan.inc" "$d/pcm-plan.inc"
    option=--placement
    if [ "$variant" = verification ]; then option=--verify; fi
    if [ "$variant" = controls ]; then option=--controls; fi
    python3 experiments/me-audio-data/prepare.py "$d" "$option"
    build_trial -f experiments/me-audio-data/placement.mk
done
bash experiments/me-audio-data/run.sh audio-data-screen-01 baseline pcm reverb
AUDIO_DATA_BUILD="$out/verification" bash experiments/me-audio-data/run.sh audio-data-exact pcm-audit reverb-audit
bash experiments/me-audio-data/run.sh audio-data-screen-02 reverb pcm baseline
bash experiments/me-audio-data/run.sh audio-data-screen-03 pcm baseline reverb
bash experiments/me-audio-data/run.sh audio-data-holdout baseline-zoness pcm-zoness
AUDIO_DATA_BUILD="$out/controls" bash experiments/me-audio-data/run.sh audio-data-controls baseline lookup pcm clean-ddr clean-pcm
bash experiments/me-audio-data/run.sh audio-data-aspect pcm-4by3 reverb-4by3
```

In the lookup control the mirror is still filled at startup, and the same page
directory and bounds checks resolve covered requests back into DDR. The two
immutable-publication controls omit routine Allegrex writeback and ME
invalidation for `A_LOADBUFF` reads wholly inside the prepared pool. Its
cache-line-aligned allocation is published at boot and stays immutable. Other
operands retain their original publication rules.

```sh
python3 experiments/me-audio-data/report.py --audit "$c"/audio-data-exact/*/
python3 experiments/me-audio-data/report.py --paired "$c"/audio-data-screen-0{1,2,3}/{B1090551808,B1090813952}
python3 experiments/me-audio-data/report.py --paired "$c"/audio-data-screen-0{1,2,3}/{B1090551808,B1091076096}
python3 experiments/me-audio-data/report.py --paired "$c"/audio-data-holdout/{Z1090551808,Z1090813952}
python3 experiments/me-audio-data/report.py --paired "$c"/audio-data-controls/{B1090551808,B1091862528}
python3 experiments/me-audio-data/report.py --paired "$c"/audio-data-controls/{B1091862528,B1090813952}
python3 experiments/me-audio-data/report.py --paired "$c"/audio-data-controls/{B1090551808,B1092648960}
python3 experiments/me-audio-data/report.py --paired "$c"/audio-data-controls/{B1092648960,B1092911104}
python3 experiments/me-audio-data/report.py "$c"/audio-data-aspect/*/
```

The audit replays every eighth observed job from the same starting mixer
and external state. Reverb's reference pass uses a DDR shadow of the current
resident rings. The replay compares both complete rings, exposed history,
final PCM and mixer state byte for byte. It checks VME group and voice counts
and verifies that translated accesses actually happened. Both audit arms
exercise Off/Sync/Async and export any mutable resident state before leaving
the fixture. Audit runs are separate from steady-state timing.

On hardware check the arena guard result, the startup PCM fill, and the reverb
grant/export counts. Confirm both arms return to Sync after the capture and
exercise the 4:3 runs. The cadence comparison uses 480 × 272 GU Fast at 222/111.

```sh
make -j12 psp
python3 tests/psp/test_audio_modes.py
sh tests/psp/run_frame_pacing.sh
```
