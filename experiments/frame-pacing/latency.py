#!/usr/bin/env python3
"""Compare GU admission, list size and scene costs in complete actor captures."""

import argparse
from collections import Counter
from itertools import pairwise
from pathlib import Path
from statistics import mean

from report import Event, durations, intervals, ms, read_capture, swaps_and_display


def frames(rows):
    frame = None
    for at, event, a, b, c, d, e in rows:
        if event == Event.DISPATCH:
            if frame is not None:
                raise ValueError("overlapping or incomplete dispatch")
            frame = dict(tick=d, replay=c, vi=e, task=b)
        elif frame is None:
            continue
        elif event == Event.RENDER_BEGIN:
            if frame["task"] != b:
                raise ValueError("unexpected render task")
            frame.update(start=at, seq=a)
        elif event == Event.GE_SCENE:
            frame.update(objects=b, effects=d, hud=e)
        elif event == Event.FRONTEND_END:
            frame.update(front=at - frame["start"])
        elif event == Event.GE_WAIT_BEGIN:
            frame.update(size=a)
        elif event == Event.GE_WAIT_END:
            frame.update(sync=at)
        elif event == Event.SWAP_END:
            frame.update(swap=at, tail=at - frame["sync"])
        elif event == Event.RENDER_END:
            if not b or "swap" not in frame or "objects" not in frame:
                raise ValueError("requires successful GU swaps with scene events")
            yield frame
            frame = None


def show(label, group):
    for replay, name in enumerate(("Fresh", "Replay")):
        selected = [f for f in group if f["replay"] == replay]
        if selected:
            values = " ".join(f"{key}={mean(f[key] for f in selected):.1f}"
                              for key in ("front", "objects", "effects", "hud", "size", "tail"))
            print(f"{label} {name} n={len(selected)} {values}")


def show_overlap(group, rows):
    fresh = [f for f in group if not f["replay"]]
    if not fresh:
        return
    for label, begin, end in (("Audio task", Event.AUDIO_TASK_BEGIN, Event.AUDIO_TASK_END),
                              ("ME wait", Event.ME_WAIT_BEGIN, Event.ME_WAIT_END),
                              ("PCM space", Event.AUDIO_SPACE_BEGIN, Event.AUDIO_SPACE_END)):
        spans = []
        left = None
        for at, event, *_ in rows:
            if event == begin:
                if left is not None:
                    raise ValueError(f"nested {label} interval")
                left = at
            elif event == end and left is not None:
                spans.append((left, at))
                left = None
        if spans:
            def overlap(frame):
                start = frame["start"]
                stop = start + frame["front"]
                return sum(max(0, min(stop, b) - max(start, a)) for a, b in spans)
            print(f"Fixed Fresh overlap with complete {label} intervals={mean(map(overlap, fresh)):.1f}")


def analyze(path, ticks):
    meta, rows = read_capture(path)
    swaps, display = swaps_and_display(rows)
    data = list(frames(rows))
    if (meta["backend"] != "GU" or len(data) < 31 or
            [(f["swap"], f["seq"]) for f in data] != [(s[0], s[4]) for s in swaps]):
        raise ValueError("requires at least 31 complete GU swaps")
    observed = {seq for _, seq in display.values() if seq is not None}
    pairs = [(i, j) for (a, (_, i)), (b, (_, j)) in pairwise(display.items())
             if b == a + 1 and None not in (i, j)]
    vi = {x[2]: x[0] for x in rows if x[1] == Event.VBLANK and x[3] == x[6]}
    print(f"\n{path}  durations in us unless labelled ms  size in bytes")
    print(f"swaps/s={(len(swaps)-1)*1e6/(swaps[-1][0]-swaps[0][0]):.2f}",
          f"repeats={sum(i == j for i, j in pairs)}/{len(pairs)}",
          f"misses={sum(x[4] for x in rows if x[1] == Event.WAKE_END)}",
          f"simulation misses={sum(x[3] for x in rows if x[1] == Event.WAKE_END)}",
          "VI gaps", Counter(intervals(swaps, 1)))
    print("Interpolation Q16", Counter(x[5] for x in rows if x[1] == Event.INTERPOLATION))
    print("Reserved frames", Counter(x[2] for x in rows if x[1] == Event.AUDIO_SPACE_BEGIN))
    print(" ".join(f"{key}={meta.get(key, '?')}" for key in
                   ("audio_end", "me_end", "me_error", "played", "pcm_sampled", "pcm_nonsilent",
                    "starvations", "audio_errors")))
    ms("Swap interval", intervals(swaps))
    ms("GE wait", durations(rows, Event.GE_WAIT_BEGIN, Event.GE_WAIT_END))
    ms("ME wait and completion", durations(rows, Event.ME_WAIT_BEGIN, Event.ME_WAIT_END))
    jobs = [x for x in rows if x[1] == Event.ME_WAIT_END]
    if jobs:
        print(f"Wait ends={len(jobs)} extended payload if instrumented (groups, failure flags, voices)",
              sum(x[4] for x in jobs), sum(bool(x[5]) for x in jobs), sum(x[6] for x in jobs))
    for replay, name in enumerate(("Fresh", "Replay")):
        group = [f for f in data if f["replay"] == replay]
        timed = [f for f in group if f["vi"] in vi and f["vi"] + 1 in vi]
        late = sum(f["swap"] >= vi[f["vi"] + 1] for f in timed)
        print(name, f"seen={sum(f['seq'] in observed for f in group)}/{len(group)}",
              f"crossed next observer={late}/{len(timed)}")
        ms("Frontend", [f["front"] for f in group])
        ms("Admission VI to render", [f["start"] - vi[f["vi"]] for f in timed])
        ms("Admission VI to swap", [f["swap"] - vi[f["vi"]] for f in timed])
    print("Post-sync >10 ms (tick, us)", [(f["tick"], f["tail"]) for f in data if f["tail"] > 10000])
    windows = [(data[i+30]["swap"] - data[i]["swap"], i) for i in range(len(data)-30)]
    span, i = max(windows, key=lambda x: x[0])
    print(f"Worst {data[i]['tick']}..{data[i+30]['tick']} {30e6/span:.2f} swaps/s")
    show("Inside", data[i+1:i+31])
    show("Outside", data[1:i+1] + data[i+31:])
    quiet = [(dt, k) for dt, k in windows if all(f["tail"] <= 10000 for f in data[max(0, k-2):k+31])]
    if quiet:
        span, i = max(quiet, key=lambda x: x[0])
        print(f"Filtered {data[i]['tick']}..{data[i+30]['tick']} {30e6/span:.2f} swaps/s")
    if ticks:
        selected = [f for f in data if ticks[0] <= f["tick"] < ticks[1]]
        show("Fixed", selected)
        show_overlap(selected, rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="+", type=Path)
    parser.add_argument("--ticks", nargs=2, type=int, metavar=("FIRST", "STOP"))
    args = parser.parse_args()
    for folder in args.captures:
        analyze(folder, args.ticks)
