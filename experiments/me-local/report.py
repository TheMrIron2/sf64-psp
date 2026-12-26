#!/usr/bin/env python3
"""Summarize complete PSPLink captures and check timing controls."""

import argparse
import csv
from collections import defaultdict
from pathlib import Path
from statistics import median

CASES = {
    (0, 512, 0): "register",
    (1, 128, 0): "local 8 KiB overlap",
    (2, 128, 0): "DDR 8 KiB overlap",
    (1, 512, 0): "local 32 KiB overlap",
    (2, 512, 0): "DDR 32 KiB overlap",
    (1, 512, 1): "local 32 KiB delayed",
    (2, 512, 1): "DDR 32 KiB delayed",
}


def summarize(path):
    header, *body, footer = path.read_text().splitlines()
    if not header.endswith("boot=1 errors=0 terminal=6"):
        raise ValueError(f"{path}: worker did not pass startup and acknowledge stop")
    rows = list(csv.DictReader(body))
    if footer != f"# complete count={len(rows)} faults=0":
        raise ValueError(f"{path}: incomplete or faulted capture")
    print(f"{path.parent.name} {header.removeprefix('# ')}")
    if "local=00000000" in header:
        if rows:
            raise ValueError(f"{path}: unexpected timing rows in boot-only arm")
        return

    blocks = defaultdict(dict)
    for row in rows:
        values = {key: int(value) for key, value in row.items()}
        case = tuple(values[key] for key in ("target", "lines", "late"))
        block = values["block"]
        first, last = values["burst_first"], values["burst_last"]
        if values["errors"] or values["overruns"] or case in blocks[block]:
            raise ValueError(f"{path}: invalid timing row {row}")
        if (case[2] and (first or last)) or (not case[2] and not 0 <= first < last <= 12):
            raise ValueError(f"{path}: invalid burst phase {row}")
        blocks[block][case] = values
    if len(blocks) != 12 or any(block.keys() != CASES.keys() for block in blocks.values()):
        raise ValueError(f"{path}: incomplete timing matrix")

    print("  CPU read time by arm in us (median, min–max)")
    for case, name in CASES.items():
        times = [block[case]["cpu_us"] for block in blocks.values()]
        print(f"    {name:23} {median(times):6.1f} ({min(times)}–{max(times)})")

    deltas = defaultdict(list)
    for block in blocks.values():
        def read(target, lines, late):
            return block[target, lines, late]["cpu_us"]

        low = read(2, 128, 0) - read(1, 128, 0)
        high = read(2, 512, 0) - read(1, 512, 0)
        delayed = read(2, 512, 1) - read(1, 512, 1)
        for label, delta in (
            ("overlap 8 KiB DDR − local", low),
            ("overlap 32 KiB DDR − local", high),
            ("delayed 32 KiB DDR − local", delayed),
            ("32 KiB overlap − delayed placement effect", high - delayed),
        ):
            deltas[label].append(delta)
    for name, values in deltas.items():
        print(f"  {name:43} {median(values):6.1f} ({min(values)}–{max(values)}) us")

    register = [block[0, 512, 0] for block in blocks.values()]
    ratio = median(row["me_ticks"] / row["wall_us"] for row in register)
    print(f"  Approximate Count ticks/us from register arm: {ratio:.2f}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="+", type=Path)
    for path in parser.parse_args().captures:
        summarize(path)


if __name__ == "__main__":
    main()
