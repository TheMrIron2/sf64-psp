# ME memory hierarchy on the custom core

The standalone PRX measures the same loops over cached DDR, uncached DDR,
cached ME eDRAM and uncached ME eDRAM. The eDRAM control is a guarded 32 KiB
payload inside the compiler-owned ME stack frame. Both buffers are aligned to
64 bytes and use the kernel aliases. Allegrex sleeps during the measurements.
The test submits no VME or GE workload.

Each round rotates the alias and working-set order. Tests cover 1, 4, 8, 12, 16,
24 and 32 KiB. A serialized line chase advances by 53 lines modulo the set
size, which visits every line. A sequential loop reads every word across
repeated sweeps. The cold sequential pass starts after ME D-cache invalidation.
The update loop reads and rewrites one word per line, then synchronizes. The
cached arms time a subsequent writeback/invalidate separately. Checksums and
guard checks stay outside the measured loops.

Count ticks include loop instructions. The working-set sweep describes
effective cache behavior for this access pattern. The uncached chase isolates
dependent loads, while sequential reads allow overlap. The update plus flush
cost includes read-for-update, dirty evictions and final cache maintenance.

## Reproduce

With PSPLink running, attach the Type B device as in the
[standalone PSPLink instructions](../me-local/README.md#reproduce-on-psplink).

```sh
bash experiments/me-hierarchy/build.sh
(cd build/experiments/me-hierarchy/hostfs && usbhostfs_pc)
```

In another shell use fresh labels and your device's bus ID from `usbipd.exe list`.

```sh
export PSP_BUSID=8-2
bash experiments/me-hierarchy/run.sh hierarchy-222-a 222
bash experiments/me-hierarchy/run.sh hierarchy-333 333
bash experiments/me-hierarchy/run.sh hierarchy-222-b 222
python3 experiments/me-hierarchy/report.py build/experiments/me-hierarchy/captures/*/result.csv
```

Each accepted capture has 224 rows and zero data or guard errors. The device,
core witness, clocks, stack and image hash travel with the capture. The
[architecture notes](../../docs/memory-architecture.md#me-memory-hierarchy-and-persistent-mixer)
describe the comparison with the gameplay diagnostic.
