"""Report workload by tick, simulation signature and interpolation sample."""
import argparse
from collections import Counter, defaultdict
import csv
from pathlib import Path
import runpy
from statistics import mean

from report import Event as E, ms, read_capture, swaps_and_display

actor = runpy.run_path(str(Path(__file__).resolve().parents[1] / "actor-geometry/report.py"))
WINDOW = {"K": (732, 758), "B": (870, 900)}
GROUP = ("scenery", "boss", "sprites", "actors", "items")


def audit(path, rows):
    with (path / "actor-geometry.csv").open() as source:
        header = next(csv.reader(source))
        samples = int(header[1]) + int(header[2])
        if not samples or int(header[4]):
            raise ValueError(header)
        symbols, offsets = actor["load_symbols"](path.parent / "symbols.nm")
        base = int(header[6], 16) - offsets["gRcpSetupDLs"]
        for line in source:
            if line.startswith("address,"):
                break
        leaves = defaultdict(Counter)
        body = defaultdict(Counter)
        for row in csv.DictReader(source, fieldnames=line.strip().split(",")):
            address = int(row["address"], 16) - base
            name = symbols.get(address, hex(address))
            if name == "aLandmasterModelDL" and row["replay"] == "0":
                body[row["outcome"]].update({k: int(row[k]) for k in ("visits", "us", "material_us", "texture_us")})
            leaves[name, row["outcome"]].update({k: int(row[k]) for k in (
                "us", "visits", "commands", "loaded", "lit", "triangles", "rejected", "clipped", "output")})
    print("Fresh and Replay samples", header[1:3])
    print("us/frame visits/frame us/visit commands loaded lit triangles rejected clipped output per visit")
    for key, counts in sorted(leaves.items(), key=lambda x: -x[1]["us"])[:24]:
        n = counts["visits"]
        print(round(counts["us"]/samples), round(n/samples, 2),
              *(round(v/n, 2) for k, v in counts.items() if k != "visits"), *key)
    for outcome, counts in body.items():
        print("Fresh Landmaster", outcome, dict(counts))
    probes = defaultdict(list)
    arcs = defaultdict(Counter)
    player = defaultdict(list)
    for at, event, a, b, c, d, e in rows:
        if event == E.GE_SIGNATURE:
            tick, replay = a, b
        if event == E.SPIKE:
            probes[a].append((b, c, d, e))
            if a == 3:
                arcs[tick, replay][b] += 1
            if a == 4 and b == 4:
                player[tick, replay].append(c)
    for i, name in enumerate(GROUP, 1):
        col = [r[1:] for r in probes[1] if r[0] == i]
        if col:
            print(name, "visits, commands, producer us per tick", *(round(mean(x), 2) for x in zip(*col)))
    if probes[2]:
        print("wall, run clock, interrupt and thread preemptions", *(round(mean(x), 2) for x in zip(*probes[2])))
    if arcs:
        print("Arc exits per presentation", Counter(tuple(sorted(r.items())) for r in arcs.values()))
    if player:
        print("Player material hits / spans by tick",
              [(key, sum(hits), len(hits)) for key, hits in player.items()])
    if probes[6]:
        print("Ground tiles per draw by texture and fallback",
              *(round(mean(x), 2) for x in list(zip(*probes[6]))[:3]))
    for op in sorted({r[0] for r in probes[5]}):
        batches = [r for r in probes[5] if r[0] == op]
        records = sum(r[1] for r in batches)
        total = sum(r[2] for r in batches)
        print(hex(op), "batches, records, us per sample, us per record",
              round(len(batches)/samples, 2), round(records/samples, 2),
              round(total/samples, 2), round(total/records, 2))
    for i, name in actor["SOURCES"].items():
        spans = [r for r in probes[4] if r[0] == i]
        if spans:
            print(name, "material hits / spans, vertices and triangles per sample",
                  sum(x[1] for x in spans), "/", len(spans), round(sum(x[2] for x in spans)/samples, 2),
                  round(sum(x[3] for x in spans)/samples/3, 2))


def capture(path, full):
    meta, rows = read_capture(path)
    print(path)
    if (path / "actor-geometry.csv").exists():
        audit(path, rows)
    first, end = (0, 2**32) if full else WINDOW.get(meta["mode"], (0, 2**32))
    counters = defaultdict(list)
    sample = None
    for _, event, a, b, c, d, e in rows:
        if event == E.GE_SIGNATURE:
            sample = b if first <= a < end else None
        elif sample is not None and event == E.SPIKE and a in (7, 8):
            counters[sample, a].append((b, c, d, e))
    for (replay, kind), data in sorted(counters.items()):
        fields = ("CPU memory internal wall_us" if kind == 7 else "I_miss D_miss writeback")
        print("Replay" if replay else "Fresh", len(data), fields,
              *(round(mean(x)) for x in list(zip(*data))[:len(fields.split())]))
    frames = actor["presentations"](rows)
    ready = [r[0] for r in rows if r[1] == E.ACQUIRE_BEGIN]
    swaps, display = swaps_and_display(rows)
    # the capture can end while the last image waits for the screen
    counts = len(frames), len(ready), len(swaps)
    if max(counts) - min(counts) == 1:
        frames, ready, swaps = (x[:min(counts)] for x in (frames, ready, swaps))
    if len(ready) != len(frames) or len(swaps) != len(frames):
        raise ValueError("incomplete frame")
    selected = {}
    seen = set()
    for f, at, swap in zip(frames, ready, swaps):
        tick, replay, sig, _ = f["signature"]
        if first <= tick < end:
            f["ready"] = at - f["start"]
            key = tick, replay, sig, f["interpolation"]
            if key in selected:
                raise ValueError("duplicate key")
            selected[key] = f
            seen.add(swap[4])
    repeats = pairs = elapsed = 0
    prev = None
    for vi, (at, seq) in display.items():
        if seq in seen and prev in seen and vi == last + 1:
            pairs += 1
            elapsed += at - previous_at
            repeats += seq == prev
        prev, last, previous_at = seq, vi, at
    rate = round(1e6 * (pairs - repeats) / elapsed, 2) if elapsed else None
    print("Selected repeat pairs", repeats, "/", pairs, "changes/s", rate)
    sim, draw = [], []
    start = None
    for at, event, a, b, c, d, e in rows:
        if event == E.SIM_BEGIN:
            start = at
        if event == E.SIM_END and first <= c < end and start is not None:
            sim.append(at-start)
        if event == E.DRAW_GENERATION and first <= b < end:
            draw.append(a)
    ms("Simulation", sim)
    ms("List generation", draw)
    return meta["mode"], selected


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--full", action="store_true")
    args = parser.parse_args()
    modes, runs = zip(*(capture(path, args.full) for path in args.paths))
    if len(set(modes)) != 1:
        parser.error("compare one fixture at a time")
    keys = set.intersection(*(set(run) for run in runs))
    if not keys:
        parser.error("no shared simulation and interpolation samples in the selected window")
    for rep, label in enumerate(("Fresh", "Replay")):
        for path, run in zip(args.paths, runs):
            group = [run[k] for k in keys if k[1] == rep]
            if not group:
                continue
            print(path, label, len(group), "matched of", sum(k[1] == rep for k in run))
            for field in ("frontend", "ready", "ge_wait"):
                ms(field, [f[field] for f in group])
            for field in ("scene", "objects"):
                print(field, "us", *(round(mean(x)) for x in zip(*(f[field] for f in group if field in f))))


if __name__ == "__main__":
    main()
