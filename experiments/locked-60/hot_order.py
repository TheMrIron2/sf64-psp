"""Rank busy functions outside the fixed layout plan as CAPTURE... and write src/psp/hot_order.txt

Every capture has to come from the sampler. The names come from the last trial build."""

from bisect import bisect_right
from collections import Counter
import json
from pathlib import Path
import re
import sys

import samples

BUILD = Path("build/experiments/locked-60/trial")
SKIP = {"Idle_ThreadEntry", "_svfprintf_r"}
# whole library files that are too large to move for one function
LARGE = ("message_queue", "tnl_scalar", "native_mesh")
AUDIO = re.compile(r"Audio|psp_audio|partial_mix")
FLOOR = 0.0000195

plan = json.loads((BUILD / "gfx-layout-aquas.json").read_text())
fixed = {f["name"] for chunk in plan["chunks"] for f in chunk["functions"]}
elf = samples.symbols(BUILD / "starfox64.layout-control.elf")
size = {name: length for _, length, name in elf}
address = {name: at for at, _, name in elf}
link = (BUILD / "starfox64.layout-control.map").read_text()
link = link[link.index("Linker script and memory map"):]
sections = {int(m[2], 16): (m[1], m[4]) for m in
            re.finditer(r"^ (\.text\S*)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+) (\S+)", link, re.M) if int(m[3], 16)}
starts = sorted(sections)


def entry(name):
    section, owner = sections[starts[bisect_right(starts, address[name]) - 1]]
    if section != ".text":
        return re.sub(r"(\.(constprop|isra|part)\.\d+)+$", "", section[6:])
    if any(part in owner for part in LARGE):
        return None
    member = re.match(r"\S*?([^/]+\.a)\((\S+)\)", owner)
    return "*%s:%s" % member.groups() if member else "*/" + owner.split("/")[-1]


simulation, render = Counter(), Counter()
for folder in map(Path, sys.argv[1:]):
    rows = samples.load(folder)
    ticks = len({row[1] for row in rows})
    for name, _, stage, _ in rows:
        # simulation that starts early is sampled between images
        if stage in (0, 1, 2, 6) and name in size and name not in fixed and name not in SKIP:
            (simulation if stage < 2 else render)[name] += samples.PERIOD / ticks / (len(sys.argv) - 1)

groups = {"render": {}, "simulation": {}, "audio": {}}
for title, own, other in (("simulation", simulation, render), ("render", render, simulation)):
    for name, ms in sorted(own.items(), key=lambda pair: -pair[1] / max(64, size[pair[0]])):
        line = entry(name)
        if ms < 0.006 or other[name] > ms or ms / size[name] < FLOOR or not line:
            continue
        if not any(line in group for group in groups.values()):
            groups["audio" if AUDIO.match(name) else title][line] = size[name]
text = ("# busy functions outside the fixed layout plan in order of time per byte\n"
        "# made by experiments/locked-60/hot_order.py\n")
for title, group in groups.items():
    print(title, len(group), sum(group.values()), "bytes")
    text += f"\n# {title}\n" + "".join(line + "\n" for line in group)
Path("src/psp/hot_order.txt").write_text(text, newline="\n")
