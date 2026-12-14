"""Pair native frames by simulation tick and separate observed audio spans."""

from collections import defaultdict
from pathlib import Path
from statistics import mean, median
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'frame-pacing'))
from report import Event as E, read_capture


def overlap(start, end, spans):
    return sum(max(0, min(end, b) - max(start, a)) for a, b in spans)


def analyse(folder):
    meta, rows = read_capture(folder)
    origin = int.from_bytes((folder / 'frame-pacing.bin').read_bytes()[:4], 'little')
    assert meta['cpu_mhz'] == '333' and meta['audio_start'] == meta['audio_end'] == '2'
    groups = defaultdict(list)
    for row in rows:
        groups[row[1]].append(row)
    jobs = groups[E.ME_JOB]
    details = groups[E.ME_DETAIL]
    arms = groups[E.AUDIO_CHECK]
    assert len(jobs) == len(details) and (not arms or len(arms) == len(jobs))
    service = []
    for job, info in zip(jobs, details):
        start = ((job[2] - origin + 2**31) % 2**32) - 2**31
        service.append((start, start + sum(job[4:]) / 331.36))
    busy = []
    frames = {}
    start = active = None
    for t, event, a, b, c, d, e in rows:
        if event in (E.AUDIO_SPACE_END, E.ME_JOB):
            active = t
        elif event in (E.ME_WAIT_BEGIN, E.AUDIO_SPACE_BEGIN) and active is not None:
            busy.append((active, t))
            active = None
        elif event == E.DISPATCH:
            replay, tick = c, d
        elif event == E.RENDER_BEGIN:
            start = t
        elif event == E.FRONTEND_END and start is not None and not replay:
            assert tick not in frames
            frames[tick] = start, t
            start = None
    spans = {}
    for tick, (a, b) in frames.items():
        cpu = overlap(a, b, busy)
        me = overlap(a, b, service)
        sampled = any(info[3] and x < b and y > a for (x, y), info in zip(service, details))
        spans[tick] = b - a, cpu, me, sampled
    prep = sum(mean(r[i] for r in groups[k]) for k, i in
               [(E.SYNTH, 2), (E.PUBLISH, 2), (E.PUBLISH, 3), (E.ME_DETAIL, 2)])
    prep += mean([r[2] for r in groups[E.PCM_SCAN]] or [0])
    print(folder, 'prep sum', round(prep, 1), 'us')
    if arms:
        # Assign an arm at frame entry independently of its eventual execution time
        bins = defaultdict(list)
        for t, (a, b) in frames.items():
            i = min(range(len(service)), key=lambda j: abs(service[j][0] - a))
            if not spans[t][3] and not details[i][3]:
                bins[arms[i][2] >> 1].append(b - a)
        print('nearest predictor off/on (n, wall us)', [(len(bins[k]), round(mean(bins[k]))) for k in (0, 1)])
    return spans


def compare(base, current):
    same = sorted(base.keys() & current.keys())
    paired = [t for t in same if not base[t][3] and not current[t][3]]
    for keys in (same, paired):
        deltas = [[current[t][j] - base[t][j] for t in keys] for j in range(3)]
        print('fresh ticks', len(keys), 'delta wall, producer, ME overlap us',
              *[round(mean(d)) for d in deltas], 'median wall', round(median(deltas[0])))


if __name__ == '__main__':
    base = analyse(Path(sys.argv[1]))
    for folder in sys.argv[2:]:
        compare(base, analyse(Path(folder)))
