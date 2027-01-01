"""Compare pictures of the same tick and phase from two captures of a repeatable scene"""
from array import array
from pathlib import Path
import sys

left, right = map(Path, sys.argv[1:3])
bad = 0
for a in sorted(left.glob("ge-view-*.rgb565")):
    b = right / a.name
    if not b.exists():
        print(a.stem, "unmatched")
        continue
    x, y = (array("H", p.read_bytes())[4800:] for p in (a, b))
    d = [max(abs((p >> s & m) - (q >> s & m)) * k for s, m, k in ((0, 31, 2), (5, 63, 1), (11, 31, 2)))
         for p, q in zip(x, y) if p != q]
    print(a.stem, "changed", len(d), "above 2", sum(v > 2 for v in d), "above 8", sum(v > 8 for v in d),
          "max", max(d, default=0))
