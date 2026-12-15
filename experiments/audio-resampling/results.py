"""Report after-group VME probes or split a rotating scalar fixture by ME serial."""
from collections import defaultdict
from math import ceil
from pathlib import Path
from statistics import mean, median
import struct
import sys

root = Path('build/experiments/frame-pacing/captures')


def graph(data):
    groups = defaultdict(list)
    assert len(data[52]) == len(data[53]) == len(data[54]) == len(data[51])
    for i,(x,y,z) in enumerate(zip(data[52],data[53],data[54])):
        pitch = x[0]&65535
        n = x[1]&65535
        if not n or z[2]:
            raise ValueError(('stopped',i,x,y,z))
        assert x[1]>>16==i and sum(x[3:]+y+z[:1])==z[1]
        groups[n,'unit' if pitch==32768 else 'generic'].append(x[2:]+y+z[:2])
    print('outputs mapping count scalar setup stage upload program execute extract restore state total max')
    for key,v in sorted(groups.items()):
        print(*key,len(v),*(round(mean(c)) for c in zip(*v)),max(row[-1] for row in v))


def rotation(rows,data,options):
    stamps = data[31]
    scale = median(((b[1]-a[1])&0xffffffff)/((b[0]-a[0])&0xffffffff) for a,b in zip(stamps,stamps[1:]))
    print('ticks/us',round(scale,4))
    intervals = []
    waiting = None
    cpu = {}
    tasks = {}
    for time,event,a,b,c,d,e in rows:
        if event==25:
            waiting = time
        if event==26 and waiting is not None:
            intervals.append((waiting,time))
            waiting = None
        if event==43:
            cpu['requests'] = a+b
            cpu['misses'] = b
        if event==41:
            cpu['notes'] = tuple(v>>16 for v in (a,b,c,d))
        if event==29:
            cpu.update(synth=a,commands=b,frames=c,rate=d)
        if event==30:
            cpu.update(collect=a,publish=b)
        if event==32:
            if len(cpu)==9:
                assert cpu['commands']==c
                tasks[d] = cpu
            cpu={}
    groups = [defaultdict(list),defaultdict(list)]
    exact = [defaultdict(list),defaultdict(list)]
    assert len(data[32])==len(stamps)==len(data[40])==len(data[39])
    assert len(tasks)==len(stamps)
    assert all(b[3]==a[3]+1 for a,b in zip(data[32],data[32][1:]))
    assert {v[0] for v in data[51]}=={v[3] for v in data[32] if v[1]}
    assert all(t[0]==s[2] for t,s in zip(stamps,data[23]))
    print('arm clean mean p95 p99 max hold margin synth collect publish commands samples fir env ticks/call')
    for arm in (0,1):
        eligible = []
        times,holds,margins,sampled,prep=[],[],[],set(),[]
        for i,((_,detail,_,serial,_),(start,_,a,b,c),(_,idx,hold,mode,_)) in enumerate(zip(data[32],stamps,data[40])):
            assert idx==serial and mode==(options | 32*(serial&1))
            if serial&1 != arm:
                continue
            if detail:
                sampled.add(serial)
                continue
            service = (a+b+c)/scale
            times.append(service)
            holds.append(hold/scale)
            _,failure,count,voices,_=data[39][i]
            active=data[40][i][0]
            assert not failure and 0<=active<=voices
            eligible.append((count,voices,active))
            cpu=tasks[serial]
            key = cpu['requests'],cpu['notes'],cpu['frames']
            groups[arm][key].append(service)
            exact[arm][key,cpu['misses'],cpu['commands'],count,voices].append(service)
            prep.append([cpu[k] for k in ('synth','collect','publish','commands')])
            if i+1<len(stamps):
                delta=(stamps[i+1][0]-start)&0xffffffff
                waits=[(y-x)&0xffffffff for x,y in intervals
                       if (x-start)&0xffffffff<=delta and (y-start)&0xffffffff<=delta]
                if len(waits)==1:
                    margins.append(cpu['frames']*1e6/cpu['rate']-delta+waits[0])
        times.sort()
        sums=defaultdict(int)
        calls=0
        for op,num,_,ticks,serial in data[33]:
            if serial in sampled:
                sums[op]+=ticks
                if op==5:
                    calls+=num
        measures=[mean(times),*(times[ceil(p*len(times))-1] for p in (.95,.99,1)),max(holds),min(margins),
                  *(mean(col) for col in zip(*prep)),len(sampled),
                  *(sums[op]/len(sampled)/scale for op in (5,19)),sums[5]/calls]
        print(arm,len(times),*(round(x,2) for x in measures))
        print('clean groups, voices, active',*(sum(c) for c in zip(*eligible)), 'jobs with groups',sum(x[0]>0 for x in eligible))
    match('matched',groups)
    match('stricter',exact)


def match(label,groups):
    weights={k:min(len(groups[0][k]),len(groups[1][k])) for k in groups[0].keys() & groups[1].keys()}
    total=sum(weights.values())
    print(label,total,*(round(sum(mean(g[k])*n for k,n in weights.items())/total,2) for g in groups))


for name in sys.argv[1:]:
    path = root/name
    meta = dict(v.split('=') for v in (path/'frame-pacing.done').read_text().splitlines())
    rows = list(struct.iter_unpack('<7I',(path/'frame-pacing.bin').read_bytes()))
    assert not int(meta['dropped']) and len(rows)==int(meta['rows'])
    data=defaultdict(list)
    for _,event,*fields in rows:
        data[event].append(fields)
    print(name,'ME submissions',len(data[30]),'outputs',len(data[34]),'queue',min(r[1] for r in data[34]),
          'empty',data[34][0][2],data[34][-1][2])
    assert all(r[1]>1 and r[2]==data[34][0][2] and not any(r[3:]) for r in data[34])
    assert not any(r[1] for r in data[24]+data[39]+data[44])
    assert abs(len(data[30])-len(data[32]))<=1
    assert abs(len(data[30])+len(data[44])-len(data[34]))<=1
    print('ME completions',len(data[32]),'sync',len(data[44]),'rows',len(rows))
    if data[52]:
        graph(data)
    options = int(meta['options'])
    if options&256:
        rotation(rows,data,options)
    if data[51]:
        print('shadow',sum(r[2]&65535 for r in data[51]),'errors',sum(r[2]>>16 for r in data[51]))
        assert all(r[2]>>16==0 for r in data[51])
    assert not any(row[1] for row in data[39]),[r for r in data[39] if r[1]][:1]
