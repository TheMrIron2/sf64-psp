"""Summarise the event 46 census separately from alternating clean jobs."""
from pathlib import Path
from statistics import median, mean
import struct
import sys
from results import report

for arg in sys.argv[1:]:
    path = Path(arg)
    report(path)
    rows = list(struct.iter_unpack('<7I', (path/'frame-pacing.bin').read_bytes()))
    jobs, detail, arms, census = [[r[2:] for r in rows if r[1]==k] for k in (31,32,39,46)]
    scale = median(((b[1]-a[1]) & 0xffffffff)/((b[0]-a[0]) & 0xffffffff) for a,b in zip(jobs,jobs[1:]))
    samples = [j for j,a in zip(jobs, arms) if a[0]==2]
    assert len(census)==4*len(samples) and samples
    assert all(a[2] and a[3] for a in arms) and all(not r[-1] for r in census)
    assert not any(r[3] for r in rows if r[1]==24)
    total = sum(r[1] for r in census)
    for k,name in enumerate(('8000','4000','5800','other')):
        calls, before, after, failures = [sum(r[i] for r in census if r[0]==k) for i in range(1,5)]
        print(name, calls, '/', total, round(100*calls/total,2), '%',
              'ticks/call', round(before/max(calls,1)), round(after/max(calls,1)),
              'baseline us/job', round(before/scale/len(samples),2))
    clean = [(a[0], d[2], sum(j[2:])/scale) for a,d,j in zip(arms,detail,jobs) if a[0]!=2]
    by_count = {}
    for arm,count,us in clean:
        if not arm:
            by_count.setdefault(count, []).append(us)
    matches = [(mean(by_count[count]),us) for arm,count,us in clean if arm and count in by_count]
    print('Exact command count matches', len(matches), 'us', [round(mean(v),2) for v in zip(*matches)])
    parts = [[r[2:] for r in rows if r[1]==k] for k in (47,48,49)]
    assert all(len(p)==len(samples) for p in parts)
    assert sum(r[0]==2 for r in parts[2])==1 and not any(r[2] for r in parts[2])
    live = [a+b for a,b,c in zip(*parts) if c[0]==1]
    print('VME unit-rate checks', len(live), 'edge checks 1', 'overlapping scalar checks',sum(r[1] for r in parts[2]))
    if live:
        print('Mean ticks stage / three program and run pairs / copy / neutral / state',
              [round(mean(v)) for v in zip(*live)], 'total', round(mean(map(sum,live))))
