"""Attribute sampled elapsed ticks and check every disposable visibility mask."""
from collections import defaultdict
from statistics import mean
from pathlib import Path
import sys
from service import analyse


def expected(n):
    value = 0
    for i in range(n):
        x = i & 31
        mask = 0
        for p in range(6):
            a,b,c,d = ((p*3+j*5)%11-5 for j in range(4))
            mask |= (a*x + b*(x-8) + c*(x+5) + d < -4) << p
        value = (value*33+mask) & 0xffffffff
    return value


def report(path):
    rows, scale = analyse(path)
    jobs, detail, arms, ops = [[r[2:] for r in rows if r[1]==k] for k in (31,32,39,33)]
    table = defaultdict(dict)
    for code,calls,work,ticks,job in ops:
        assert code not in table[job]
        table[job][code] = calls,work,ticks
    assert len(table)==sum(d[1]>=2 for d in detail)
    for arm in sorted(set(a[0] for a in arms)):
        by_kind = defaultdict(list)
        for j,d,a in zip(jobs,detail,arms):
            if a[0]==arm:
                by_kind[d[1]].append((j,d,a))
        print('arm',arm,'checked channel samples',sum(a[2]*704 for j,d,a in by_kind[1]))
        clean = by_kind[0]
        print('clean cache in/out us',*[round(mean(j[k] for j,d,a in clean)/scale,1) for k in (2,4)])
        print('clean acquisition CPU us',round(mean(d[0] for j,d,a in clean),1))
        samples = defaultdict(list)
        for j,d,a in by_kind[2]:
            op = table[d[3]]
            assert sum(v[0] for k,v in op.items() if k<27)==d[2]
            def add(name,ticks):
                samples[name].append(ticks/scale)
            add('sampled',sum(j[2:]))
            add('in',j[2])
            add('out',j[4])
            add('dispatch+probe',j[3]-sum(v[2] for k,v in op.items() if k<27))
            for name,ids in [('decode',[1,23]),('FIR',[5,6]),('envelope',[19]),('mix',[4,7,12,24,25]),
                             ('buffer',[2,10,13,17,20,21,26]),('setup',[0,3,8,11,15,18,22])]:
                add(name,sum(v[2] for k,v in op.items() if k in ids))
            prep,program,wait = op[27]
            gather,dma,_ = op[28]
            for name,t in zip(('prep','program','trigger','extract','of which DMA','outside trigger and DMA'),
                              (prep,program,wait,gather,dma,sum(j[2:])-wait-dma)):
                add(name,t)
        print('sampled us', {k:round(mean(v),1) for k,v in samples.items()})
        work = [table[d[3]] for j,d,a in by_kind[3]]
        if work:
            for op,(_,_,a) in zip(work,by_kind[3]):
                assert op[28][2] == a[3]*(2 if arm else 3)
                assert op[29][2] == expected(op[28][2])
            print('feedback/decode us',*[round(mean(op[k][2] for op in work)/scale,1) for k in (30,1)])
            print('busy at both reads',sum(op[29][0] for op in work),'/',sum(op[28][2] for op in work),
                  'verified work us/job',round(mean(op[29][1] for op in work)/scale,2))


for arg in sys.argv[1:]:
    report(Path(arg))
