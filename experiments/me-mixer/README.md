# Copy-backed ME mixer trial

This diagnostic keeps each audio job's canonical mixer state in DDR. The
local arm copies all 7,424 bytes into an ME-owned stack object, runs the
interpreter, checks its guards and copies the state back before the normal
writeback and completion. Both arms reserve the same worker frame and run the
same interpreter and VME envelope code, including scalar replay after an
envelope failure. Commands, operand histories, reverb, PCM and the resample
table keep their normal placement. The local object is enabled only on the
verified T2 stack mapping.

The generator makes the mixer and VME rollback state pointer explicit in the
diagnostic copies of those files. The ordinary game build uses its original
sources. The ME service timing brackets input invalidation through output
writeback. The copy bracket includes both cached transfers and the interpreter
bracket covers command execution. Their difference from service includes
cache maintenance, validation and publication. Timing runs collect only
counts and timestamps. Separate audit runs hash commands and referenced
inputs without address values, the initial and final mixer state, mutable
history and reverb outputs, and the final PCM save. Compare output digests
only for jobs with matching input and starting-state digests.

## Build and run

From the repository root with the PSP at the PSPLink bootstrap, arrange Type B
access as in the [standalone memory probe](../me-local/README.md#reproduce-on-psplink).

```sh
make -j12 psp
d=build/experiments/me-mixer/diagnostic
python3 experiments/me-mixer/prepare.py "$d"
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/me-mixer/mixer.mk \
    -j16 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
mkdir -p build/experiments/me-mixer/hostfs
(cd build/experiments/me-mixer/hostfs && usbhostfs_pc)
```

In a second shell set the bus ID for reattachment after each automatic reset.
The labels must be fresh. Compare the same 222/111 MHz GU Fast Async binary in
480 × 272 and use Bolse ticks [870,900) for matched heavy Fresh timing. The
4:3 and mode-change runs are independent of the timing pair.

```sh
export PSP_BUSID=8-2
bash experiments/me-mixer/run.sh mixer-pair-01 ddr local
bash experiments/me-mixer/run.sh mixer-audit-01 audit-ddr audit-local
bash experiments/me-mixer/run.sh mixer-regression aspect-local transitions-local
bash experiments/me-mixer/run.sh mixer-pair-02 local ddr
bash experiments/me-mixer/run.sh mixer-aa-01 ddr
bash experiments/me-mixer/run.sh mixer-aa-02 ddr
bash experiments/me-mixer/run.sh mixer-pair-03 local ddr
bash experiments/me-mixer/run.sh mixer-pair-04 ddr local
bash experiments/me-mixer/run.sh mixer-pair-05 ddr local
bash experiments/me-mixer/run.sh mixer-pair-06 local ddr
c=build/experiments/frame-pacing/captures
python3 experiments/me-mixer/report.py --paired "$c"/mixer-pair-0{1,2,3,4,5,6}/{B16809984,B151027712}
python3 experiments/me-mixer/report.py --paired "$c"/mixer-aa-0{1,2}/B16809984
python3 experiments/me-mixer/report.py --paired "$c"/mixer-audit-01/{B285245440,B419463168}
python3 experiments/me-mixer/report.py "$c"/mixer-regression/*/
```

Check active mode, clocks, VME groups, state address, queue observations,
PCM activity and matching geometry and interpolation. The transition arm
should report Async → Off → Sync → Async. Checksums cover the saved samples
and state in matching jobs. Listening, suspend/resume and fallback hardware
remain separate qualifications.

## Exact comparison within a job

The separate verification build samples every eighth submitted job during the
capture. It snapshots the canonical mixer and the ranges that the command list
can write, runs the DDR interpreter, saves the outputs, then restores the
inputs before running the copy-backed local interpreter. Command lists and
other inputs stay pinned for the whole replay. Duplicate output ranges are
snapshotted before either interpreter and restored from that same initial
state. The verifier checks the final mixer and every output range byte for
byte, including history, reverb and PCM. It also checks VME group and voice
counts. The normal completion publishes the second pass. Exclude these runs
from timing comparisons because they execute two jobs' worth of work.

```sh
d=build/experiments/me-mixer/verification
python3 experiments/me-mixer/prepare.py "$d" --verify
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/me-mixer/mixer.mk \
    -j16 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 BUILD_DIR="$d" psp > "$d/build.log" 2>&1
MIXER_BUILD="$d" bash experiments/me-mixer/run.sh mixer-exact-01 audit-local
bash experiments/me-mixer/run.sh mixer-regression-control transitions-ddr
python3 experiments/me-mixer/report.py --verify "$c"/mixer-exact-01/B419463168
python3 experiments/me-mixer/report.py "$c"/mixer-regression-control/*/
```

## Persistent residency

The resident build keeps the DDR and copy-backed comparators in one PRX with
the new arm. It transfers state only on grant and release. While the worker
owns the local state, ordinary job completion publishes external operands and
PCM and skips the canonical mixer writeback. The diagnostic requests Sync
after the measured window. The runner requires the matching export ticket
and records boundary counts and time in `mixer-resident.done`. A timeout or
failed export keeps the stale state unavailable to Allegrex.

```sh
d=build/experiments/me-resident/timing
python3 experiments/me-mixer/prepare_resident.py "$d"
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/me-mixer/mixer.mk \
    -f experiments/me-mixer/resident.mk -j16 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 \
    BUILD_DIR="$d" psp > "$d/build.log" 2>&1

v=build/experiments/me-resident/verification
python3 experiments/me-mixer/prepare_resident.py "$v" --verify
make -f Makefile -f experiments/actor-geometry/actor.mk -f experiments/me-mixer/mixer.mk \
    -f experiments/me-mixer/resident.mk -j16 PSP_GFX_BACKEND=unified PSP_FPS_OVERLAY=1 \
    BUILD_DIR="$v" psp > "$v/build.log" 2>&1

mkdir -p build/experiments/me-resident/hostfs
(cd build/experiments/me-resident/hostfs && usbhostfs_pc)
```

In the verification arm, the reference pass starts from a snapshot of the
current resident state in a DDR shadow. The diagnostic restores external
operands from the same starting job before the permanent local state runs.
The verification mode compares mixer, history, reverb, PCM and VME group and
voice counts exactly. It also exercises Async → Off → Sync → Async. The separate
fault arm injects an export rejection on the final release, before the worker
can write the canonical state. The fixture checks that DDR remains stale,
Sync is withheld and no export is counted. Reset between arms.

```sh
export PSP_BUSID=8-2
v=build/experiments/me-resident/verification
bash experiments/me-mixer/run_resident.sh residency-01 resident ddr copy
MIXER_BUILD="$v" bash experiments/me-mixer/run_resident.sh residency-exact audit-resident
MIXER_BUILD="$v" bash experiments/me-mixer/run_resident.sh residency-fault fault-resident
bash experiments/me-mixer/run_resident.sh residency-02 ddr copy resident
bash experiments/me-mixer/run_resident.sh residency-03 copy resident ddr
bash experiments/me-mixer/run_resident.sh residency-04 ddr resident
bash experiments/me-mixer/run_resident.sh residency-05 resident ddr
bash experiments/me-mixer/run_resident.sh residency-06 ddr resident
bash experiments/me-mixer/run_resident.sh residency-4by3 aspect-resident

c=build/experiments/frame-pacing/captures
python3 experiments/me-mixer/report.py --paired "$c"/residency-0{1,2,3,4,5,6}/{B16809984,B1090551808}
python3 experiments/me-mixer/report.py --paired "$c"/residency-0{1,2,3}/{B151027712,B1090551808}
python3 experiments/me-mixer/report.py --verify "$c"/residency-exact/*/
python3 experiments/me-mixer/report.py "$c"/{residency-fault,residency-4by3}/*/
```
