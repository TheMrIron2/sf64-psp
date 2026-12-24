"""[--rows FIRST LAST] SCAN...  mean times, missed frames and single ticks of each scan"""
from pathlib import Path
import struct
import sys

args = sys.argv[1:]
rows = None
if args and args[0] == "--rows":
    rows = range(int(args[1]), int(args[2]) + 1)
    args = args[3:]
for path in map(Path, args):
    if not path.exists():
        continue
    # tick, simulation, fresh, all replays, replay count, missed refreshes
    ticks = list(struct.iter_unpack("<6H", path.read_bytes()))
    if not ticks:
        continue
    mean = [sum(t[i] for t in ticks) / len(ticks) / 100 for i in (1, 2, 3)]
    total = [sum(t[1:4]) / 100 for t in ticks]
    missed = [t[0] for t in ticks if t[5]]
    print(f"{'/'.join(path.parts[-3:-1])}\n  {len(ticks)} ticks, sim {mean[0]:.2f}, fresh {mean[1]:.2f}, "
          f"replay {mean[2]:.2f}, total {sum(mean):.2f}, max {max(total):.1f}, missed {len(missed)} {missed[:20]}")
    for t in ticks:
        if rows and t[0] in rows:
            print(f"  {t[0]} sim {t[1] / 100:.2f} fresh {t[2] / 100:.2f} replay {t[3] / 100:.2f} x{t[4]} missed {t[5]}")
