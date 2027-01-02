"""Summarize two Corneria ME profiler captures."""

import argparse
from collections import Counter
import math
from pathlib import Path
import struct
from statistics import median


HEADER = struct.Struct("<16I")
FRAME = struct.Struct("<5I")
JOB = struct.Struct("<5Ii")
MASK = (1 << 32) - 1


def capture(path):
    data = path.read_bytes()
    version, frames, jobs, drops, first, last, audio_start, audio_end, me_start, me_end, \
        error, cpu, bus, submitted, starved, errors = HEADER.unpack_from(data)
    split = HEADER.size + frames * FRAME.size
    if version != 1 or len(data) != split + jobs * JOB.size:
        raise ValueError(f"{path}: unexpected capture format or file length")
    if drops or first != 520 or not 3000 <= last <= 6200:
        raise ValueError(f"{path}: incomplete capture ({first}–{last}, {drops} drops)")
    if (audio_start, audio_end, me_start, me_end, error, cpu, bus) != (2, 2, 1, 1, 0, 222, 111):
        raise ValueError(f"{path}: Async ME audio or clock settings were not maintained")
    return (list(FRAME.iter_unpack(data[HEADER.size:split])),
            list(JOB.iter_unpack(data[split:])), (submitted, starved, errors), (first, last))


def distribution(values, divisor):
    ordered = sorted(values)
    p95 = ordered[math.ceil(0.95 * len(ordered)) - 1]
    p99 = ordered[math.ceil(0.99 * len(ordered)) - 1]
    return " / ".join(f"{value / divisor:.3f}" for value in (median(ordered), p95, p99, ordered[-1]))


def summarize(frames, jobs, output, window, *, cycles=True):
    presented = [(start + duration) & MASK for _, _, start, duration, shown in frames if shown]
    gaps = [(then - now) & MASK for now, then in zip(presented, presented[1:])]
    elapsed = sum(gaps) / 1e6
    good = [job for job in jobs if job[-1] == 0]
    counts = [row[2] for row in good]
    commands = sum(row[1] for row in good)
    ticks_by_mode = Counter({tick: mode for tick, mode, *_ in frames}.values())
    work = {
        "ME work (thousands of CP0 count ticks)": distribution(counts, 1000) if all(counts) else "Unavailable",
        "ME count ticks per command": f"{sum(counts) / commands:.2f}" if all(counts) else "Unavailable",
    } if cycles else {}
    return {
        "Gameplay tick window": f"{window[0]}–{window[1] - 1}",
        "GFX tasks / presentations": f"{len(frames)} / {len(presented)}",
        "Presentation span (s)": f"{elapsed:.3f}",
        "Presentations/s": f"{len(gaps) / elapsed:.3f}",
        "GFX task time (ms)": distribution([row[3] for row in frames], 1000),
        "Presentation gap (ms)": distribution(gaps, 1000),
        "Presentation gaps >34 / >50 ms": f"{sum(x > 34000 for x in gaps)} / {sum(x > 50000 for x in gaps)}",
        "ME batches / command count": f"{len(good)} / {commands}",
        "Batches with VME output / VME groups": f"{sum(row[3] > 0 for row in good)} / {sum(row[3] for row in good)}",
        **work,
        "Submission to collection (ms)": distribution([row[4] for row in good], 1000),
        "PCM submissions / starvation / output errors": " / ".join(map(str, output)),
        "ME errors": str(len(jobs) - len(good)),
        "Gameplay ticks by level mode": ", ".join(
            f"{mode}: {count}" for mode, count in sorted(ticks_by_mode.items())
        ),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pre_mist", type=Path)
    parser.add_argument("current", type=Path)
    args = parser.parse_args()
    before = summarize(*capture(args.pre_mist))
    after = summarize(*capture(args.current))
    print("Distributions show median / p95 / p99 / max.")
    print()
    print("| Measure | Pre-MIST | MIST+VME |")
    print("| --- | ---: | ---: |")
    for metric, value in before.items():
        print(f"| {metric} | {value} | {after[metric]} |")


if __name__ == "__main__":
    main()
