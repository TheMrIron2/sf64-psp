#!/usr/bin/env python3
"""Summarize GU frame pacing captures and optionally export the raw events."""

import argparse
from bisect import bisect_right
from collections import Counter, defaultdict
import csv
from enum import IntEnum
from itertools import pairwise
from pathlib import Path
from statistics import mean, quantiles
import struct
import sys


class Event(IntEnum):
    VBLANK = 1
    WAKE = 2
    SIM_BEGIN = 3
    SIM_END = 4
    CONTROLLER_BEGIN = 5
    CONTROLLER_END = 6
    TASK_WAIT_BEGIN = 7
    TASK_WAIT_END = 8
    INTERPOLATION = 9
    DISPATCH = 10
    RENDER_BEGIN = 11
    FRONTEND_END = 12
    GE_WAIT_BEGIN = 13
    GE_WAIT_END = 14
    SWAP_BEGIN = 15
    SWAP_END = 16
    RENDER_END = 17
    WAKE_END = 18
    AUDIO_UPDATE_BEGIN = 19
    AUDIO_UPDATE_END = 20
    AUDIO_TASK_BEGIN = 21
    AUDIO_TASK_END = 22
    ME_WAIT_BEGIN = 23
    ME_WAIT_END = 24
    AUDIO_SPACE_BEGIN = 25
    AUDIO_SPACE_END = 26
    ACQUIRE_BEGIN = 27
    ACQUIRE_END = 28
    SYNTH = 29
    PUBLISH = 30
    ME_JOB = 31
    ME_DETAIL = 32
    MIX_OP = 33
    OUTPUT = 34
    PCM_SCAN = 35
    AUDIO_CHECK = 36
    SYNTH_PHASES = 37
    RANGE_ARM = 38
    GE_PUBLISH = 39
    GE_PRODUCER = 40
    GE_TERRAIN = 41
    GE_ADMIT = 42
    GE_INPUTS = 43
    GE_SIGNATURE = 44
    GE_SCENE = 45
    DRAW_GENERATION = 46
    TITANIA_PROGRESS = 47
    TITANIA_AUDIO = 48
    TITANIA_OBJECT_SOURCES = 49
    TITANIA_ME_FAULT = 50
    TITANIA_PCM = 51
    TITANIA_FIGHTER = 52
    GE_ACTOR = 53
    GE_ACTOR_STATE = 54
    GE_ACTOR_PHASES = 55
    GE_ACTOR_DRAWS = 56
    RETAINED_REPLAY = 57
    SPIKE = 58


ROW = struct.Struct("<7I")


def read_capture(folder):
    meta = dict(line.split("=", 1) for line in (folder / "frame-pacing.done").read_text().splitlines())
    data = (folder / "frame-pacing.bin").read_bytes()
    if meta["version"] != "1" or int(meta["rows"]) * ROW.size != len(data) or int(meta["dropped"]):
        raise ValueError(f"{folder}: unsupported, incomplete or truncated capture")
    raw = list(ROW.iter_unpack(data))
    if not raw:
        raise ValueError(f"{folder}: empty capture")
    first = raw[0][0]

    def relative(at):
        return (at - first + 2**31) % 2**32 - 2**31

    rows = []
    for at, event, a, b, c, d, e in raw:
        event = Event(event)
        if event == Event.DISPATCH:
            a = relative(a) if a else None
        rows.append((relative(at), event, a, b, c, d, e))
    rows.sort(key=lambda row: row[0])
    return meta, rows


def intervals(rows, column=0):
    return [right[column] - left[column] for left, right in pairwise(rows)]


def durations(rows, begin, end):
    start = None
    samples = []
    for row in rows:
        if row[1] == begin:
            start = row[0]
        elif row[1] == end and start is not None:
            samples.append(row[0] - start)
            start = None
    return samples


def ms(label, values):
    if not values:
        return
    p95, p99 = (quantiles(values, n=100, method="inclusive")[i] for i in (94, 98)) if len(values) > 1 else values * 2
    print(f"{label:31s} n={len(values):4d} mean={mean(values)/1000:7.3f} "
          f"p95={p95/1000:7.3f} p99={p99/1000:7.3f} max={max(values)/1000:7.3f} ms")


def counts(label, values):
    print(f"{label}: {dict(Counter(values).most_common())}")


def swaps_and_display(rows):
    swaps = []
    generations = {}
    observed = {}
    pending = None
    sequence = None
    for at, event, a, b, c, d, e in rows:
        if event == Event.RENDER_BEGIN:
            sequence = a
        elif event == Event.SWAP_BEGIN:
            pending = (a & 0x1FFFFFFF, sequence)
        elif event == Event.SWAP_END and pending is not None:
            swaps.append((at, b, c, *pending))
            generations[pending[0]] = pending[1]
            pending = None
        elif event == Event.VBLANK:
            address = d & 0x1FFFFFFF
            readable = b == e and c >> 31 and pending is None
            observed[b] = (at, generations.get(address) if readable else None)
    return swaps, observed


def report_task_phases(rows, vi):
    phases = defaultdict(list)
    task = {}
    dispatch = None
    previous_swap = None
    transitions = defaultdict(list)
    swap_classes = {}
    samples_by_attempt = {}
    for row in rows:
        at, event, a, b, _, _, _ = row
        if event == Event.DISPATCH:
            dispatch = row
        elif event == Event.RENDER_BEGIN:
            task = {event: row}
            if dispatch and dispatch[3] == b:
                task[Event.DISPATCH] = dispatch
            dispatch = None
        elif event in (Event.INTERPOLATION, Event.FRONTEND_END, Event.SWAP_END):
            task[event] = row
        elif event == Event.RENDER_END and b and Event.DISPATCH in task and Event.SWAP_END in task:
            _, _, _, _, replay, _, sampled_vi = task[Event.DISPATCH]
            start = task[Event.RENDER_BEGIN][0]
            swap = task[Event.SWAP_END][0]
            swap_classes[swap] = replay
            if previous_swap:
                previous_at, previous_replay = previous_swap
                transitions[previous_replay, replay].append(swap - previous_at)
            previous_swap = swap, replay
            if sampled_vi in vi:
                phases[replay, "Admission VI to swap"].append(swap - vi[sampled_vi])
            if interp := task.get(Event.INTERPOLATION):
                sample = interp[2] if interp[6] & 1 else interp[3]
                samples_by_attempt[a] = sample
                if sample in vi:
                    phases[replay, "Effective sample to swap"].append(swap - vi[sample])
            if frontend := task.get(Event.FRONTEND_END):
                phases[replay, "Frontend wall"].append(frontend[0] - start)
    for (replay, phase), values in sorted(phases.items()):
        ms(f"{phase} ({'replay' if replay else 'fresh'})", values)
    task_names = ("Fresh", "Replay")
    for (before, after), values in sorted(transitions.items()):
        ms(f"{task_names[before]} to {task_names[after].lower()} swap", values)
    return swap_classes, samples_by_attempt

RENDER_PHASES = {
    Event.RENDER_BEGIN: "frontend",
    Event.FRONTEND_END: "GU finish / sync",
    Event.GE_WAIT_END: "after GE sync",
    Event.SWAP_END: "post-swap",
    Event.RENDER_END: "idle between render attempts",
}

SCHEDULER_PHASES = {
    Event.WAKE: "scheduler wake",
    Event.SIM_BEGIN: "simulation build",
    Event.SIM_END: "after simulation build",
    Event.DISPATCH: "after dispatch",
    Event.WAKE_END: "waiting",
}


def phases_at_vblank(rows):
    renderer = RENDER_PHASES[Event.RENDER_END]
    scheduler = SCHEDULER_PHASES[Event.WAKE_END]
    for at, event, a, _, _, _, _ in rows:
        renderer = RENDER_PHASES.get(event, renderer)
        scheduler = SCHEDULER_PHASES.get(event, scheduler)
        if event == Event.VBLANK:
            yield at, a, scheduler, renderer


def report(meta, rows):
    events = defaultdict(list)
    for row in rows:
        events[row[1]].append(row)
    swaps, display = swaps_and_display(rows)
    vi = {row[2]: row[0] for row in events[Event.VBLANK] if row[3] == row[6]}
    if len(vi) < 2 or len(swaps) < 2:
        raise ValueError("insufficient vblank or swap samples")
    print(" ".join(f"{key}={value}" for key, value in meta.items()))
    print(f"Swap FPS {(len(swaps) - 1) * 1_000_000 / (swaps[-1][0] - swaps[0][0]):.3f}")
    ms("Software swap intervals", intervals(swaps))
    ms("Render return intervals", intervals(events[Event.RENDER_END]))
    ms("Vblank observer intervals", intervals(events[Event.VBLANK]))
    counts("Swap-to-swap hardware VI gaps", intervals(swaps, 1))
    gaps = intervals(swaps, 1)
    counts("Consecutive swap VI gaps", pairwise(gaps))
    counts("Swap horizontal counts", (swap[2] // 16 * 16 for swap in swaps))
    counts("Local steps per hardware VI", zip(intervals(events[Event.VBLANK], 2), intervals(events[Event.VBLANK], 3)))

    wake_ends = events[Event.WAKE_END]
    print(f"Missed scheduler deadlines sim={sum(r[3] for r in wake_ends)} "
          f"present={sum(r[4] for r in wake_ends)} submit_failed={sum(r[5] for r in wake_ends)} "
          f"render_skipped={sum(not r[3] for r in events[Event.RENDER_END])}")
    sims = events[Event.SIM_END]
    if len(sims) < 2:
        raise ValueError("insufficient simulation samples")
    ms("Simulation completion intervals", intervals(sims))
    print(f"Simulation Hz {(len(sims) - 1) * 1_000_000 / (sims[-1][0] - sims[0][0]):.3f}")
    counts("Scheduled simulation VI steps", intervals(sims, 2))
    counts("Game ticks between updates", intervals(sims, 4))
    dispatches = events[Event.DISPATCH]
    counts("Dispatch render-only flag", (r[4] for r in dispatches))
    counts("Task acknowledgement wait reasons", (r[2] for r in events[Event.TASK_WAIT_BEGIN]))
    ms("VI observer to scheduler wake", [r[0] - vi[r[2]] for r in events[Event.WAKE] if r[2] in vi])
    wakes = {r[0]: r for r in events[Event.WAKE]}
    ms("First intended VI to dispatch", [r[0] - vi[wake[3]] for r in dispatches
       if (wake := wakes.get(r[2])) and wake[3] in vi])

    for begin, end, label in [
        (Event.SIM_BEGIN, Event.SIM_END, "Simulation and list build"),
        (Event.CONTROLLER_BEGIN, Event.CONTROLLER_END, "Controller wait"),
        (Event.TASK_WAIT_BEGIN, Event.TASK_WAIT_END, "Task acknowledgement wait"),
        (Event.DISPATCH, Event.RENDER_BEGIN, "Dispatch to renderer"),
        (Event.RENDER_BEGIN, Event.FRONTEND_END, "Render through frontend"),
        (Event.GE_WAIT_BEGIN, Event.GE_WAIT_END, "Final GE sync"),
        (Event.GE_WAIT_END, Event.SWAP_BEGIN, "GE sync return to swap"),
        (Event.SWAP_BEGIN, Event.SWAP_END, "GU swap call bracket"),
        (Event.RENDER_BEGIN, Event.RENDER_END, "Total renderer wall time"),
        (Event.AUDIO_UPDATE_BEGIN, Event.AUDIO_UPDATE_END, "Game audio update"),
        (Event.AUDIO_TASK_BEGIN, Event.AUDIO_TASK_END, "Audio synthesis task wall time"),
        (Event.ME_WAIT_BEGIN, Event.ME_WAIT_END, "ME wait and completion"),
        (Event.AUDIO_SPACE_BEGIN, Event.AUDIO_SPACE_END, "Audio output space wait"),
    ]:
        ms(label, durations(rows, begin, end))

    swap_classes, sample_vis = report_task_phases(rows, vi)
    acquire_ends = events[Event.ACQUIRE_END]
    if acquire_ends:
        counts("Ownership wait refreshes and success", ((r[2], r[3]) for r in acquire_ends))
        ms("Framebuffer ownership acquire", durations(rows, Event.ACQUIRE_BEGIN, Event.ACQUIRE_END))
        issues = 0
        acquire = None
        for row in rows:
            if row[1] == Event.ACQUIRE_BEGIN:
                acquire = row
            elif row[1] == Event.ACQUIRE_END and acquire:
                _, _, waits, success, current, _, vcount = row
                _, _, expected, draw, request_vcount, _, _ = acquire
                early = int(meta["swap_sync"]) and waits < 2 and vcount == request_vcount
                if success and (current != expected or current == draw or early):
                    issues += 1
                acquire = None
        print(f"Successful acquires failing ownership checks: {issues}")

    counts("ME still running at wait entry", (r[3] for r in events[Event.ME_WAIT_BEGIN]))
    counts("ME wait status", (r[3] for r in events[Event.ME_WAIT_END]))
    interp = events[Event.INTERPOLATION]
    counts("Interpolation alpha Q16 and flags", ((r[5], r[6]) for r in interp))
    effective_vi = [r[2] if r[6] & 1 else r[3] for r in interp]
    counts("Attempted interpolation sample VI steps", (b - a for a, b in pairwise(effective_vi)))

    known_pairs = [(vi_a, vi_b, seq_a, seq_b)
                   for (vi_a, (_, seq_a)), (vi_b, (_, seq_b)) in pairwise(display.items())
                   if vi_b == vi_a + 1 and seq_a is not None and seq_b is not None]
    first_selection = {}
    for vcount, (at, seq) in display.items():
        if seq is not None:
            first_selection.setdefault(seq, (at, vcount))
    selected = [(seq, at, seen, hardware_vi, selected_vi)
                for at, hardware_vi, _, _, seq in swaps
                if seq in first_selection
                for seen, selected_vi in [first_selection[seq]]]
    counts("Swap-to-first-observation hardware VI gaps", (shown - sent for _, _, _, sent, shown in selected))
    ms("Swap to first VBlank selection", [shown - sent for _, sent, shown, _, _ in selected])
    ms("Sample VI to first VBlank selection", [shown - vi[sample_vis[seq]] for seq, _, shown, _, _ in selected
       if seq in sample_vis and sample_vis[seq] in vi])
    known = sum(seq is not None for _, seq in display.values())
    print(f"Vblank buffer proxy known={known}/{len(display)} "
          f"same_generation={sum(a == b for _, _, a, b in known_pairs)}/{len(known_pairs)} adjacent pairs")
    counts("Adjacent vblank presentation sequence steps", (b - a for _, _, a, b in known_pairs))
    repeats = {display[vi_b][0] for _, vi_b, a, b in known_pairs if a == b}
    phases = list(phases_at_vblank(rows))
    counts("Renderer phase at repeated vblank observations", (render for at, _, _, render in phases if at in repeats))
    by_local_vi = {local: (sched, render) for _, local, sched, render in phases}
    missed_slots = [
        slot for _, _, current, intended, _, cap, _ in events[Event.WAKE]
        for slot in range(intended, current - cap + 1, cap)
    ]
    if missed_slots:
        counts("Scheduler and renderer at skipped admission VI",
               (by_local_vi.get(slot, ("unobserved", "unobserved")) for slot in missed_slots))
    swap_times = [row[0] for row in swaps]
    next_swaps = []
    for vcount, (at, _) in display.items():
        if at in repeats and (index := bisect_right(swap_times, at)) < len(swaps):
            swap_at, swap_vcount, hcount, _, _ = swaps[index]
            next_swaps.append((swap_at - at, swap_vcount - vcount, hcount, swap_classes.get(swap_at)))
    if next_swaps:
        ms("Repeated vblank to next swap", [row[0] for row in next_swaps])
        counts("Next swap VI offset and replay flag", ((r[1], r[3]) for r in next_swaps))
        print(f"Next swap Hcount range {min(r[2] for r in next_swaps)}–{max(r[2] for r in next_swaps)}")
    runs = []
    run = []
    for vi_count, (at, seq) in display.items():
        if seq is None or (run and vi_count != run[-1][0] + 1):
            if run:
                runs.append(run)
            run = []
        if seq is not None:
            run.append((vi_count, at, seq))
    if run:
        runs.append(run)
    changes = [[b for a, b in pairwise(run) if a[2] != b[2]] for run in runs]
    ms("Vblank-proxy update intervals", [gap for run in changes for gap in intervals(run, 1)])
    update_gaps = [gap for run in changes for gap in intervals(run)]
    counts("Vblank-proxy update VI gaps", update_gaps)
    cap = int(meta["presentation_vis"])
    print(f"Extra repeated VIs beyond cap in known update gaps: {sum(max(0, gap - cap) for gap in update_gaps)}")
    counts("Consecutive proxy update gaps", (pair for run in changes for pair in pairwise(intervals(run))))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path, nargs="+")
    parser.add_argument("--csv", action="store_true", help="write raw events.csv in each capture directory")
    args = parser.parse_args()
    for folder in args.capture:
        meta, rows = read_capture(folder)
        print(f"\n{folder}")
        report(meta, rows)
        if args.csv:
            with (folder / "events.csv").open("w", newline="") as file:
                writer = csv.writer(file, lineterminator="\n")
                writer.writerow(("us", "event", "a", "b", "c", "d", "e"))
                writer.writerows((at, event.name, *payload) for at, event, *payload in rows)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError) as error:
        sys.exit(str(error))
