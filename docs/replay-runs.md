# Replay runs

How GU Fast avoids walking the display list again for an interpolated
presentation, and what it took to get right.

A *Fresh* presentation shows a new simulation tick. A *Replay* shows the
same tick again at a later interpolation step. Aquas simulates every three
refreshes and has two Replays for each tick, other levels have one.

## Idea

Only the matrices change between Fresh and Replay for most of the world.
Fresh writes its normal GE list and notes where the matrices are. Replay
resolves those matrices, writes them over the old ones and calls long
stretches of the same list again. Nothing is copied or drawn twice on
Fresh, unlike the earlier trials that built a sublist for each mesh.

[gfx_psp_replay_runs.inc.c](../src/psp/gfx/gfx_psp_replay_runs.inc.c)
holds the implementation.

- A region starts at each modelview load in the root list.
- A region can be reused when every draw in it came from a retained mesh
  or skinned actor, nothing is waiting to be flushed and no command had an
  effect outside the list and the saved state.
- Neighbouring reusable regions join into a run. Replay calls the run and
  walks everything else as before.
- Fresh leaves an empty word where a run may end. Replay turns it into a
  return, then restores the frontend state saved at that point.
- State is saved where the runs of the last tick ended and every eighth
  region. A wrong guess only shortens a run.
- A run starts after a region has proved reusable, because starting one
  resets the cached GE state.
- The Replay list follows the Fresh list in the same buffer. Replay walks
  everything when Fresh used more than half of it.
- Runs are dropped when the tick, texture evictions or display mode change.
- Accurate, PSPGL and frames without the HUD marker walk the whole list.

Culling, lighting and environment coordinates inside a run stay one
refresh behind on Replay. Fast accepts that. The pictures captured so far
at matching interpolation steps show no difference from it.

## The missing Aquas water

The first version dropped the water surface on every Replay in the Aquas
introduction, so the backdrop flickered to black. CPU geometry can wait in
the batch pool or in a standalone batch. The reuse check only looked at the
pool. The water sat in the standalone batch, so its region had no draws
yet, looked reusable and was skipped.

Lessons:

- Test for pending work with `psp_gfx_dl_texture_barrier_has_pending`,
  which covers both places.
- A region with no draws is not proof that nothing was drawn.
- Missing geometry looks like a performance gain. Compare Replay pictures
  before trusting a Replay timing. Option bit 8388608 captures them and
  [images.py](../experiments/locked-60/images.py) compares two captures.
- Pictures of the same tick can differ because one arm presented a
  different interpolation step. Check the step before blaming the renderer.

## The race at the vblank

With load no longer the limit, Macbeth and Zoness each still repeated one
frame on a tick with 11 ms to spare. Fresh finished about 0.14 ms before
the vblank. The surface check saw that the flip had not happened, the
vblank then landed, and `sceDisplayWaitVblankStart` slept until the one
after. `sceDisplayWaitVblank`, alone or with polling, did not cure it.

The wait now uses a semaphore signalled by the vblank handler. It is
cleared before the check, so a vblank that lands in between is remembered.
No fixture has lost a frame to the race since.

An isolated miss on a cheap tick points at synchronisation. Read the event
trace around it before looking for work to remove.

## Starting the next tick early

The screen queue holds one finished image, so simulation and Fresh had to
finish within about 33 ms even when the whole tick had time to spare.
Aquas around tick 3000 averaged 41 of 50 ms and still missed 33 frames in
100 ticks.

The last Replay of a tick shows its exact end state and only reads its own
pool. Once it is drawn, the next tick can be simulated straight away and
its image starts at the usual refresh. Input is read up to one refresh
earlier, so this only happens while the last simulation and Fresh together
took more than 22 ms, and stops below 18 ms. See `Graphics_SimulateEarly`
in [sys_main.c](../src/sys/sys_main.c).

An early tick can finish just after the next refresh. The scheduler used to
count that slot as missed and drop a Replay, although the images were still
a refresh ahead of the screen. In the Titania fight a tick that ended 0.4 ms
late lost a frame this way. A slot that starts one refresh late is now drawn
in order. A slot two refreshes late is still dropped.

## Blending that leaked into a run

Each run begins with nothing known about the GE state, because Replay calls it
after different draws. The first mesh of a run then marked the state as known
before anything had set blending, alpha testing or texturing. An opaque mesh
wanted blending off, the record already said off, and no command was written. If
the draw before the run had blended, the mesh blended too.

It showed as dark edges around the eye of the Aquas boss, 40 to 70 pixels in
Fast and none in Accurate, which does not record runs. The three settings now
count as unknown until something sets them. Fast then matches Accurate there.

The draws and their requested state were identical in the good and bad pictures,
so logging them showed nothing. The pixels did: each bad one was the good
colour mixed with the background by its alpha.

## Results

PSP at 222/111 MHz, GU Fast, 480 x 272 widescreen, Async audio. Busy is
simulation, Fresh and Replay for one tick. The budget is 33.4 ms, or 50.0 ms
for Aquas. No run had audio starvations or errors.

| Scene | Build | Repeats | Busy mean / p99 / max, ms |
| --- | --- | ---: | --- |
| Macbeth 540-1100 | baseline | 10 of 1118 | 27.5 / 37.5 / 42.1 |
| | trial-j | 1 of 1118 | 22.9 / 30.1 / 30.9 |
| | final | **0 of 1118** | 22.9 / 30.9 / 31.3 |
| Zoness | baseline | 3 of 1118 | 27.1 / 33.7 / 40.0 |
| | trial-j | 1 of 1118 | 23.3 / 28.8 / 34.3 |
| | final | **0 of 1118** | 23.1 / 28.8 / 33.9 |
| | final, repeat | 1 of 1118 | 23.2 / 28.7 / 34.1 |
| Aquas 3740-3891 | baseline | 7 of 451 | 45.1 / 53.2 / 53.4 |
| | trial-j | **0 of 451** | 35.7 / 45.2 / 45.5 |
| Bolse | baseline | 3 of 598 | 20.2 / 35.2 / 36.5 |
| | trial-j | **0 of 598** | 18.3 / 30.4 / 30.7 |
| Meteo | baseline | 2 of 610 | 21.9 / 35.8 / 36.4 |
| | trial-j | **0 of 610** | 18.6 / 29.6 / 30.2 |

The final build is trial-j with the polling vblank wait. Aquas, Bolse and Meteo have
not been run on it. An earlier build of the same work also ran all five
scenes without a repeat.

Pictures against the baseline build on Macbeth at ticks 208, 230 and 250:

- GU Fast in 4:3 differed by at most 23 pixels.
- PSPGL was identical at two ticks. The third showed a
  different interpolation step, so it is not comparable.
- Accurate differed by up to 5905 pixels, mainly lighting on the tank. The
  new picture is closer to PSPGL, as expected from the lighting fix.
