"""CAPTURE FIRST LAST [SOURCES] [COUNT]  sampled Fresh time by kind of object, then by function for some kinds"""
from collections import Counter
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import samples

first, last = int(sys.argv[2]), int(sys.argv[3])
chosen = [int(n) for n in sys.argv[4].split(",")] if len(sys.argv) > 4 else []
count = int(sys.argv[5]) if len(sys.argv) > 5 else 20
rows = [r for r in samples.load(Path(sys.argv[1])) if first <= r[1] <= last]
unit = samples.PERIOD / len({r[1] for r in rows})
fresh = [r for r in rows if r[2] == 2]
print(f"fresh {len(fresh) * unit:.2f}")
for n in range(16):
    print(f"  {n:2} {samples.SOURCES[n]:12} {sum(r[3] == n for r in fresh) * unit:.2f}")
for n in chosen:
    print(samples.SOURCES[n])
    for name, hits in Counter(r[0] for r in fresh if r[3] == n).most_common(count):
        print(f"  {hits * unit:6.3f} {name}")
