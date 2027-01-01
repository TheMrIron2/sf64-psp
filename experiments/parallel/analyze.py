"""Measure asynchronous work in the existing pacing traces."""

from collections import Counter
import contextlib
import io
from pathlib import Path
from statistics import mean, quantiles
import sys
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "frame-pacing"))
from report import Event as E, ROW, read_capture
import scanout
import workload


def delta(x, y):
    return (x - y + 2**31) % 2**32 - 2**31


def calibrate(audio):
    # Every service must fit between CPU release and observed completion
    lo, hi = 0, float("inf")
    for start, _, release, _ in audio:
        for _, end, _, observed in audio:
            if start == end:
                continue
            bound = (release - observed) / (start - end)
            if start > end:
                lo = max(lo, bound)
            else:
                hi = min(hi, bound)
    if not 0 < lo <= hi < 1:
        raise ValueError(f"no stable clock {lo} {hi}")
    scale = (lo + hi) / 2
    lower = max(r - x * scale for x, _, r, _ in audio)
    upper = min(o - y * scale for _, y, _, o in audio)
    print("ticks/us", round(1 / hi, 5), round(1 / lo, 5),
          "offset interval at midpoint slope us", round(upper - lower, 2))
    return scale, (lower + upper) / 2


def stats(label, values):
    if not values:
        return
    q = quantiles(values, n=100, method="inclusive") if len(values) > 1 else values * 99
    print(label, len(values), *(round(x, 2) for x in (mean(values), q[94], q[98], max(values))))


def analyze(folder, output=None):
    meta, rows = read_capture(folder)
    origin = ROW.unpack_from((folder / "frame-pacing.bin").read_bytes())[0]
    # Recording can open during the previous render
    first = next(i for i, row in enumerate(rows) if row[1] == E.DISPATCH)
    partial = [i for i in range(first) if rows[i][1] == E.RENDER_END]
    if partial:
        if len(partial) != 1 or not rows[partial[0]][3]:
            raise ValueError("invalid leading fragment")
        print("dropping previous render through us", rows[partial[0]][0])
        rows = rows[partial[0]+1:]
    with contextlib.redirect_stdout(io.StringIO()) as f, \
            patch.object(scanout, "read_capture", return_value=(meta, rows)), \
            patch.object(workload, "read_capture", return_value=(meta, rows)):
        scanout.summarize(folder)
        mode, frames = workload.capture(folder, True)
    print(*[s for s in f.getvalue().splitlines() if s.startswith((
        str(folder) + " swaps", "Selected repeat", "Simulation ", "Poll to", "Render begin",
        "Selection interval", "me_end", "List generation"))], sep="\n")
    print("microseconds n mean p95 p99 max")
    for rep in [0, 1]:
        stats(("Fresh", "Replay")[rep], [x["frontend"] for k, x in frames.items() if k[1] == rep])
    audio, submits, jobs, uses, results = [], {}, {}, {}, {}
    sim, render, ge, wait, queued = [], [], [], [], []
    samples, active, charged = [], [], []
    opened = None
    release = None
    vme = Counter()
    end_tick = None
    for at, event, a, b, c, d, e in rows:
        if event == E.ME_WAIT_BEGIN:
            release = delta(c, origin)
        elif event == E.ME_WAIT_END and release is not None:
            vme[e] += 1
            if end_tick is None:
                unwrapped = 0
            else:
                unwrapped += delta(c, end_tick)
            end_tick = c
            audio.append((unwrapped, unwrapped + delta(d, c), release, at))
            release = None
        elif event == E.PUBLISH:
            submits[a] = (at, b, c, d, e)
        elif event == E.ME_JOB:
            jobs[a] = (at, b, c, d, e)
        elif event == E.ME_DETAIL:
            uses[a] = (at, b, c, d, e)
        elif event == E.AUDIO_CHECK:
            results[a] = (b, c, d, e)
        elif event == E.SIM_BEGIN:
            sim_start = at
        elif event == E.SIM_END:
            sim.append((sim_start, at, c))
        elif event == E.RENDER_BEGIN:
            begin = at
        elif event == E.FRONTEND_END:
            render.append((begin, at))
        elif event == E.GE_WAIT_BEGIN:
            fence = at
        elif event == E.GE_WAIT_END:
            wait.append(at - fence)
        elif event == E.GE_SIGNATURE:
            queued.append(d / 128)
        elif event == E.SPIKE and a == 120:
            ge.append((at, b))
        elif event == E.SPIKE and a == 121:
            samples.append(((at + delta(c, origin)) // 2, b))
        elif event == E.SPIKE and a == 122:
            opened = at
        elif event == E.SPIKE and a == 123 and opened is not None:
            active.append(at - opened)
            charged.append((b, c, d))
            opened = None
    if submits.keys() != results.keys():
        raise ValueError(f"{folder} submission and result sequences differ")
    if any(r[3] for r in results.values()):
        raise ValueError(f"{folder} reference comparison failed")
    if ((int(meta["options"]) >> 16) & 3) in (2, 3):
        for seq, (_, used, _, _) in results.items():
            if used and (seq not in jobs or seq not in uses or not uses[seq][4]):
                raise ValueError(f"{folder} consumed without completion {seq}")
    if int(meta["audio_requested"]) == 2:
        expected = {"audio_start": "2", "audio_end": "2", "me_start": "1", "me_end": "1",
                    "starvations": "0", "audio_errors": "0", "me_error": "0"}
        if any(meta[k] != v for k, v in expected.items()) or not int(meta["played"]):
            raise ValueError(f"{folder} async audio failure")
    print("results", Counter(r[0] for r in results.values()), "used", sum(r[1] for r in results.values()),
          "records", sum(r[2] for r in results.values() if r[1]), "differences", sum(r[3] for r in results.values()))
    print("VME context" if any(y-x for x,y,_,_ in audio) else "unclocked", vme,
          "queue ms min/mean", min(queued), round(mean(queued), 2))
    stats("GE tail", wait)
    stats("producer", [r[4] for r in submits.values()])
    stats("snapshot", [r[2] for r in submits.values() if r[2]])
    stats("writeback", [r[3] for r in submits.values() if r[3]])
    stats("consume", [r[3] for r in uses.values() if r[4]])
    if samples:
        states = Counter(s for _, s in samples)
        print("GE count and estimated us per list", states,
              {s: round(n / len(samples) * mean(active)) for s, n in states.items()})
        print("list wall, thread us, interrupt and thread preemptions",
              *(round(mean(x), 2) for x in (active, *zip(*charged))))
    if ge:
        print("prepublication GE states", Counter(s for _, s in ge))
    starts = {tick: at for at, _, tick in sim}
    for (tick, replay, _, _), frame in frames.items():
        if not replay and tick in starts:
            frame["path"] = frame["start"] + frame["ready"] - starts[tick]
    stats("simulation start to Fresh ready", [x["path"] for x in frames.values() if "path" in x])
    # Topology mismatch is only known at first world load in the asynchronous arm
    frames = {(t, r, sig, (alpha, flags & ~16, span)): frame
              for (t, r, sig, (alpha, flags, span)), frame in frames.items()}
    if not audio or not any(y - x for x, y, _, _ in audio):
        print("no ME clock")
        return frames
    constraints = list(audio)
    for seq, (seen, x, y, _, _) in jobs.items():
        if seq in submits:
            at, _, copy, wb, total = submits[seq]
            relative = unwrapped + delta(x, end_tick)
            relative += round(((at - audio[0][2]) * int(meta["cpu_mhz"]) - relative) / 2**32) * 2**32
            constraints.append((relative, relative + delta(y, x), at - total - 2, seen + 1))
    scale, offset = calibrate(constraints)
    stats("audio service", [(y - x) * scale for x, y, _, _ in audio])
    stats("audio release to start", [x * scale + offset - r for x, _, r, _ in audio])
    stats("audio release to observation", [o - r for _, _, r, o in audio])
    if samples:
        print("GE observations during audio", Counter(state for stamp, state in samples
              if any(x * scale + offset <= stamp < y * scale + offset for x, y, _, _ in audio)))
    if not jobs:
        return frames
    service, longest, cache, delays, overlap, examples = [], [], [], [], [], []
    media = []
    for seq, (seen, x, y, gap, maintenance) in jobs.items():
        if seq not in submits:
            continue
        at, count, copy, wb, total = submits[seq]
        t = offset + delta(x, end_tick) * scale + unwrapped * scale
        t += round((at - t) / (2**32 * scale)) * 2**32 * scale
        dt = delta(y, x) * scale
        if t < at - total - 2 or t + dt > seen + 2 or dt <= 0:
            raise ValueError(f"inconsistent clock or ownership {seq} {at} {t} {dt} {seen}")
        service.append(dt)
        longest.append(gap * scale)
        cache.append(maintenance * scale)
        delays.append(t - (at - total + copy + wb))
        media.append((t, t + dt, seq in uses and uses[seq][4]))
        if seq not in uses or not uses[seq][4]:
            continue
        spans = [(a, b) for a, b, _ in sim] + render
        concurrent = sum(max(0, min(b, t + dt) - max(t, a)) for a, b in spans)
        overlap.append(concurrent)
        examples.append((concurrent, seq, at, t, t + dt, seen))
    drawing = None
    conflicts = [end-r for _, _, r, _ in audio for start, end, _ in media if start <= r < end]
    print("audio releases during graphics and max remaining us", len(conflicts),
          round(max(conflicts, default=0), 2))
    if samples:
        together = [(stamp, state, seq) for stamp, state in samples for _, seq, _, t, end, _ in examples
                    if t <= stamp <= end]
        print("GE observations in accepted work", Counter(s for _, s, _ in together))
        if any(s == 2 for _, s, _ in together):
            drawing = next(item for item in together if item[1] == 2)
            print("drawing example", drawing)
    stats("prepublish stamp to ME", delays)
    stats("ME graphics", service)
    stats("ME cache", cache)
    stats("ME longest poll gap", longest)
    stats("accepted overlap with sim or frontend", overlap)
    print("accepted overlap us per submission opportunity", round(sum(overlap) / len(submits), 2))
    if examples:
        _, seq, at, t, end, seen = sorted(examples)[len(examples)//2]
        if drawing:
            _, seq, at, t, end, seen = next(row for row in examples if row[1] == drawing[2])
        if output:
            from timeline import timeline
            timeline(output, folder.name, rows, (seq, at, t, end, seen),
                     [(x*scale+offset, y*scale+offset) for x,y,_,_ in audio], samples, media)
        if samples:
            print("sample states", [(x, s) for x, s in samples if at-1000 < x < at+22000])
        print("example seq, post-submit, ME start/end, observed", seq, at, round(t), round(end), seen)
        print("nearby audio", [(round(x*scale+offset), round(y*scale+offset)) for x,y,_,_ in audio
                               if abs(x*scale+offset-t)<22000])
        print("timeline", [(x[0],x[1].name) for x in rows if at-10000 < x[0] < at+25000 and x[1] in (
            E.SIM_BEGIN,E.SIM_END,E.RENDER_BEGIN,E.FRONTEND_END,E.GE_WAIT_BEGIN,E.GE_WAIT_END,E.SWAP_END,E.VBLANK)])
    return frames


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--timeline", type=Path, help="write the example from one timed ME capture as SVG")
    args = parser.parse_args()
    paths = args.paths
    if args.timeline and len(paths) != 1:
        parser.error("select one ME capture for a timeline")
    runs = [analyze(path, args.timeline) for path in paths]
    if len(runs) > 1 and len({path.name[0] for path in paths}) == 1:
        keys = set.intersection(*(set(run) for run in runs))
        for rep in [0, 1]:
            matched = [k for k in keys if k[1] == rep]
            if matched:
                print("matched frontend us", rep, len(matched),
                      *(round(mean(run[k]["frontend"] for k in matched), 2) for run in runs))

        shared = [k for k in keys if all("path" in run[k] for run in runs)]
        if shared:
            print("matched Fresh path us", len(shared),
                  *(round(mean(run[k]["path"] for k in shared), 2) for run in runs))
            for lo, hi in {"B": [(870,900)], "K": [(732,758)], "Z": [(1049,1071)],
                           "D": [(3782,3800)]}.get(paths[0].name[0], []):
                heavy = [k for k in shared if lo <= k[0] < hi]
                if heavy:
                    print("matched heavy Fresh path us", len(heavy),
                          *(round(mean(run[k]["path"] for k in heavy), 2) for run in runs))
