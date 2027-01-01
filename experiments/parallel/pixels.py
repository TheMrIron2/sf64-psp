"""Locate scene differences and check the 362 pixel viewport borders."""

from array import array
from pathlib import Path
import sys

from analyze import read_capture, workload


def samples(folder):
    meta, rows = read_capture(folder)
    frames = {f["signature"][0]: (f["signature"][2], f["interpolation"])
              for f in workload.actor["presentations"](rows) if not f["signature"][1]}
    images = {}
    for file in sorted(folder.glob("ge-view-*.rgb565")):
        tick = int(file.stem.split("-")[2])
        pixels = array("H", file.read_bytes())
        if sys.byteorder != "little":
            pixels.byteswap()
        if len(pixels) != 480 * 272:
            raise ValueError(file)
        if meta["display"] == "1":
            print(folder.name, tick, "nonblack border pixels",
                  sum(v != 0 for i, v in enumerate(pixels) if i >= 4800 and not 59 <= i%480 < 421))
        images[tick] = frames[tick], pixels
    return images


left, right = map(samples, map(Path, sys.argv[1:]))
if not left or left.keys() != right.keys():
    raise ValueError("missing frame")
for tick, (sample, a) in left.items():
    other, b = right[tick]
    if sample != other:
        print(tick, "unmatched", sample, other)
        continue
    pts = [(i % 480, i // 480) for i in range(4800, len(a)) if a[i] != b[i]]
    print(tick, len(pts), "changed pixels, x and y ranges", [(min(c), max(c)) for c in zip(*pts)])
