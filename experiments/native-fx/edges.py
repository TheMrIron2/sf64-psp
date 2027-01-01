"""Measure local colour discontinuities and lighting sensitivity of outliers."""
from pathlib import Path
import sys
from images import images, delta


def neighbours(frame, i):
    x, y = i % 480, i // 480
    for v in range(max(y-1, 0), min(y+2, 262)):
        for u in range(max(x-1, 0), min(x+2, 480)):
            yield frame[v * 480 + u]


base, guard, *cpu = map(images, map(Path, sys.argv[1:]))
for key, (sample, a) in sorted(base.items()):
    if any(key not in arm or arm[key][0] != sample for arm in [guard, *cpu]):
        print(*key, "unmatched")
        continue
    b = guard[key][1]
    large = [i for i in range(len(a)) if delta(a[i], b[i]) > 8]
    local = [i for i in large if min(delta(b[i], v) for v in neighbours(a, i)) <= 2 and
             min(delta(a[i], v) for v in neighbours(b, i)) <= 2]
    print(*key, "above 8", len(large), "mutual 3x3 match", len(local),
          "coordinates", [(i % 480, i // 480 + 10) for i in large[:20]])
    if cpu:
        c = cpu[0][key][1]
        print("above 8 with cpu lighting", sum(delta(x,y) > 8 for x,y in zip(a,c)),
              "unchanged outliers", sum(b[i] == c[i] for i in large))
