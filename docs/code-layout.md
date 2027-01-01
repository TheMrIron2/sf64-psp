# Code layout

The PSP reads code through a 16 KB cache. Two busy functions that share the
same cache lines push each other out, so moving code can change the speed of
functions nobody edited.

## What went wrong

A change to the renderer added 0.4 ms to simulation, which it does not touch.
It repeated in every scan. Sampling showed that small helpers such as
`Lights_AddLight` and `Matrix_MultVec3fNoTranslate` took about twice as long for
the same work.

The renderer sits between the game and `src/sys` in the link order. When it
grew, the matrix and lighting helpers moved onto cache lines used by the game
code that calls them. A smaller data table did not help, which ruled out data
as the main cause.

The [fixed plan](../src/psp/gfx/gfx_psp_layout.json) had also gone out of date.
Of about 14 ms sampled on a Fresh image, more than 11 ms ran in functions it
does not list, such as the retained chain. They were spread over 200 KB.

## What changed

[hot_order.txt](../src/psp/hot_order.txt) lists busy functions in order of time
per byte, as renderer, simulation and audio groups. The build places them right
after the fixed plan. Renderer growth outside the list no longer moves them.
Names that do not exist are ignored, so a renamed function loses its place
without an error.

Aquas at 222 MHz, GU Fast, 16:9, ticks 300 to 3200:

| Build | Simulation ms | Fresh ms | Replay ms | Missed |
| --- | ---: | ---: | ---: | ---: |
| Before the renderer change | 6.82 | 14.86 | 10.60 | 0 |
| With the change | 7.31 | 15.44 | 10.91 | 1 |
| New order, first list | 7.18 | 14.64 | 10.71 | 0 |
| New order, final list | 6.85 | 14.66 | 10.74 | 0 |

The first list ranked simulation only by samples marked as simulation. A tick
that starts early, while the GE finishes, is marked as time between images. The
final list counts both.

The renderer change and the final order together, against the build before both:

| Scene | Ticks | Fresh ms | Replay ms | Missed |
| --- | --- | ---: | ---: | ---: |
| Aquas | 300 to 6400 | 14.82 to 13.99 | 11.50 to 10.11 | 4 to 0 |
| Fortuna | 300 to 1100 | 11.58 to 11.45 | 5.26 to 5.30 | 0 to 1 |
| Zoness | 300 to 1100 | 11.59 to 11.28 | 4.91 to 4.98 | 0 |
| Macbeth | 300 to 1100 | 11.75 to 11.68 | 6.00 to 6.03 | 0 |
| Corneria | 300 to 1100 | 8.33 to 8.14 | 9.77 to 10.05 | 0 |
| Titania boss | 200 to 1700 | 10.59 to 10.57 | 5.38 to 5.45 | 1 |
| World map | 200 to 800 | 13.33 to 13.34 | 9.41 to 9.57 | 0 |

Fortuna needs about 35 ms for simulation, Fresh and Replay around tick 895 in
both builds, and a tick has 33.3 ms. Small timing differences decide whether a
frame slips there, so that scene needs cheaper drawing.

## Making the list again

Do this after a large change to the renderer. Capture samples from several
levels, then run:

```
python3 experiments/locked-60/hot_order.py CAPTURE...
```

Scan before and after. Keep the old list if the new one is not faster.
