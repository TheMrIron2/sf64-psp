"""Extract complete sampled lists from the campaign diagnostic."""
from collections import Counter, defaultdict
from pathlib import Path
import struct
import sys


def lists(folder):
    meta = dict(line.split("=") for line in (folder / "frame-pacing.done").read_text().splitlines())
    assert [int(meta[k]) for k in ("dropped", "cpu_mhz", "audio_start", "audio_end",
                                   "me_start", "me_end", "quality")] == [0,333,2,2,1,1,1]
    raw = (folder / "frame-pacing.bin").read_bytes()
    assert len(raw) == int(meta["rows"]) * 28
    jobs = {}
    commands = defaultdict(list)
    for _, event, a,b,c,d,e in struct.iter_unpack("<7I", raw):
        if event == 32 and b:
            jobs[d] = c
        if event == 39:
            commands[a].extend([(b,c),(d,e)])
    assert jobs.keys() == commands.keys()
    for serial, n in jobs.items():
        assert n <= 1024 and len(commands[serial]) == n + n%2
        yield commands[serial][:n]


def spans(data, allowed):
    import ctypes as c
    import subprocess
    lib = Path("build/experiments/vme-agu/classify.so")
    subprocess.run(["cc", "-Wall", "-O2", "-shared", "-fPIC", "-x", "c",
                    str(Path(__file__).with_name("classify.h")), "-o", str(lib)], check=True)
    span = c.CDLL(str(lib.resolve())).span
    for job in data:
        i = 0
        while i < len(job):
            if job[i][0] >> 24 == 19:
                commands = b"".join(struct.pack("<II", *pair) for pair in job[i:])
                size = span(commands, len(job)-i, 176, allowed)
                if size:
                    assert i >= 2 and job[i-2][0] >> 24 == 18 and job[i-1][0] >> 24 == 22
                    yield job[i-2:i+size]
                    i += size
                    continue
            i += 1


def voices(group):
    return sum(x >> 24 == 19 for x,y in group)


if __name__ == "__main__":
    groups = []
    for name in sys.argv[1:]:
        data = list(lists(Path(name)))
        ops = Counter(x >> 24 for job in data for x,y in job)
        print(name, len(data), ops)
        print(Counter((hex(x & 0xffffff), hex(y)) for job in data for x,y in job if x >> 24 == 19))
        for mask in (0, 3):
            batch = list(spans(data, mask))
            print("mask", mask, "voices", sum(map(voices, batch)), "runs", Counter(map(voices, batch)))
        groups.extend(batch)
    longest = max(groups, key=voices)
    print("longest", voices(longest), len(longest))
    with Path("build/experiments/vme-agu/commands.h").open("w") as out:
        print("static const Command workload[] = {", file=out)
        for x,y in longest:
            if x >> 24 in (1, 11, 15, 20):
                y = 0
            print(f"    {{0x{x:08x}, 0x{y:08x}}},", file=out)
        print("};", file=out)
