"""Match the heavy Macbeth window by game state and interpolation phase."""

from collections import Counter
import contextlib
import csv
import io
from pathlib import Path
from statistics import mean
import sys

from analyze import analyze


def leaves(folder):
    with (folder / "actor-geometry.csv").open() as f:
        header = next(csv.reader(f))
        if int(header[4]):
            raise ValueError("leaf overflow")
        n = int(header[1])
        fields = next(line for line in f if line.startswith("address,"))
        counts = Counter()
        outcomes = Counter()
        for row in csv.DictReader(f, fieldnames=fields.strip().split(",")):
            if row["replay"] != "0":
                continue
            outcomes[row["outcome"]] += int(row["visits"])
            for key in ("visits", "commands", "loaded", "lit", "triangles", "rejected", "clipped", "output"):
                counts[key] += int(row[key])
    print(folder.name, "Fresh visits", outcomes)
    print(folder.name, n, "Fresh samples", {k: round(v/n, 2) for k, v in counts.items()})


def compare(paths):
    with contextlib.redirect_stdout(io.StringIO()):
        runs = [analyze(path) for path in paths]
    keys = set.intersection(*(set(run) for run in runs))
    for label, check in [("full", lambda tick: True), ("heavy", lambda tick: 732 <= tick < 758),
                         ("outside", lambda tick: tick < 732 or tick >= 758)]:
        for replay in (0, 1):
            selected = sorted(k for k in keys if k[1] == replay and check(k[0]))
            if not selected:
                continue
            print(label, ("Fresh", "Replay")[replay], len(selected),
                  "path frontend ready sync ground objects player effects sky scenery actors in us")
            for path, run in zip(paths, runs):
                frames = [run[k] for k in selected]
                columns = [(f.get("path", 0), f["frontend"], f["ready"], f["ge_wait"],
                            *f["scene"], *f["objects"][:2]) for f in frames]
                print(path.name, *(round(mean(c)) for c in zip(*columns)))
    for path in paths:
        if (path / "actor-geometry.csv").is_file():
            leaves(path)


if __name__ == "__main__":
    compare([Path(p) for p in sys.argv[1:]])
