#!/usr/bin/env python3
"""Measure generation changes at known VBlanks and age by simulation tick."""

import argparse
from collections import Counter
from itertools import pairwise
from pathlib import Path

from report import Event as E, durations, intervals, ms, read_capture, swaps_and_display


def summarize(path, tick=None):
    meta, rows = read_capture(path)
    if meta.get("backend") != "GU":
        raise ValueError("requires a native GU capture")
    swaps, display = swaps_and_display(rows)
    samples = {}
    pads = {}
    vi = {}
    task = None
    acquisitions = []
    queued = int(meta["swap_sync"])
    ready = {}
    observed = set()
    next_draw = None
    hw = []
    seq = acquire = None
    allocator = []
    last_swap = None
    spikes = []
    sync_ends = []
    render_cost = []
    post_sync = []
    for at, event, a, b, c, d, e in rows:
        if event == E.VBLANK:
            hw.append(b)
            if b == e and c >> 31:
                vi[a] = at
                if seq is not None:
                    observed.add(d & 0x1FFFFFFF)
        elif event == E.CONTROLLER_END and b:
            pads[b] = at - a
        elif event == E.DISPATCH:
            if task is not None:
                raise ValueError("unclosed task")
            task = b
            admission, replay, game_tick = e, c, d
        elif event == E.RENDER_BEGIN:
            if task != b:
                raise ValueError("unmatched render")
            seq = a
            start = at
            effects = frontend = None
            observed.clear()
        elif event == E.INTERPOLATION:
            if seq is None or seq in samples:
                raise ValueError("unmatched interpolation")
            samples[seq] = (b, a if e & 1 else b)
        elif event == E.GE_SCENE:
            effects = d
        elif event == E.FRONTEND_END:
            frontend = at - start
            allocator.append((game_tick, replay, b, c, d, e))
        elif event == E.SPIKE:
            spikes.append((a, game_tick, replay, hex(b), c, d, hex(e)))
        elif event == E.GE_WAIT_END:
            sync_ends.append(at)
        elif event == E.ACQUIRE_BEGIN:
            acquire = a, b, c
            ready[seq] = admission, replay, at
            if sync_ends and sync_ends[-1] >= start:
                render_cost.append(at - start)
                post_sync.append(at - sync_ends[-1])
        elif event == E.ACQUIRE_END:
            if acquire is None:
                raise ValueError("missing ownership request")
            expected, draw, requested = acquire
            if not b or c != expected or c == draw or (queued and requested == e):
                raise ValueError("display ownership mismatch")
            acquisitions.append(a)
            acquire = None
        elif event == E.SWAP_BEGIN:
            if next_draw is not None and next_draw != a:
                raise ValueError("unexpected draw buffer")
            if (a & 0x1FFFFFFF) in observed:
                raise ValueError("draw buffer observed on display during render")
            seq = None
        elif event == E.SWAP_END:
            next_draw = a
            if tick == game_tick:
                delta = at - last_swap if last_swap is not None else None
                print("Tick, replay, effects+shots us, frontend us, swap interval us",
                      game_tick, replay, effects, frontend, delta)
            last_swap = at
        elif event == E.RENDER_END:
            if not b:
                raise ValueError("failed render")
            task = None
    # an early tick can end the capture while the last image waits for the screen
    if task is not None and len(samples) == len(swaps) + 1:
        samples.popitem()
        while len(ready) > len(samples):
            ready.popitem()
        task = None
    if task is not None or len(samples) != len(swaps) or [s[4] for s in swaps] != list(samples):
        raise ValueError("incomplete GU trace")
    if acquisitions and (len(acquisitions) != len(swaps) or list(ready) != list(samples)):
        raise ValueError("incomplete ownership trace")
    local = [r[2] for r in rows if r[1] == E.VBLANK]
    if any((b - a) % 2**32 != 1 for counts in (hw, local) for a, b in pairwise(counts)):
        raise ValueError("missing observer ticks")
    seen = {}
    first = {}
    gaps = []
    elapsed = []
    steps = []
    offsets = Counter()
    requested_vi = {s[4]: s[1] for s in swaps}
    windows = []
    run = []
    repeats = pairs = 0
    for vcount, (at, seq) in display.items():
        if seq is None or (run and vcount != previous + 1):
            run = []
        previous = vcount
        if seq is None:
            continue
        if run:
            pairs += 1
            if run[-1][1] == seq:
                repeats += 1
                continue
            gaps.append(vcount - run[-1][0])
            elapsed.append(at - run[-1][2])
            steps.append(samples[seq][1] - samples[run[-1][1]][1])
        run.append((vcount, seq, at))
        if len(run) > 30:
            windows.append(at - run[-31][2])
        if seq not in seen:
            offsets[vcount - requested_vi[seq]] += 1
        seen.setdefault(seq, at)
        first.setdefault(samples[seq][0], at)
    if not windows:
        raise ValueError("no complete visible window")
    misses = [sum(x[i] for x in rows if x[1] == E.WAKE_END) for i in (4, 3, 5)]
    print(path, "swaps", len(swaps), "seen", len(seen), "repeats", f"{repeats}/{pairs}",
          "unknown", sum(seq is None for at, seq in display.values()),
          "misses (present, sim, submit)", misses, "worst visible/s", round(30e6/max(windows), 2))
    print("VI gaps", Counter(gaps), "ownership waits", Counter(acquisitions))
    print("Swap end to first selection VIs", offsets, "effective sample steps", Counter(steps))
    print("Simulation steps", Counter(intervals([x for x in rows if x[1] == E.SIM_END], 2)),
          "Q16", Counter(x[5] for x in rows if x[1] == E.INTERPOLATION))
    print(" ".join(f"{key}={meta[key]}" for key in ("me_end", "played", "pcm_sampled", "pcm_nonsilent",
                                                    "starvations", "audio_errors", "me_error")))
    ms("Swap interval", intervals(swaps))
    ms("Selection interval", elapsed)
    for replay, name in enumerate(("Fresh", "Replay")):
        lateness = [at - vi[v + 1] for v, kind, at in ready.values() if kind == replay and v + 1 in vi]
        if lateness:
            ms(name + " ready vs admission + 1 VI", lateness)
            print(name, "ready after first boundary", sum(x > 0 for x in lateness), "/", len(lateness))
    ms("Sample to first selection", [at - vi[samples[seq][1]] for seq, at in seen.items()
                                     if samples[seq][1] in vi])
    ms("Poll to first tick selection", [at - pads[t] for t, at in first.items() if t in pads])
    ms("Pad age at consumption", [x[2] for x in rows if x[1] == E.CONTROLLER_END and x[3]])
    ms("Ownership fence", durations(rows, E.ACQUIRE_BEGIN, E.ACQUIRE_END))
    ms("Render begin to ready", render_cost)
    ms("Sync return to ready", post_sync)
    if spikes:
        print("Longest scopes (us, tick, replay, pointer, depth/width, source/height, format flag)")
        for spike in sorted(spikes, reverse=True)[:10]:
            print(spike)
    if any(row[2] or row[4] for row in allocator):
        ms("Arena frees per frame", [row[3] for row in allocator])
        ms("Reservation incl evictions", [row[5] for row in allocator])
        print("Total frees and reservations", sum(r[2] for r in allocator), sum(r[4] for r in allocator))
        print("Slowest frees by frame (tick, replay, frees, free us, reserves, reserve us)",
              sorted(allocator, key=lambda row: row[3], reverse=True)[:3])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folders", type=Path, nargs="+")
    parser.add_argument("--tick", type=int, help="show timings at a specific actor fixture tick")
    args = parser.parse_args()
    for folder in args.folders:
        summarize(folder, args.tick)
