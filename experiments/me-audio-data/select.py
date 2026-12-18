#!/usr/bin/env python3
"""Choose whole prepared samples using observed load traffic and a fixed arena."""

import argparse
from collections import Counter
import csv
import json
from pathlib import Path

BUDGET = 128 * 1024
MAX_SPANS = 32


def read_census(path):
    header, *body, footer = path.read_text().splitlines()
    info = dict(field.split("=") for field in header.removeprefix("# ").split())
    rows = [{key: int(value) for key, value in item.items()} for item in csv.DictReader(body)]
    if (footer != f"# complete count={len(rows)}" or int(info["reads"]) != sum(row["reads"] for row in rows)
            or int(info["pool_bytes"]) != sum(row["allocation"] for row in rows)
            or len({row["offset"] for row in rows}) != len(rows)):
        raise ValueError(f"{path}: inconsistent census")
    return info, rows


def select(rows):
    # Key each solution by allocated cache lines and sample count
    states = {(0, 0): (0, 0, ())}
    for row in rows:
        if not row["reads"]:
            continue
        lines = (row["allocation"] + 63) // 64
        for (used, count), (traffic, loads, offsets) in list(states.items()):
            key = used + lines, count + 1
            if key[0] * 64 > BUDGET or key[1] > MAX_SPANS:
                continue
            value = traffic + row["bytes"], loads + row["reads"], (*offsets, row["offset"])
            if value > states.get(key, (-1, 0, ())):
                states[key] = value
    key, (_, _, offsets) = max(states.items(), key=lambda item: (*item[1][:2], -item[0][0], -item[0][1]))
    return offsets, key[0] * 64


def coverage(path, offsets):
    info, rows = read_census(path)
    totals = Counter()
    kept = Counter()
    for row in rows:
        totals.update(loads=row["reads"], bytes=row["bytes"])
        if row["offset"] in offsets:
            kept.update(loads=row["reads"], bytes=row["bytes"])
    return dict(info, covered=dict(kept), totals=dict(totals))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("training", type=Path)
    parser.add_argument("output", type=Path, help="directory for the manifest and coverage report")
    parser.add_argument("--holdout", type=Path)
    args = parser.parse_args()
    _, rows = read_census(args.training)
    offsets, size = select(rows)
    args.output.mkdir(parents=True, exist_ok=True)
    (args.output / "pcm-plan.inc").write_text("".join(f"    0x{offset:x},\n" for offset in offsets))
    result = {
        "capacity": BUDGET, "occupied": size, "samples": [row for row in rows if row["offset"] in offsets],
        "training": coverage(args.training, offsets),
    }
    if args.holdout:
        result["holdout"] = coverage(args.holdout, offsets)
    report = json.dumps(result, indent=2)
    (args.output / "pcm-plan.json").write_text(report + "\n")
    print(report)
