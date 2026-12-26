"""Rank the heaviest second of each level scan and count its misses"""
from pathlib import Path
import struct
import sys

BUDGET = 33.4
WINDOW = 60

for folder in map(Path, sys.argv[1:]):
    path = folder / "scan.bin"
    if not path.exists():
        print(folder.name, "has no data")
        continue
    # tick, simulation, fresh, all replays, replay count, missed refreshes
    ticks = [(sum(t[1:4]) / 100, t) for t in struct.iter_unpack("<6H", path.read_bytes()) if t[2]]
    if not ticks:
        print(folder.name, "is empty")
        continue
    work = [w for w, _ in ticks]
    print(f"{folder.name} {len(ticks)} ticks, mean {sum(work) / len(work):.1f}, max {max(work):.1f}, "
          f"over {sum(w > BUDGET for w in work)}, missed {sum(t[5] for _, t in ticks)}")
    groups = [ticks[i:i + WINDOW] for i in range(0, len(ticks), WINDOW)]
    for group in sorted(groups, key=lambda g: -sum(w for w, _ in g) / len(g))[:3]:
        n = len(group)
        print(f"    from tick {group[0][1][0]}: mean {sum(w for w, _ in group) / n:.1f}, "
              f"sim {sum(t[1] for _, t in group) / n / 100:.1f}, fresh {sum(t[2] for _, t in group) / n / 100:.1f}, "
              f"replay {sum(t[3] for _, t in group) / n / 100:.1f}, max {max(w for w, _ in group):.1f}, "
              f"missed {sum(t[5] for _, t in group)}")
