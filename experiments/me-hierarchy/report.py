#!/usr/bin/env python3
"""Check the ME hierarchy matrix and report medians in Count ticks."""

import argparse
from collections import defaultdict
import csv
from pathlib import Path
from statistics import median

WORDS = (256, 1024, 2048, 3072, 4096, 6144, 8192)
ALIASES = ("DDR cached", "DDR uncached", "eDRAM cached", "eDRAM uncached")


def report(path):
    header, *body, footer = path.read_text().splitlines()
    if not header.endswith("status=3 errors=0") or footer != "# complete count=224":
        raise ValueError(f"{path}: incomplete or faulted capture")
    cells = defaultdict(dict)
    for row in csv.DictReader(body):
        data = {field: int(value) for field, value in row.items()}
        key = data["words"], data["alias"]
        if data["round"] in cells[key] or any(value <= 0 for value in (data["chase"], data["stream"], data["cold"])):
            raise ValueError(f"{path}: repeated or invalid sample {data}")
        cells[key][data["round"]] = data
    expected = {(words, alias) for words in WORDS for alias in range(len(ALIASES))}
    if set(cells) != expected or any(set(rows) != set(range(8)) for rows in cells.values()):
        raise ValueError(f"{path}: missing samples")

    print(path.parent.name, header.removeprefix("# "))
    print("KiB location         chase/load   warm/word   cold/word   update+flush/line")
    for words in WORDS:
        for alias, name in enumerate(ALIASES):
            samples = cells[words, alias].values()
            lines = words // 16
            hops = lines * (16384 // lines)
            reads = words * (65536 // words)
            chase = median(s["chase"] for s in samples) / hops
            warm = median(s["stream"] for s in samples) / reads
            cold = median(s["cold"] for s in samples) / words
            write = median(s["store"] + s["flush"] for s in samples) / lines
            print(f"{words/256:>3.0f} {name:16} {chase:>10.2f} {warm:>11.2f} {cold:>11.2f} {write:>19.2f}")
    print()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="+", type=Path)
    for capture in parser.parse_args().captures:
        report(capture)
