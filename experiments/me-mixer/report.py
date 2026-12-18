#!/usr/bin/env python3
"""Check mixer placement, service, digests and matched Bolse frames."""

import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass
from itertools import pairwise
from pathlib import Path
from random import Random
from statistics import mean, median, quantiles
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "experiments/frame-pacing"))

from latency import frames
from report import Event, read_capture, swaps_and_display


@dataclass
class Trial:
    path: Path
    identity: tuple
    heavy: dict
    digests: list
    metrics: tuple


def read_trial(path, verify=False, heavy_ticks=(870, 900), stack_floor=0x803F0000):
    meta, rows = read_capture(path)
    options = int(meta["options"])
    copy_backed, audit, transitions, resident = (bool(options & (1 << bit)) for bit in (27, 28, 29, 30))
    local = copy_backed or resident
    jobs = [row[2:] for row in rows if row[1] == Event.ME_JOB]
    waits = [row[2:] for row in rows if row[1] == Event.ME_WAIT_END]
    digests = [row[2:] for row in rows if row[1] == Event.ME_DETAIL]
    modes = [row[2:6] for row in rows if row[1] == Event.AUDIO_CHECK]
    if (not jobs or len(waits) != len(jobs) or bool(digests) != audit or
            (audit and not verify and len(digests) != len(jobs)) or any(not row[-1] for row in digests)):
        raise ValueError(f"{path}: missing mixer jobs or final PCM digests")
    expected_copies = len(jobs) if copy_backed else int(resident and transitions)
    if (sum(bool(copy) for _, copy, _, _, _ in jobs) != expected_copies or
            any(bool(address) != local or not 0 < mixer <= service or
                service < copy + mixer for address, copy, mixer, service, _ in jobs)):
        raise ValueError(f"{path}: incorrect placement or timing")
    if (any(address and (address & 63 or not stack_floor <= address <= 0x803FE300)
            or not stack_floor <= sp < 0x80400000 for address, _, _, _, sp in jobs)
            or any(row[1] or row[3] for row in waits)):
        raise ValueError(f"{path}: unexpected stack address or VME failure")
    if any(int(meta[key]) for key in ("me_error", "audio_errors")):
        raise ValueError(f"{path}: ME or audio fault")
    if any(row[1] == Event.TITANIA_ME_FAULT for row in rows):
        raise ValueError(f"{path}: worker retired")
    if verify:
        if not local or len(digests) < len(jobs) // 8 or any(
                not bytes_written or differences or not groups or not voices or passed != 1
                for bytes_written, differences, groups, voices, passed in digests):
            raise ValueError(f"{path}: incomplete or failed identical-job comparisons")
        print(f"{path.parent.name}/{path.name} exact state, history, reverb and PCM in {len(digests)} jobs, "
              f"{min(row[0] for row in digests)}–{max(row[0] for row in digests)} snapshot bytes/job")
    if transitions and [mode[2] for mode in modes] != [2, 0, 1, 2]:
        raise ValueError(f"{path}: expected Async → Off → Sync → Async, got {modes}")
    if not transitions and (modes or int(meta["starvations"])):
        raise ValueError(f"{path}: unexpected audio transition or starvation")
    release = path / "mixer-resident.done"
    if release.exists():
        final = dict(line.split("=", 1) for line in release.read_text().splitlines())
        expected = 1 + int(transitions) if resident else 0
        rejected = int(resident and bool(options & (1 << 26)))
        if (any(final[key] != str(expected) for key in ("imports", "requests", "acks")) or
                final["exports"] != str(expected - rejected) or final["stale"] != str(rejected) or
                final["error"] != str(-3 * rejected) or final["mode"] != str(1 + rejected) or
                bool(int(final["import_ticks"])) != bool(expected) or
                bool(int(final["export_ticks"])) != bool(expected - rejected) or
                final["complete"] != "1"):
            raise ValueError(f"{path}: residency ownership or transfer count mismatch")
        print(f"  release imports/exports={final['imports']}/{final['exports']} "
              f"import/export ticks={final['import_ticks']}/{final['export_ticks']}")
    elif resident:
        raise ValueError(f"{path}: missing resident release acknowledgement")

    swaps, display = swaps_and_display(rows)
    intervals = [y[0] - x[0] for x, y in pairwise(swaps)]
    worst = max(y[0] - x[0] for x, y in zip(swaps, swaps[30:]))
    known = [(left[1], right[1]) for (a, left), (b, right) in pairwise(display.items())
             if b == a + 1 and None not in (left[1], right[1])]
    signatures = {(a, b): c for _, event, a, b, c, _, _ in rows if event == Event.GE_SIGNATURE}
    phases = {}
    tick = None
    for _, event, _, b, c, d, e in rows:
        if event == Event.DISPATCH:
            tick = (d, c)
        elif event == Event.INTERPOLATION and tick:
            phases[tick] = (d, e)
    heavy = {}
    for frame in frames(rows):
        if not frame["replay"] and heavy_ticks[0] <= frame["tick"] < heavy_ticks[1]:
            key = frame["tick"], 0
            heavy[key] = (signatures[key], phases[key], frame["size"], frame["front"])

    def p99(values):
        return quantiles(values, n=100, method="inclusive")[98]

    # The standalone probe calibrated approximately 221 Count ticks per us at 222 MHz
    clocks = int(meta["cpu_mhz"]), int(meta["bus_mhz"])
    ticks_per_us = {222: 220.87, 333: 331.32}[clocks[0]]
    times = [[job[i] / ticks_per_us for job in jobs] for i in (1, 2, 3)]
    audio = tuple(int(meta[key]) for key in ("played", "pcm_nonsilent", "pcm_sampled", "starvations"))
    lead = min(row[3] for row in rows if row[1] == Event.AUDIO_SPACE_END)
    print(f"{path.parent.name}/{path.name} clocks={clocks} aspect={meta['display']} local={local} resident={resident} "
          f"audit={audit} jobs={len(jobs)} jobs_with_copy={expected_copies} "
          f"arena={jobs[0][0]:08x} sampled_sp={min(job[-1] for job in jobs):08x} "
          f"groups={sum(row[2] for row in waits)} voices={sum(row[4] for row in waits)}")
    print(f"  copy/mixer/service mean ms {' / '.join(f'{mean(t)/1000:.3f}' for t in times)} "
          f"service p99 {p99(times[-1])/1000:.3f} lead min {lead} "
          f"played {audio[0]} non-silent {audio[1]}/{audio[2]} starvations {audio[3]}")
    if modes:
        print(f"  mode transitions {modes}")
    fresh = mean(frame[-1] for frame in heavy.values()) / 1000
    misses = sum(row[4] for row in rows if row[1] == Event.WAKE_END)
    repeat = sum(a == b for a, b in known)
    swap_p99 = p99(intervals) / 1000
    print(f"  swaps/s={1e6/mean(intervals):.2f} worst/s={30e6/worst:.2f} "
          f"swap_p99={swap_p99:.3f} ms misses={misses} repeats={repeat}/{len(known)} "
          f"heavy Fresh={fresh:.3f} ms ({len(heavy)} ticks)")
    config = tuple(meta[key] for key in ("cpu_mhz", "bus_mhz", "display", "quality",
                                         "backend", "mode", "first_tick", "end_tick"))
    identity = config, options & ~((1 << 27) | (1 << 30)), (path.parent / "sha256.txt").read_text()
    metrics = mean(times[-1]) / 1000, swap_p99, misses, repeat, worst / 1000
    return Trial(path, identity, heavy, digests, metrics)


def compare(control, candidate):
    if control.identity != candidate.identity:
        raise ValueError(f"{candidate.path}: binary or fixture settings differ from {control.path}")
    old_path, old, old_digest = control.path, control.heavy, control.digests
    new_path, new, new_digest = candidate.path, candidate.heavy, candidate.digests
    common = old.keys() & new.keys()
    matched = [tick for tick in sorted(common) if old[tick][:3] == new[tick][:3]]
    if not matched:
        raise ValueError(f"{new_path}: no matched heavy Fresh frames")
    delta = mean(new[tick][-1] - old[tick][-1] for tick in matched) / 1000
    metrics = [b - a for a, b in zip(control.metrics, candidate.metrics)]
    print(f"{new_path.parent.name}/{new_path.name} minus {old_path.parent.name}/{old_path.name}")
    print(f"  matched heavy Fresh={len(matched)}/{len(common)} delta={delta:+.3f} ms "
          f"service={metrics[0]:+.3f} ms swap_p99={metrics[1]:+.3f} ms "
          f"misses={metrics[2]:+d} repeats={metrics[3]:+d} worst_30={metrics[4]:+.3f} ms")
    if old_digest and new_digest:
        prior = defaultdict(Counter)
        after = defaultdict(Counter)
        for digest in old_digest:
            prior[digest[:2]][digest[2:]] += 1
        for digest in new_digest:
            after[digest[:2]][digest[2:]] += 1
        common = prior.keys() & after.keys()
        paired = sum(min(prior[key].total(), after[key].total()) for key in common)
        equal = sum((prior[key] & after[key]).total() for key in common)
        print(f"  equal state/history/PCM digests {equal}/{paired} matched jobs "
              f"from {len(old_digest)}/{len(new_digest)} jobs")
        if not paired:
            print("  Digest comparison cannot establish audio equivalence for these captures")
        if equal != paired:
            raise ValueError(f"{new_path}: matched audio inputs produced different digests")
    return (delta, *metrics)


def paired_summary(pairs):
    rng = Random(1)
    count = len(pairs)
    samples = [rng.choices(range(count), k=count) for _ in range(10000)]
    labels = ("heavy Fresh ms", "service ms", "swap p99 ms",
              "scheduler misses", "known repeats", "worst 30 swap intervals ms")
    print(f"Paired deltas across {count} reset blocks")
    for label, values in zip(labels, zip(*pairs)):
        boot = [sum(values[i] for i in indices) / count for indices in samples]
        cuts = quantiles(boot, n=40, method="inclusive")
        lower, upper = cuts[0], cuts[-1]
        print(f"  {label:27} median={median(values):+.3f} range=({min(values):+.3f}, {max(values):+.3f}) "
              f"mean={mean(values):+.3f} 95% interval=({lower:+.3f}, {upper:+.3f})")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="+", type=Path)
    parser.add_argument("--paired", action="store_true", help="compare successive control/candidate pairs")
    parser.add_argument("--verify", action="store_true", help="check the sparse identical-job replay build")
    args = parser.parse_args()
    if args.paired and args.verify:
        parser.error("--verify reports one paired execution within each sampled job")
    runs = [read_trial(path, args.verify) for path in args.captures]
    if args.paired:
        if len(runs) % 2:
            parser.error("--paired requires an even number of captures")
        pairs = [compare(control, candidate) for control, candidate in zip(runs[::2], runs[1::2])]
        if len(pairs) > 1:
            paired_summary(pairs)
