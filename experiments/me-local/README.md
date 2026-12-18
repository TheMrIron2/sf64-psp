# ME local memory probe

The standalone PRX runs the same custom-core bootstrap as SF64. It checks a
32 KiB ME stack allocation and its 64-byte guards through cached and uncached
aliases, then optionally enables and wipes the VME. The DDR comparator is a
separate aligned PRX buffer. Allegrex accesses the mailbox and its own read
buffer. The test needs neither game assets nor a running renderer.

The timing probe schedules twelve bursts at fixed Count offsets and pads all
arms to the same nominal 15.6 ms window. Each memory burst reads and writes one
word per 64-byte line using the same scalar code. The register control generates
the same read checksum arithmetically. Allegrex reads one word per line from a
fixed 512 KiB uncached buffer as soon as the worker publishes its start. Delayed
arms move the first burst to the second half of the window. The probe checks the
ME checksum, guards, payload and write footprint after each timed interval and
exports CSV after the run. The whole job time includes that checking.

## Reproduce on PSPLink

From the repository root with Type B shared, attach it to WSL and start an
isolated HostFS session. Substitute your device's bus ID from `usbipd.exe list`.

```sh
make -j12 psp
bash experiments/me-local/build.sh
usbipd.exe list
usbipd.exe attach --wsl --busid 8-2
(cd build/experiments/me-local/hostfs && usbhostfs_pc)
```

In another shell run the matrix using fresh capture labels. The runner resets
the probe, kcall or a running game to the PSPLink bootstrap between launches.
The three config fields are CPU MHz, local allocation and explicit VME
enable/configure/wipe. The bootstrap's minimal VME setup runs in all arms.
A zero in the local field runs startup checks only.

```sh
export PSP_BUSID=8-2
bash experiments/me-local/run.sh timer-check 222,1,0
bash experiments/me-local/run.sh boot-222-00 222,0,0
bash experiments/me-local/run.sh boot-222-01 222,0,1
bash experiments/me-local/run.sh boot-222-11 222,1,1
bash experiments/me-local/run.sh screen-333-10 333,1,0
bash experiments/me-local/run.sh repeat-222-10 222,1,0
bash experiments/me-local/run.sh repeat-222-11 222,1,1
python3 experiments/me-local/report.py build/experiments/me-local/captures/*/result.csv
```

Check the firmware, clocks, core witness, stack pointer and guard result in the
CSV header. A local arm should produce 84 rows and a boot-only arm zero. Confirm
that delayed rows have zero started bursts during the CPU read, overlapping
rows see additional bursts during that read, and all rows have zero overruns
and errors. Preserve the captures and their hashes under
`build/experiments/me-local/`. The standalone test covers the custom-core boot
and CPU memory traffic. The game qualification uses the separate 480 × 272
GU Fast Async fixture. See [measurements and placement design](../../docs/memory-architecture.md#bounded-local-memory-follow-up).
