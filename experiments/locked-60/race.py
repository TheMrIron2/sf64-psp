"""Count frames that finished just before a vblank and how many lost a refresh"""

from pathlib import Path
import sys

sys.path[:0] = ["experiments/frame-pacing"]
from report import read_capture

for path in map(Path, sys.argv[1:]):
    _, rows = read_capture(path)
    vblanks = [r[0] for r in rows if r[1].name == "VBLANK"]
    begin, near, lost = None, 0, 0
    for row in rows:
        if row[1].name == "ACQUIRE_BEGIN":
            begin = row[0]
        elif row[1].name == "ACQUIRE_END" and begin is not None:
            vblank = next((v for v in vblanks if v >= begin), None)
            if vblank is not None and vblank - begin <= 200:
                near += 1
                lost += row[0] - vblank > 5000
            begin = None
    print(path.parent.name, path.name, "near", near, "lost", lost)
