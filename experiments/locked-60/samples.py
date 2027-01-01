"""Rank functions by sampled time for each stage as CAPTURE FIRST LAST"""

from bisect import bisect_right
from collections import Counter
from pathlib import Path
import re
import struct
import subprocess
import sys

PERIOD = 0.197
SOURCES = "none starfield backdrop ground player reflection scenery boss sprite actor item shots effects reflected details hud".split()
STAGES = {1: "simulation", 2: "fresh", 6: "replay", 0: "between"}


def symbols(elf):
    rows = []
    for line in subprocess.run(["psp-nm", "-S", "-n", "--defined-only", str(elf)], capture_output=True, text=True).stdout.splitlines():
        part = line.split()
        if len(part) == 4 and part[2] in "tTwW":
            rows.append((int(part[0], 16), int(part[1], 16), part[3]))
    return sorted(rows)


def scratchpad(names, build):
    text = (build / "gfx_psp_scratchpad_code.h").read_text()
    table = re.findall(r"\{PspScratchpad_Original(\d+), (\d+)u, (\d+)u", text)
    sources = {name: (at, size) for at, size, name in names}
    rows = []
    for index, size, offset in table:
        at = sources.get(f"PspScratchpad_Original{index}", (0, 0))[0]
        name = next((n for a, _, n in names if a == at and not n.startswith("PspScratchpad")), f"scratch{index}")
        rows.append((0x10000 + int(offset), int(size), name + " [sp]"))
    return rows


def load(folder, build=Path("build/experiments/locked-60/trial")):
    data = (folder / "samples.bin").read_bytes()
    rows = list(struct.iter_unpack("<2I", data))
    names = symbols(folder.parent / "starfox64.psp.elf")
    slide = rows[0][0] - next(a for a, _, n in names if n == "Pace_BootLevel")
    table = sorted(names + scratchpad(names, build))
    starts = [a for a, _, _ in table]

    def find(pc):
        pc &= 0x1FFFFFFF
        at = pc if 0x10000 <= pc < 0x14000 else pc - slide
        i = bisect_right(starts, at) - 1
        if at >= 0 and i >= 0 and at < table[i][0] + max(table[i][1], 4):
            return table[i][2]
        return "kernel" if pc < 0x08800000 else f"unknown"
    return [(find(pc), tag >> 4 & 0xFFFFF, tag & 15, tag >> 24) for pc, tag in rows[1:]]


if __name__ == "__main__":
    folder = Path(sys.argv[1])
    first, last = (int(sys.argv[2]), int(sys.argv[3])) if len(sys.argv) > 3 else (0, 1 << 28)
    rows = [r for r in load(folder) if first <= r[1] <= last]
    ticks = len({r[1] for r in rows})
    print(len(rows), "samples over", ticks, "ticks in ms per tick")
    for stage, title in STAGES.items():
        count = Counter(name for name, _, s, _ in rows if s == stage)
        total = sum(count.values())
        print(f"\n{title} {total * PERIOD / ticks:.2f}")
        for source, n in Counter(r[3] for r in rows if r[2] == stage).most_common() if stage in (2, 6) else ():
            top = Counter(r[0] for r in rows if r[2] == stage and r[3] == source).most_common(4)
            print(f"  {n * PERIOD / ticks:6.3f} [{SOURCES[source]}]", ", ".join(f"{name} {k * PERIOD / ticks:.2f}" for name, k in top))
        for name, n in count.most_common(28):
            print(f"  {n * PERIOD / ticks:6.3f} {name}")
