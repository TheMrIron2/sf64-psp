"""Count cross-generation HUD calls and compare hits with matched controls."""
import contextlib
import io
from pathlib import Path
from statistics import mean
import sys

from paired import analyze, read_capture, Event


def reuse(path):
    meta, rows = read_capture(path)
    active = None
    hits = set()
    for _, event, a, b, _, _, _ in rows:
        if event == Event.GE_SIGNATURE:
            active = (a, b)
        if event == Event.SPIKE and a == 122:
            if active is None or active in hits:
                raise ValueError((path, active))
            hits.add(active)
    shots = {(int(p.stem.split("-")[2]), int(p.stem.endswith("-replay")))
             for p in path.glob("ge-view-*.rgb565")}
    print(path.name, "new task hits", len(hits), "captured", sorted(hits & shots),
          "min/max tick", min(hits, default=None), max(hits, default=None))
    with contextlib.redirect_stdout(io.StringIO()):
        return hits, analyze(path)


arms = [reuse(Path(p)) for p in sys.argv[1:]]
if not 1 <= len(arms) <= 2:
    raise SystemExit("Supply an optional control followed by the quiet HUD capture")
common = set.intersection(*(set(run) for _, run in arms))
for hit in (True, False):
    keys = [k for k in common if k[1] == 0 and (k[:2] in arms[-1][0]) == hit]
    if not keys:
        continue
    print(len(keys), "hit" if hit else "miss", "Fresh samples, backdrop+HUD, frontend, path in us")
    for _, run in arms:
        columns = [(run[k]["scene"][4], run[k]["frontend"], run[k]["path"]) for k in keys]
        print(*(round(mean(v)) for v in zip(*columns)))
