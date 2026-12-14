"""Compare complete services with shadow and sampled jobs separated."""
from collections import Counter
import math
from pathlib import Path
from statistics import median, mean
import struct
import sys


def analyse(path):
    meta = dict(line.split('=',1) for line in (path/'frame-pacing.done').read_text().splitlines())
    rows = list(struct.iter_unpack('<7I',(path/'frame-pacing.bin').read_bytes()))
    assert int(meta['rows']) == len(rows) and not int(meta['dropped'])
    assert [int(meta[k]) for k in ('cpu_mhz','quality','audio_start','audio_end','me_start','me_end')] == [333,1,2,2,1,1]
    jobs, detail, output, trials, active, notes = [[r[2:] for r in rows if r[1]==k] for k in (31,32,34,39,40,41)]
    assert len(trials)==len(active)==len(jobs)==len(detail)
    scale = median(((b[1]-a[1]) & 0xffffffff)/((b[0]-a[0]) & 0xffffffff) for a,b in zip(jobs,jobs[1:]))
    print(path, 'ticks/us',scale, 'jobs',len(jobs),'outputs',len(output),'errors',Counter(t[1] for t in trials))
    assert output and abs(len(output)-len(jobs))<=4
    print('empty counter',output[0][2],output[-1][2], 'min queue',min(r[1] for r in output))
    assert all(r[1]>1 and r[2]==output[0][2] and not any(r[3:]) for r in output)
    assert not any(t[1] for t in trials) and not any(r[3] for r in rows if r[1]==24)
    assert all(a[1]==d[3] for a,d in zip(active,detail))
    for k in (0,2,3):
        print('player', k, sum(n[k]&65535 for n in notes), '/',sum(n[k]>>16 for n in notes))
        assert any(n[k]&65535 for n in notes)
    spans = []
    start = None
    for t,event,*_ in rows:
        if event==25:
            start=t
        elif event==26 and start is not None:
            spans.append((start,t))
            start=None
    margins = {}
    for i,(l,r) in enumerate(zip(jobs,jobs[1:])):
        dt=(r[0]-l[0])&0xffffffff
        waits=[(b-a)&0xffffffff for a,b in spans if (a-l[0])&0xffffffff<=dt and (b-l[0])&0xffffffff<=dt]
        if len(waits)==1:
            margins[i]=16500-dt+waits[0]
    print('all jobs minimum margin',min(margins.values()))
    for check,arm in sorted(set((d[1],t[0]) for d,t in zip(detail,trials))):
        ids=[i for i,(d,t) in enumerate(zip(detail,trials)) if d[1]==check and t[0]==arm]
        us=sorted(sum(jobs[i][2:])/scale for i in ids)
        print('check',check,'arm',arm,'jobs',len(ids),'groups',sum(trials[i][2] for i in ids),
              'voices',sum(trials[i][3] for i in ids),'commands',round(mean(detail[i][2] for i in ids),2),
              'mean/p95/p99/max us',[round(v,2) for v in (mean(us),us[math.ceil(.95*len(us))-1],us[math.ceil(.99*len(us))-1],max(us))],
              'longest hold us',round(max(active[i][2] for i in ids)/scale,2),
              'margin us',min((margins[i] for i in ids if i in margins),default=None))
    return rows,scale


if __name__=='__main__':
    for name in sys.argv[1:]:
        analyse(Path(name))
