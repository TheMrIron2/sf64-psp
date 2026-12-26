"""Compare complete AB and BA windows with the same executable."""

import contextlib
import io
from pathlib import Path
from statistics import mean
import sys

from analyze import analyze


def paired(a, b):
    with contextlib.redirect_stdout(io.StringIO()):
        left, right = analyze(a), analyze(b)
    keys = sorted(left.keys() & right.keys())
    fresh = [k for k in keys if k[1] == 0 and "path" in left[k] and "path" in right[k]]
    replay = [k for k in keys if k[1]]
    print(a, b)
    for samples, field in [(fresh, "path"), (fresh, "frontend"), (replay, "frontend")]:
        values = [right[k][field] - left[k][field] for k in samples]
        groups = [mean(values[i:i+40]) for i in range(0, len(values) - 39, 40)]
        print(field, len(values), "delta us", round(mean(values), 2), "negative blocks",
              sum(v < 0 for v in groups), "/", len(groups))
    return {k: right[k]["path"] - left[k]["path"] for k in fresh}


if __name__ == "__main__":
    runs = [Path(p) for p in sys.argv[1:]]
    if len(runs) != 4 or len({(p.parent / "sha256.txt").read_bytes() for p in runs}) != 1:
        raise ValueError("specify control, candidate, candidate, control from one image")
    first = paired(runs[0], runs[1])
    second = paired(runs[3], runs[2])
    keys = sorted(first.keys() & second.keys())
    print("both orders", len(keys), "mean delta us", round(mean((first[k]+second[k])/2 for k in keys), 2))
