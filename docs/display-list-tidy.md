# Tidying the display list

The game repeats a lot of state between draws. One Fortuna image sent the same
setup and fog for each of 15 poles, two setups in a row where only the second
mattered, and setups for debris that drew nothing. The renderer had to read all
of it, and state between two meshes also stops the
[retained chain](retained-chain.md) from drawing them in one loop.

[dl_tidy.c](../src/psp/dl_tidy.c) removes that state once per tick, after the
world is drawn and before the HUD. Accurate and Fast both use it.

## How it works

The pass reads the list once and writes it back in place.

- **State waits for a draw.** Setups, fog, colours, lights and matrices are held
  until something draws. Only the ones that change the state are written.
- **The last setup usually wins.** If it replaces everything set before it, the
  earlier ones are dropped.
- **Called lists are checked once.** A list that only loads textures and draws
  leaves the state alone. After any other list the pass assumes nothing.
- **Unknown commands stay.** Everything waiting is written first and the pass
  assumes nothing afterwards. The radar and water groups count the commands
  after them, so those are copied unchanged.

Nothing may keep a pointer into the list across the pass, because commands move.

## Results

PSP at 222 MHz, GU Fast, 16:9, without input. Both columns come from the same
build with the pass off and on. Times are means per tick.

| Scene | Ticks | Simulation ms | Fresh ms | Replay ms | Missed |
| --- | --- | ---: | ---: | ---: | ---: |
| Zoness | 300 to 1100 | 5.09 to 5.50 | 11.35 to 8.94 | 4.97 to 5.12 | 0 |
| Fortuna | 300 to 1100 | 5.22 to 5.45 | 11.70 to 10.43 | 5.31 to 5.48 | 2 to 0 |
| Titania boss | 200 to 1700 | 4.70 to 5.17 | 10.68 to 9.86 | 5.49 to 5.43 | 1 |
| Macbeth | 300 to 1100 | 4.21 to 4.56 | 11.76 to 10.99 | 6.03 to 6.05 | 0 |
| Corneria | 300 to 1100 | 2.73 to 2.98 | 8.02 to 7.49 | 10.16 to 9.98 | 0 |
| Aquas | 300 to 6400 | 6.10 to 6.70 | 14.10 to 11.87 | 10.22 to 10.41 | 0 |
| World map | 300 to 800 | 3.69 to 3.99 | 13.75 to 13.46 | see below | 0 |

The pass itself is counted as simulation and costs 0.2 to 0.6 ms. For the whole
tick the saving is 1.9 ms in Zoness, 1.4 in Aquas, 0.9 in Fortuna and about 0.4
in Titania, Macbeth and Corneria.

Fresh alone can mislead. Audio takes a few ms on every second refresh, and it can
fall on Fresh in one run and on Replay in the next. That moved Fresh by 4 ms in
two runs that cost the same. Compare the whole tick first.

These runs had one fault. The pass reads the setup table, and the mesh compiler
took it for a new writer. It then kept the last vertices of every mesh to be
safe. A test now checks the list of readers. Fixing it changed no picture and no
time beyond noise.

The map scan lost count of some Replays. The map sits near the point where the
next tick [starts early](replay-runs.md#starting-the-next-tick-early), and the
scan then closes a tick before its last Replay ends. No picture was shown twice
and the whole tick took 26.0 ms, against 25.9 ms in the build before. Check the
missed column before reading a low Replay count as a fault.

Pictures with the pass on and off were the same apart from the timing text in
Corneria, Zoness, Macbeth, Katina, Fortuna, Aquas and its boss, the Titania boss,
the title and the map. Zoness was also checked in 4:3, and Fortuna and the Aquas
boss in Accurate. Some ticks were captured at a different interpolation step.
Fortuna and the map matched when repeated. The Accurate boss was not repeated.

The first comparison found a difference at the Aquas boss. The pass was hiding
[an older bug](replay-runs.md#blending-that-leaked-into-a-run) in the renderer.

## Doing it in the renderer did not work

Skipping repeated setups while rendering saved 0.2 ms on Fresh but cost 0.3 ms on
each Replay, because Replay walks the same list again. Removing them once per
tick helps every image drawn from the list.

## Offloading to the Media Engine (trialed, rejected)

Because `PspDisplayList_Tidy` runs immediately before HUD emission, it has a
natural parallel window against HUD/Radio/EndSimulationFrame and GE Replay. We
implemented and tested asynchronous ME offload on physical PSP hardware (222/111
MHz, GU Fast, 16:9):

- **Design:** separate 64-byte-aligned `TidyCache` structs for Allegrex and ME,
  64-byte alignment on `GfxPool.{masterDL, unkDL2, lights}`, zero-libc `tidy_zero`
  loop (`-fno-tree-loop-distribute-patterns`), `sMeOwnerSema` binary semaphore
  sharing the ME with Audio+VME (`PollSema` non-blocking for tidy with instant
  CPU fallback if Audio holds ME), and `sTidyHudBuffer` merged onto `masterDL`
  after `PspAudioMe_WaitTidy()`.
- **Stability:** 5,400 ticks across 4 levels ran with `me_start=1, me_end=1,
  me_error=0, starvations=0, audio_errors=0` (true three-way Allegrex + ME + GE
  parallel execution).
- **Hardware lessons caught during bring-up:**
  1. `.bss` lines zeroed by the PRX loader on Allegrex remain dirty in Allegrex's
     write-back D-cache until explicitly written back and invalidated before the
     ME reads them.
  2. `AudioThread` runs asynchronously from `Graphics_ThreadEntry`, so sharing
     the ME requires an explicit ownership semaphore (`sMeOwnerSema`) across
     `TrySubmitTidy .. WaitTidy` and `meLibSync()` between result and state
     writes.
- **Measured result (deterministic levels, CPU vs ME async `dl_tidy`):**

| Scene | CPU `dl_tidy` (`sim / fresh / replay / total`) | ME async `dl_tidy` (`sim / fresh / replay / total`) | Delta |
| --- | ---: | ---: | ---: |
| Bolse (`1100..2500`) | `5.06 / 10.82 / 5.93 / 21.81 ms` (0 miss) | `4.97 / 11.00 / 6.06 / 22.03 ms` (1 miss) | `+0.22 ms` |
| Solar (`300..1100`) | `5.29 / 10.88 / 5.46 / 21.62 ms` (0 miss) | `5.23 / 10.93 / 5.52 / 21.68 ms` (0 miss) | `+0.06 ms` |
| Venom 1 (`300..1100`) | `3.58 / 9.52 / 5.19 / 18.29 ms` (1 miss) | `3.67 / 9.64 / 5.27 / 18.58 ms` (1 miss) | `+0.29 ms` |

Although `sim` fell by `0.06–0.09 ms` on Bolse and Solar, `dl_tidy` (~1.5% of
CPU, ~0.35 ms) streams 16–32 KiB of `masterDL` that Allegrex immediately re-reads
during Fresh. Invalidating Allegrex's D-cache for `masterDL` after ME completion
made Fresh `+0.05–0.18 ms` colder, and ME DDR traffic contended with GE Replay
over the 111 MHz bus (`+0.06–0.13 ms`). Keep `PspDisplayList_Tidy` on Allegrex.

## Testing

`python3 src/psp/tests/test_dl_tidy.py` builds 20,000 random lists on the PC. It
checks that every draw sees the same state before and after the pass, and that
the list ends in the same state. Extend it when the pass learns a new command.
