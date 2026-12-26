#!/usr/bin/env python3
"""Compare terrain publication, GE work and presentation costs on the same PRX."""

from array import array
from collections import Counter
from itertools import pairwise
from pathlib import Path
from statistics import mean
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "frame-pacing"))
from report import Event, durations, ms, read_capture


def frames(rows):
    results = {}
    current = None
    signature = None
    for at, event, a, b, c, d, e in rows:
        if event == Event.GE_SIGNATURE:
            signature = (a, b, c, d)
        elif event == Event.RENDER_BEGIN:
            current = {"start": at, "signature": signature}
        elif current is None:
            continue
        elif event == Event.INTERPOLATION:
            current["sample"] = (d, e, (b - c) if c and d < 65536 else 0)
        elif event == Event.GE_TERRAIN:
            current["terrain"] = (a, b, c, d, e)
        elif event == Event.GE_ADMIT:
            current["admit"] = (a, b, c, d, e)
        elif event == Event.GE_INPUTS:
            current["inputs"] = a
            current["reason"] = b
        elif event == Event.GE_SCENE:
            current["scene"] = (a, b, c, d, e)
        elif event == Event.FRONTEND_END:
            current["frontend"] = at - current["start"]
        elif event == Event.GE_WAIT_BEGIN:
            current["wait_start"] = at
            current["submit"] = at - current["start"] - current["frontend"]
        elif event == Event.GE_WAIT_END:
            current["wait"] = at - current.pop("wait_start")
        elif event == Event.SWAP_END:
            current["swap"] = at
        elif event == Event.RENDER_END:
            if current.get("signature") and b:
                current.setdefault("swap", at)
                current["render"] = at - current["start"]
                results[current["signature"][:2]] = current
            current = None
    return results


def average(label, values):
    values = list(values)
    if values:
        print(f"{label:32} n={len(values):4} mean={mean(values):8.3f}")


def summarize(path, first, last):
    meta, rows = read_capture(path)
    data = {key: value for key, value in frames(rows).items() if first <= key[0] < last}
    selected = list(data.values())
    print(path, meta)
    if not selected:
        return data
    swaps = [row["swap"] for row in selected]
    gaps = [b - a for a, b in pairwise(swaps)]
    gl = meta.get("backend", "").lower() == "pspgl"
    print(f"{'Render return' if gl else 'Swap'} FPS {(len(swaps) - 1) * 1e6 / (swaps[-1] - swaps[0]):.3f}")
    ms("Render return interval" if gl else "Swap interval", gaps)
    slow = []
    if len(swaps) > 30:
        start = max(range(len(swaps) - 30), key=lambda i: swaps[i + 30] - swaps[i])
        fps = 30e6 / (swaps[start + 30] - swaps[start])
        keys = list(data)
        print(f"Worst 30 intervals {fps:.2f} frames/s, ticks {keys[start][0]}–{keys[start + 30][0]}")
        slow = selected[start + 1:start + 31]
    for replay in (0, 1):
        split = [row for key, row in data.items() if key[1] == replay]
        label = "replay" if replay else "fresh"
        for name in ("frontend", "render", "submit", "wait"):
            ms(f"{name} {label}", [row[name] for row in split if name in row])
        ms(f"Terrain {label}", [row["terrain"][0] for row in split if "terrain" in row])

    for index, name in enumerate(("loaded vertices", "clipped triangles", "shared clip rejects", "output vertices")):
        average(name, (row["terrain"][index + 1] for row in selected if "terrain" in row))
    for index, name in enumerate(("native cells", "culled cells", "compatibility cells", "native draws", "whole-run rejects")):
        average(name, (row["admit"][index] for row in selected if "admit" in row))
    for index, name in enumerate(("Ground", "Scenery and actors", "Player", "Effects and shots", "Backdrop and HUD")):
        ms(name, [row["scene"][index] for row in selected if "scene" in row])
        average(f"Worst window {name} us", (row["scene"][index] for row in slow if "scene" in row))
    average("GE primitive inputs", (row["inputs"] for row in selected if "inputs" in row))
    print("Admission rejection codes", dict(Counter(row["reason"] for row in selected if row.get("reason"))))
    average("Queue bytes at dispatch", (row["signature"][3] for row in selected))
    print("Queue bytes at dispatch", dict(sorted(Counter(row["signature"][3] for row in selected).items())))
    window = [row for row in rows if selected[0]["start"] <= row[0] <= selected[-1]["swap"]]
    misses = [row for row in window if row[1] == Event.WAKE_END]
    print("Missed sim/present/submit", tuple(sum(row[index] for row in misses) for index in (3, 4, 5)))
    publish = [row for row in window if row[1] == Event.GE_PUBLISH]
    ms("Terrain producer", [row[2] for row in window if row[1] == Event.GE_PRODUCER])
    ms("Producer native publication", [row[2] for row in publish])
    average("Producer rows copied", (row[3] for row in publish))
    average("Producer bytes published", (row[4] for row in publish))
    ms("ME wait and completion", durations(window, Event.ME_WAIT_BEGIN, Event.ME_WAIT_END))
    ms("Audio output space wait", durations(window, Event.AUDIO_SPACE_BEGIN, Event.AUDIO_SPACE_END))
    print("ME result status", dict(Counter(row[3] for row in window if row[1] == Event.ME_WAIT_END)))
    return data


def compare_images(reference, candidate, control=None, comparison=None):
    for image in sorted(reference.glob("ge-view-*.rgb565")):
        other = candidate / image.name
        if not other.exists():
            continue
        a, b = [array("H", path.read_bytes())[4800:] for path in (image, other)]
        if len(a) != len(b):
            raise ValueError(f"{image.name}: mismatched framebuffer sizes")
        count = small = 0
        for left, right in zip(a, b):
            if left != right:
                count += 1
                small += all(abs((left >> shift & mask) - (right >> shift & mask)) <= 1
                             for shift, mask in ((0, 31), (5, 63), (11, 31)))
        print(f"{image.name} {count}/{len(a)} differing below overlay, {small} within one RGB565 unit per channel")
        if control is not None and comparison is not None:
            key = (int(image.stem.split("-")[2]), int(image.stem.endswith("-replay")))
            if key in control and key in comparison:
                print("  Interpolation alpha, flags and history span",
                      control[key].get("sample"), comparison[key].get("sample"))


def main():
    root = Path(sys.argv[1])
    first, last = (map(int, sys.argv[2:4]) if len(sys.argv) > 2 else (800, 1080))
    arms = [folder for folder in sorted(root.iterdir()) if (folder / "frame-pacing.done").exists()]
    control_dir = next((folder for folder in arms if folder.name[0] in "XT"), None)
    if control_dir is None:
        for folder in arms:
            summarize(folder, first, last)
        return
    control = summarize(control_dir, first, last)
    for folder in arms:
        if folder == control_dir:
            continue
        candidate = summarize(folder, first, last)
        fresh = [key for key in control.keys() & candidate.keys() if key[1] == 0]
        matched = {key for key in control.keys() & candidate.keys()
                   if control[key]["signature"][2] == candidate[key]["signature"][2]}
        print(f"Matched fresh signatures {sum(key in matched for key in fresh)}/{len(fresh)}")
        for replay in (0, 1):
            keys = sorted(key for key in matched if key[1] == replay)
            for name in ("frontend", "wait", "render"):
                deltas = [candidate[key][name] - control[key][name] for key in keys
                          if name in candidate[key] and name in control[key]]
                average(f"Paired {name} delta us r={replay}", deltas)
        compare_images(control_dir, folder, control, candidate)


if __name__ == "__main__":
    main()
