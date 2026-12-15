"""Reconstruct the ordered FIR schedule without tracing samples on the ME."""
from collections import Counter
import csv
from pathlib import Path
import statistics
import struct
import sys

root = Path('build/experiments/frame-pacing/captures')
out = Path('build/experiments/audio-resampling')


def census(path):
    events = list(struct.iter_unpack('<7I',(path/'frame-pacing.bin').read_bytes()))
    meta = dict(v.split('=') for v in (path/'frame-pacing.done').read_text().splitlines())
    assert len(events)==int(meta['rows']) and not int(meta['dropped'])
    counts = Counter()
    freq = {k:Counter() for k in ('pitch','phase','flags','length','source','alignment','origin','output',
                                  'following','advance','row','rows','moves','schedule','period','gap')}
    calls,opcodes = {},{}
    prev = None
    samples = []
    shadows = Counter()
    for _,event,a,b,c,d,e in events:
        if event==33 and a==5:
            opcodes[e]=(b,c,d)
        if event==51:
            assert b<=192 and c>>16==0 and d==(int(meta['options']) | (32 if int(meta['options'])&256 and a&1 else 0))
            counts['shadow'] += c
            calls[a]=[b,0,0,0]
            job=a
            checks=c
            checked=0
            prev=None
        if event!=50:
            continue
        p,f = a&65535,a>>16
        origin,dest = b&65535,b>>16
        flags = c>>16&255
        first = origin-8 + (2*((c>>28)+1>>1) if flags&2 else 0)
        n = max(8,((c&65535)+15&~15)//2)
        assert not flags&1 or f==0
        pos = [f + 2*p*j for j in range(n+1)]
        rows = bytes((x>>10)&63 for x in pos[:-1])
        advance = bytes((y>>16)-(x>>16) for x,y in zip(pos,pos[1:]))
        following = tuple((d>>k)&31 for k in (0,5,10))
        schedule = rows,advance
        index = d>>16
        source = (c>>24)&15
        values = (p,f,flags,n,source,first%16,origin,dest,following)
        for k,v in zip(freq,values):
            freq[k][v] += 1
        freq['row'].update(rows)
        freq['advance'].update(advance)
        freq['schedule'][schedule] += 1
        freq['moves'][advance] += 1
        freq['rows'][rows] += 1
        period = 32768//(p & -p) if p else 1
        freq['period'][period] += 1
        if prev is not None:
            freq['gap'][index-prev[0]] += 1
            counts['same schedule'] += schedule==prev[1]
            counts['same rows'] += rows==prev[1][0]
        prev = index,schedule
        overlap = first < dest+2*n and first+2*(pos[-2]>>16)+8 > dest
        hazard = any(first+2*(pos[j]>>16)<dest+2*j and first+2*(pos[j]>>16)+8>dest for j in range(1,n))
        if checks and checked < checks and (checks==5 or flags or calls[job][1]%4==0):
            checked += 1
            shadows['flag',flags] += 1
            shadows['source',source] += 1
            shadows['overlap',overlap] += 1
        counts['overlap'] += overlap
        counts['read after store'] += hazard
        counts['calls'] += 1
        counts['outputs'] += n
        counts['period <= 16'] += period<=16
        calls[job][1] += 1
        calls[job][2] += n
        calls[job][3] += e
        samples.append((job,index,p,f,flags,n,origin,first,dest,source,overlap,hazard,e,rows.hex(),advance.hex()))
    assert opcodes=={j:tuple(v[1:]) for j,v in calls.items()}
    assert all(v[0]==v[1] for v in calls.values())
    print(path.parent.name,path.name,len(calls),'jobs',dict(counts))
    if shadows:
        assert sum(shadows.values())==counts['shadow']*3
        print('private selection',shadows)
    print('mean ticks/call',round(statistics.mean(s[12] for s in samples),2))
    for k,c in freq.items():
        print(k,len(c),c.most_common(8) if k not in ('rows','moves','schedule') else '')
    with (out/(path.parent.name+'-'+path.name+'.csv')).open('w') as stream:
        writer=csv.writer(stream)
        writer.writerow('job index pitch phase flags n in first out source overlap raw ticks rows advances'.split())
        writer.writerows(samples)


for name in sys.argv[1:]:
    census(root/name)
