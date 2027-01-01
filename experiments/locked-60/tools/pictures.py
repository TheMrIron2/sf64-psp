"""FOLDER FOLDER  compare the pictures two arms captured, the timing text at the top left always differs"""
from collections import Counter
from pathlib import Path
import struct
import sys


def pixels(path):
    data = path.read_bytes()
    return struct.unpack(f"<{len(data) // 2}H", data)


def step(p, q):
    return max(abs((p & 31) - (q & 31)), abs((p >> 6 & 31) - (q >> 6 & 31)), abs((p >> 11) - (q >> 11)))


first, second = map(Path, sys.argv[1:3])
for path in sorted(first.glob("ge-view-*")):
    other = second / path.name
    if not other.exists():
        print(path.name, "has no partner")
        continue
    changed = [(step(p, q), i) for i, (p, q) in enumerate(zip(pixels(path), pixels(other))) if p != q]
    # blocks are named by their top left corner as x, y
    blocks = Counter((i % 480 // 60 * 60, i // 480 // 34 * 34) for _, i in changed)
    print(path.name, len(changed), "pixels, largest step", max(changed)[0] if changed else 0, blocks.most_common(6))
