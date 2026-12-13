"""Measure elapsed service separately from wait and producer work."""

from collections import defaultdict
from itertools import pairwise
from pathlib import Path
from statistics import mean, median
import math
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'frame-pacing'))
from report import read_capture, durations, intervals, Event as E


def delta(a, b):
    return (a - b) & 0xffffffff


def stats(name, values):
    data = sorted(values)
    if not data:
        return
    n = len(data)
    vals = [mean(data), data[0], median(data), data[math.ceil(.95*n)-1], data[math.ceil(.99*n)-1], data[-1]]
    print(f'{name:21} {n:4}', ' '.join(f'{v:9.2f}' for v in vals))


def report(folder):
    meta, rows = read_capture(folder)
    print(folder, meta)
    groups = defaultdict(list)
    for row in rows:
        groups[row[1]].append(row)
    print('elapsed us or count     n      mean       min       p50       p95       p99       max')
    swaps = intervals(groups[E.SWAP_END])
    if swaps:
        print(f'swaps/s {1e6 / mean(swaps):.3f}')
    stats('swap', swaps)
    for name, a, b in [('frontend', 11, 12), ('GE final wait', 13, 14), ('simulation', 3, 4),
                       ('audio update', 19, 20), ('task incl waits', 21, 22),
                       ('ME wait incl return', 23, 24), ('space wait', 25, 26)]:
        stats(name, durations(rows, a, b))
    for name, event, col in [('synth', 29, 2), ('commands', 29, 3), ('range discovery', 30, 2),
                             ('CPU publish', 30, 3), ('input ranges', 30, 4), ('output ranges', 30, 5),
                             ('CPU invalidate', 32, 2), ('output cache', 34, 2), ('PCM scan', 35, 2)]:
        stats(name, [r[col] for r in groups[event]])
    if groups[E.RANGE_ARM]:
        phases = groups[E.SYNTH_PHASES]
        stats('sequence and snapshot', [r[2] for r in phases])
        stats('build and reverb', [r[3] for r in phases])
        for arm, name in enumerate(('control', 'deduplicated')):
            subset = [r for r in groups[E.RANGE_ARM] if r[2] == arm]
            stats(name + ' commands', [r[5] for r in subset])
            stats(name + ' lookup', [r[3] for r in subset])
            stats(name + ' + publish', [r[3]+r[4] for r in subset])
    out = groups[E.OUTPUT]
    mode = int(meta['audio_start'])
    if mode != int(meta['audio_end']) or int(meta['cpu_mhz']) != 333:
        raise ValueError('mode or clock outside fixture')
    if mode and (not out or abs(len(out)-len(groups[E.SYNTH])) > 4):
        raise ValueError('active audio without consistent output completions')
    if mode == 2 and (not groups[E.ME_JOB] or meta['me_start'] != '1' or meta['me_end'] != '1'):
        raise ValueError('missing asynchronous worker')
    if mode != 2 and groups[E.ME_JOB]:
        raise ValueError('unexpected worker activity')
    if mode == 0 and (out or groups[E.SYNTH]):
        raise ValueError('unexpected audio in Off')
    if out:
        print('completed blocks', len(out))
        print('queue empty, output errors at end, rejects at end, range overflow jobs',
              sum(r[3] == 1 for r in out), out[-1][5], out[-1][6], sum(bool(r[6]) for r in groups[30]))
    jobs, detail = groups[E.ME_JOB], groups[E.ME_DETAIL]
    if len(jobs) < 2:
        return
    if len(jobs) != len(detail) or any(b[5] != a[5]+1 for a,b in pairwise(detail)):
        raise ValueError('incomplete job trace')
    rates = [delta(b[3],a[3])/delta(b[2],a[2]) for a,b in pairwise(jobs)]
    rate = median(rates)
    stats('Count ticks/us', rates)
    if rate < 1:
        raise ValueError('counter stopped')
    period = [r[4]*1e6/r[5] for r in groups[E.SYNTH]]
    stats('block duration', period)
    stats('release interval', [delta(b[2],a[2]) for a,b in pairwise(jobs)])
    waits = {r[4]: r for r in groups[E.ME_WAIT_BEGIN]}
    # Recover the absolute time origin from the first record
    origin = int.from_bytes((folder/'frame-pacing.bin').read_bytes()[:4], 'little')
    clean = [j for j,d in zip(jobs,detail) if not d[3]]
    service = [sum(j[4:])/rate for j in clean]
    stats('ME input', [j[4]/rate for j in clean])
    stats('ME interpreter', [j[5]/rate for j in clean])
    stats('ME exit', [j[6]/rate for j in clean])
    stats('ME service', service)
    stats('sampled service', [sum(j[4:])/rate for j,d in zip(jobs,detail) if d[3]])
    stats('wait entry delay', [delta(waits[j[2]][0]+origin,j[2])
                           for j in clean if j[2] in waits])
    print('running at demand', sum(r[3] != 0 for r in waits.values()), '/', len(waits),
          'errors', sum(bool(r[3]) for r in groups[24]))
    period_us = mean([delta(b[2],a[2]) for a,b in pairwise(jobs)])
    print(f'estimated mean duty {100*mean(service)/period_us:.2f}%  shortest block minus longest service {min(period)-max(service):.1f} us')
    # Time outside the blocking output space reservation still costs a producer cycle
    reserve = []
    opened = None
    for t, event, *_ in rows:
        if event == E.AUDIO_SPACE_BEGIN:
            opened = t
        elif event == E.AUDIO_SPACE_END and opened is not None:
            reserve.append((opened, t))
            opened = None
    margins = []
    for left, right in pairwise(jobs):
        begin = delta(left[2], origin)
        end = delta(right[2], origin)
        if begin >= end:
            continue
        gaps = [b-a for a,b in reserve if begin <= a <= b <= end]
        if len(gaps) == 1:
            margins.append(min(period) - (end-begin-gaps[0]))
    stats('cycle margin', margins)
    if margins:
        print('cycles beyond block with added delay in us',
              {d:sum(m < d for m in margins) for d in (0,250,500,1000,2000,4000,6000)})
    spans = []
    start = None
    for t, event, *_ in rows:
        if event == E.RENDER_BEGIN:
            start = t
        if event == E.FRONTEND_END and start is not None:
            spans.append((start,t))
            start = None
    overlap = duration = 0
    for j,cost in zip(clean, service):
        begin = delta(j[2],origin)
        if begin > rows[-1][0]:
            continue
        overlap += sum(max(0,min(begin+cost,b)-max(begin,a)) for a,b in spans)
        duration += cost
    if duration:
        print(f'estimated frontend wall overlap {100*overlap/duration:.2f}%')
    checks = groups[E.AUDIO_CHECK]
    if checks:
        if len(checks) != len(jobs) or any(c[6] != d[5] for c,d in zip(checks,detail)):
            raise ValueError('missing trial arm')
        print('cumulative ADPCM and envelope checks, mismatches', checks[-1][3:6])
        if checks[-1][5] or not min(checks[-1][3:5]):
            raise ValueError('state validation failed or absent')
        for arm, name in enumerate(('control','envelope','predictor','combined')):
            subset = [(sum(j[4:])/rate,d[4]) for j,d,c in zip(jobs,detail,checks) if not d[3] and c[2] == arm]
            stats(name, [cost for cost,_ in subset])
            stats('commands', [n for _,n in subset])
        for skip in (0,1):
            stats(('scan enabled','scan omitted')[skip], [r[2] for r in groups[35] if r[6] % 2 == skip])
        return
    ops = defaultdict(list)
    for r in groups[33]:
        ops[r[2]].append(r)
    count = sum(d[3] for d in detail)
    if not count:
        raise ValueError('missing opcode sample')
    names = {int(i):name for name,i in re.findall(r'^#define A_(\w+)\s+(\d+)\s*$',Path('include/PR/abi.h').read_text().split('ACMD_SIZE')[0], re.M)}
    print('sampled jobs', count, 'opcode calls/job work/call us/job us/call')
    for i,rs in sorted(ops.items(), key=lambda p:-sum(r[5] for r in p[1])):
        calls,work,ticks = (sum(r[c] for r in rs) for c in (3,4,5))
        if i == 31:
            print('save segments, max envelopes, segments >=16', calls,max(r[4] for r in rs),ticks)
        else:
            print(f'{names[i]:16} {calls/count:7.2f} {work/calls:8.2f} {ticks/rate/count:8.2f} {ticks/rate/calls:7.3f}')


if __name__ == '__main__':
    for folder in sys.argv[1:]:
        report(Path(folder))
