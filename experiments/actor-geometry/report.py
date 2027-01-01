#!/usr/bin/env python3
"""Summarize actor geometry captures with their matching ELF symbols."""

import argparse
from array import array
from collections import Counter, defaultdict
import csv
from itertools import pairwise
import json
from pathlib import Path
from statistics import mean
import struct
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "experiments/frame-pacing"))
from report import Event, durations, read_capture


SOURCES = {6: "scenery", 7: "boss", 8: "sprite", 9: "actor", 10: "item"}
PHASES = ("vertex", "transform", "clip", "material", "texture", "triangle", "flush", "copy")
GEOMETRY = ("vertex", "clip", "triangle", "copy")
ACTORS = [entry["name"] for entry in json.loads(
    (ROOT / "src/psp/gfx/native_assets.json").read_text())["retained"]["assets"] if entry.get("persistent_actor")]
ACTOR_EVENTS = {
    Event.GE_ACTOR: ("calls", "native", "restored", "leaf"),
    Event.GE_ACTOR_STATE: ("bounds", "draws", "materials", "preparations"),
    Event.GE_ACTOR_PHASES: ("material", "texture", "drain", "slots"),
    Event.GE_ACTOR_DRAWS: ("GU state", "GU draw", "instance", "reserved"),
}


def game_progress(row):
    _, _, tick, state, path, shields, radio = row
    return tick, state, round(struct.unpack("<f", struct.pack("<I", path))[0]), shields, radio


def presentations(rows):
    result = []
    signature = None
    frame = None
    for at, event, a, b, c, d, e in rows:
        if event == Event.GE_SIGNATURE:
            signature = (a, b, c, d)
        elif event == Event.RENDER_BEGIN:
            frame = {"start": at, "signature": signature, "actors": {}}
        elif frame is None:
            continue
        elif event == Event.FRONTEND_END:
            frame["frontend"] = at - frame["start"]
            frame["frontend_end"] = at
        elif event == Event.GE_WAIT_BEGIN and "frontend_end" in frame:
            frame["submit"] = at - frame["frontend_end"]
            frame["ge_start"] = at
        elif event == Event.GE_WAIT_END and "ge_start" in frame:
            frame["ge_wait"] = at - frame["ge_start"]
        elif event == Event.GE_SCENE:
            frame["scene"] = (a, b, c, d, e)
        elif event == Event.TITANIA_OBJECT_SOURCES:
            frame["objects"] = (a, b, c, d, e)
        elif event == Event.TITANIA_FIGHTER:
            frame["fighter"] = (a, b, c, d, e)
        elif event == Event.INTERPOLATION:
            frame["interpolation"] = (d, e, (b - c) if c and d < 65536 else 0)
        elif event == Event.RETAINED_REPLAY:
            frame["retained_replay"] = (a, b, c, d, e)
        elif event in ACTOR_EVENTS:
            frame["actors"].setdefault(a, {}).update(zip(ACTOR_EVENTS[event], (b, c, d, e)))
        elif event == Event.SWAP_END:
            frame["swap"] = at
        elif event == Event.RENDER_END:
            if b and frame["signature"] is not None:
                frame.setdefault("swap", at)
                frame["end"] = at
                result.append(frame)
            frame = None
    return result


def milliseconds(values):
    values = list(values)
    return f"{mean(values) / 1000:.3f}" if values else "—"


def compare_images(reference_dir, folder, reference, candidate):
    for image in sorted(reference_dir.glob("ge-view-*.rgb565")):
        other = folder / image.name
        if not other.exists():
            print(f"{image.name} missing from candidate")
            continue
        tick = int(image.stem.split("-")[2])
        key = tick, int(image.stem.endswith("-replay"))
        left, right = reference.get(key, {}), candidate.get(key, {})
        if ("signature" not in left or "signature" not in right or left["signature"][2] != right["signature"][2] or
                left.get("interpolation") != right.get("interpolation")):
            print(f"{image.name} unmatched interpolation samples {left.get('interpolation')} / {right.get('interpolation')}")
            continue
        a, b = [array("H", path.read_bytes())[4800:] for path in (image, other)]
        if len(a) != len(b):
            raise ValueError(f"{image.name} mismatched framebuffer sizes")
        changes = sum(x != y for x, y in zip(a, b))
        large = sum(any(abs((x >> shift & mask) - (y >> shift & mask)) > 1
                        for shift, mask in ((0, 31), (5, 63), (11, 31))) for x, y in zip(a, b) if x != y)
        print(f"{image.name} {changes}/{len(a)} differing below overlay, "
              f"{large} exceed one RGB565 unit in a channel, sample {left.get('interpolation')}")


def show_window(label, frames, rows, rate="swaps"):
    if len(frames) < 2:
        return
    start, end = frames[0]["swap"], frames[-1]["swap"]
    ticks = [frame["signature"][0] for frame in frames]
    window = [row for row in rows if start < row[0] <= end]
    used = frames[1:]
    print(f"{label}: {(len(used) * 1e6 / (end - start)):.2f} {rate}/s, ticks {ticks[0]}–{ticks[-1]}")
    for replay in (0, 1):
        split = [frame for frame in used if frame["signature"][1] == replay]
        if split:
            phase_us = [milliseconds(frame[name] for frame in split if name in frame)
                        for name in ("frontend", "submit", "ge_wait")]
            phase_us.append(milliseconds(frame["end"] - frame["start"] for frame in split))
            print(f"  {'Fresh' if not replay else 'Replay'} {len(split)} | frontend, submit, GE wait, renderer ms: "
                  f"{' / '.join(phase_us)}")
    for name, labels in (("scene", ("ground", "objects", "player", "effects+shots", "backdrop+HUD")),
                         ("objects", ("scenery", "actor", "boss", "sprite", "item"))):
        if any(name in frame for frame in used):
            print("  " + ", ".join(f"{phase} {milliseconds(frame[name][i] for frame in used if name in frame)} ms"
                                   for i, phase in enumerate(labels)))
    for name, begin, finish in (("simulation task", Event.SIM_BEGIN, Event.SIM_END),
                                ("render backpressure", Event.TASK_WAIT_BEGIN, Event.TASK_WAIT_END),
                                ("game audio update", Event.AUDIO_UPDATE_BEGIN, Event.AUDIO_UPDATE_END),
                                ("audio task", Event.AUDIO_TASK_BEGIN, Event.AUDIO_TASK_END),
                                ("ME wait+completion", Event.ME_WAIT_BEGIN, Event.ME_WAIT_END),
                                ("PCM-space wait", Event.AUDIO_SPACE_BEGIN, Event.AUDIO_SPACE_END)):
        samples = durations(window, begin, finish)
        if samples:
            print(f"  {name} {milliseconds(samples)} ms ({len(samples)})")
    draw = [r[2] for r in window if r[1] == Event.DRAW_GENERATION]
    progress = [game_progress(r) for r in window if r[1] == Event.TITANIA_PROGRESS]
    missed = sum(r[4] for r in window if r[1] == Event.WAKE_END)
    skips = sum(r[5] for r in window if r[1] == Event.WAKE_END)
    print(f"  Display-list generation {milliseconds(draw)} ms (inside simulation); missed deadlines {missed}, failed submits {skips}")
    if progress:
        print(f"  First/last progression (tick, player state, path, shields, radio) {progress[0]} / {progress[-1]}")
        radio = [(before[0], before[-1], after[0], after[-1]) for before, after in pairwise(progress)
                 if before[-1] != after[-1]]
        if radio:
            print(f"  Radio transitions (previous tick, message, next tick, message) {radio}")
    audio = [r for r in rows if r[1] == Event.TITANIA_AUDIO]
    before = next((r for r in reversed(audio) if r[0] <= start), None)
    after = next((r for r in audio if r[0] >= end), None)
    if before and after:
        print(f"  Audio bracketing samples: played +{after[2] - before[2]}, nonzero PCM +{after[3] - before[3]}, "
              f"starvations +{after[4] - before[4]}, output errors +{after[5] - before[5]}")
        pcm = [r for r in rows if r[1] == Event.TITANIA_PCM]
        signal_before = next((r for r in pcm if r[0] >= before[0]), None)
        signal_after = next((r for r in pcm if r[0] >= after[0]), None)
        if signal_before and signal_after:
            print(f"  PCM blocks with signal +{signal_after[4] - signal_before[4]} across the same samples")
    print("  PCM queue bytes at dispatch", dict(sorted(Counter(frame["signature"][3] for frame in used).items())))
    recordings = [frame["retained_replay"] for frame in used if frame.get("retained_replay", (0,))[0] == 1]
    replays = [frame["retained_replay"] for frame in used if frame.get("retained_replay", (0,))[0] == 2]
    if recordings:
        print(f"  Fresh records {mean(row[1] for row in recordings):.2f} leaves and "
              f"{mean(row[2] for row in recordings):.2f} spans/frame, "
              f"arena peak {max(row[3] for row in recordings):,}/{recordings[0][4]:,} bytes")
    if replays:
        print(f"  Native replay {mean(row[1] for row in replays):.2f} leaves and "
              f"{mean(row[2] for row in replays):.2f} spans/frame, "
              f"{mean(row[3] for row in replays):.1f} reused and "
              f"{mean(row[4] for row in replays):.1f} relit vertices/frame")
    faults = [r[2:] for r in window if r[1] == Event.TITANIA_ME_FAULT]
    if faults:
        print("  ME retirement events (error, pending, state, result, job start)", faults)
    fighter = [frame["fighter"] for frame in used if "fighter" in frame]
    if fighter:
        labels = ("calls", "admitted", "restored slots", "bounds rejects")
        print("  Fighter per presentation " + ", ".join(f"{name} {mean(r[i] for r in fighter):.2f}"
                                                               for i, name in enumerate(labels))
              + f", complete leaf {milliseconds(r[4] for r in fighter)} ms")
    actor_ids = sorted({key for frame in used for key in frame["actors"]})
    for key in actor_ids:
        stats = [frame["actors"].get(key, {}) for frame in used]
        sample = [row for row in stats if "material" in row]
        labels = ("calls", "native", "bounds", "restored", "draws", "materials", "preparations")
        counts = ", ".join(f"{name} {mean(row.get(name, 0) for row in stats):.2f}" for name in labels)
        print(f"  {ACTORS[key]} per presentation {counts}, leaf {milliseconds(row.get('leaf', 0) for row in stats)} ms")
        if sample:
            names = ("material", "texture", "drain", "slots", "GU state", "GU draw", "instance")
            phases = ", ".join(f"{name} {milliseconds(row[name] for row in sample)}" for name in names)
            print(f"    Phase ms on {len(sample)} sampled presentations | {phases}")


def load_symbols(path):
    if not path.exists():
        return {}, {}
    symbols = {}
    for row in path.read_text().splitlines():
        columns = row.split()
        if len(columns) == 4 and columns[2] in "DBRdbr":
            symbols[int(columns[0], 16)] = columns[-1]
    return symbols, {name: address for address, name in symbols.items()}


def object_names():
    import re

    header = (ROOT / "include/sf64object.h").read_text()
    return {int(i): name for i, name in re.findall(r"/\*\s*(\d+)\s*\*/\s*(OBJ_\w+)", header)}


def leaf_report(folder, limit, base):
    path = folder / "actor-geometry.csv"
    if not path.exists():
        return
    symbols, offsets = load_symbols(folder.parent / "symbols.nm")
    names = object_names()
    with path.open(newline="") as handle:
        header = next(csv.reader(handle))
        samples = [int(x) for x in header[1:3]]
        if len(header) > 5 and "gRcpSetupDLs" in offsets:
            base = int(header[6], 16) - offsets["gRcpSetupDLs"]
        object_visits = {}
        for line in handle:
            if not line.startswith("object,"):
                break
            _, obj, fresh, replay = line.strip().split(",")
            object_visits[int(obj)] = (int(fresh), int(replay))
        data = list(csv.DictReader(handle, fieldnames=line.strip().split(",")))
    print(f"Leaf samples fresh/replay {samples[0]}/{samples[1]}, overflow {header[4]}, symbol base {base:#x}")
    objects = defaultdict(Counter)
    leaves = defaultdict(Counter)
    outcomes = defaultdict(Counter)
    states = defaultdict(set)
    slots = defaultdict(lambda: [0, 0])
    light_masks = defaultdict(int)
    counters = ("visits", "us", "loaded", "lit", "triangles", "rejected", "clipped", "output", "restored", "skipped",
                *(f"{phase}_us" for phase in PHASES))
    for row in data:
        address = int(row["address"], 16)
        obj, source = (int(row[key]) for key in ("object", "source"))
        name = symbols.get(address - base, f"{address:#x} ({row['raw']})")
        key = source, obj, name
        light_masks[key] |= int(row.get("light_mask", "0"), 16)
        cost = {k: int(row[k]) for k in counters}
        outcomes[key][row["outcome"]] += cost["visits"]
        states[key].add((int(row["geometry"], 16), int(row["lights"]), int(row["combine"])))
        for i, slot_field in enumerate(("slot_in", "slot_out")):
            slots[key][i] |= int(row[slot_field], 16)
        objects[source, obj].update(cost)
        leaves[key].update(cost)
    total = sum(samples)
    if not total:
        return

    def geometry(row):
        return sum(row[f"{phase}_us"] for phase in GEOMETRY)

    def description(source, obj):
        return SOURCES.get(source, str(source)) + " " + names.get(obj, str(obj))

    def per_frame(cost):
        return cost / total / 1000

    print("Object classes by exclusive list time (includes state lists), ms/presentation")
    for (source, obj), row in sorted(objects.items(), key=lambda item: -item[1]["us"])[:limit]:
        instances = sum(object_visits.get(obj, (0, 0))) / total
        print(f"  {description(source, obj):38} {per_frame(row['us']):6.3f} total, "
              f"{per_frame(geometry(row)):6.3f} geometry scopes, {instances:.2f} producer visits")
    print("Geometry leaves by measured geometry scopes, ms/presentation")
    candidates = [(key, row) for key, row in leaves.items() if row["loaded"] or row["triangles"]]
    for key, row in sorted(candidates, key=lambda item: -geometry(item[1]))[:limit]:
        source, obj, name = key
        out = ", ".join(f"{mode} {visits}" for mode, visits in outcomes[key].most_common())
        state = ", ".join(f"{geo:06x}/L{lights}/C{combine & 255}{'+AOT' if combine & 256 else ''}"
                          for geo, lights, combine in sorted(states[key]))
        work = " / ".join(f"{row[k] / row['visits']:.1f}" for k in counters[2:8])
        print(f"  {name}  {description(source, obj)}  {row['visits'] / total:.2f} calls/presentation")
        print(f"    total {per_frame(row['us']):.3f}, geometry scopes {per_frame(geometry(row)):.3f}; "
              + ", ".join(f"{p} {per_frame(row[p + '_us']):.3f}" for p in PHASES))
        print(f"    per call loaded/lit/triangles/rejected/clipped/output {work}; "
              f"slots in/out {slots[key][0]:016x}/{slots[key][1]:016x}, restored/skipped {row['restored']}/{row['skipped']}")
        print(f"    {out}; geometry/light count/combiner {state}")
        if light_masks[key]:
            print(f"    Effective directional lights at load {', '.join(str(i) for i in range(8) if light_masks[key] & (1 << i))}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folders", type=Path, nargs="+")
    parser.add_argument("--ticks", type=int, nargs=2)
    parser.add_argument("--leaves", type=int, default=12)
    parser.add_argument("--base", type=lambda text: int(text, 0), default=0x08804000)
    parser.add_argument("--compare", action="store_true", help="compare every arm to the first arm")
    parser.add_argument("--images", action="store_true", help="compare captured framebuffers at matched samples")
    args = parser.parse_args()
    if args.images and not args.compare:
        parser.error("--images requires --compare")
    reference = None
    for folder in args.folders:
        meta, rows = read_capture(folder)
        frames = presentations(rows)
        selected = frames if not args.ticks else [f for f in frames if args.ticks[0] <= f["signature"][0] < args.ticks[1]]
        print(f"\n{folder}\n{meta}")
        rate = "render returns" if meta.get("backend", "").lower() == "pspgl" else "swaps"
        show_window("Selected", selected, rows, rate)
        if len(selected) > 30:
            worst = max(range(len(selected) - 30), key=lambda i: selected[i + 30]["swap"] - selected[i]["swap"])
            show_window("Worst 30 intervals", selected[worst:worst + 31], rows, rate)
            intervals = sorted(b["swap"] - a["swap"] for a, b in pairwise(selected))
            print(f"p95/p99/max interval ms {intervals[len(intervals) * 95 // 100] / 1000:.3f} / "
                  f"{intervals[len(intervals) * 99 // 100] / 1000:.3f} / {intervals[-1] / 1000:.3f}")
        leaf_report(folder, args.leaves, args.base)
        if args.compare:
            signatures = {frame["signature"][:2]: frame for frame in selected}
            images = {frame["signature"][:2]: frame for frame in frames}
            if reference is None:
                reference = signatures
                image_reference = folder, images
            else:
                common = signatures.keys() & reference.keys()
                matched = [key for key in common if signatures[key]["signature"][2] == reference[key]["signature"][2]]
                for replay in (0, 1):
                    pairs = [(reference[key], signatures[key]) for key in matched if key[1] == replay]
                    print(f"Matched {'fresh' if not replay else 'replay'} {len(pairs)}/{sum(k[1] == replay for k in common)}")
                    for phase in ("frontend", "ge_wait"):
                        print(f"  Candidate minus control {phase} ms "
                              + milliseconds(b[phase] - a[phase] for a, b in pairs if phase in a and phase in b))
                    print("  Candidate minus control renderer ms " +
                          milliseconds((b["end"] - b["start"]) - (a["end"] - a["start"]) for a, b in pairs))
                    same_sample = [(a, b) for a, b in pairs if a.get("interpolation") == b.get("interpolation")]
                    print(f"  Same interpolation sample {len(same_sample)}/{len(pairs)}, frontend delta ms " +
                          milliseconds(b["frontend"] - a["frontend"] for a, b in same_sample))
                if args.images:
                    compare_images(image_reference[0], folder, image_reference[1], images)


if __name__ == "__main__":
    main()
