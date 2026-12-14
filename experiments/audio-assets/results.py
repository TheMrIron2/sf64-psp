"""Summarise same-binary fixed selections without pooling sampled and clean jobs."""
from collections import defaultdict
import argparse
import csv
from math import ceil
from pathlib import Path
import re
from statistics import mean, median
import struct
import subprocess
import sys
from banks import OUT
from rank import root


def summary(us):
    values = sorted(us)
    return [round(v,2) for v in (mean(values),values[ceil(.95*len(values))-1],
                                  values[ceil(.99*len(values))-1],values[-1])]


def workloads(rows,scale):
    groups = defaultdict(list)
    sample = notes = synth = job = None
    for _,event,a,b,c,d,e in rows:
        if event==43:
            sample = a+b
        elif event==41:
            notes = a>>16,b>>16,c>>16,d>>16
        elif event==29:
            synth = a,b,c
        elif event==31:
            job = (c+d+e)/scale
        elif event==32:
            if b==0 and None not in (sample,notes,synth,job):
                assert synth[1]==c
                groups[sample,*notes,synth[2]].append((job,synth[0]))
            sample = notes = synth = job = None
    return groups


def match(ref,trial):
    # Weight a shared job population by the smaller count in each stratum
    keys = sorted(ref.keys() & trial.keys())
    weights = {k:min(len(ref[k]),len(trial[k])) for k in keys}
    n = sum(weights.values())
    if not n:
        return {}
    result = dict(matched=n)
    for name,group in [('ref',ref),('test',trial)]:
        for i,metric in enumerate(('service','synth')):
            result[name+'_'+metric] = round(sum(weights[k]*mean(v[i] for v in group[k]) for k in keys)/n,2)
    return result


groups = {}


def collect(path):
    dest = OUT/'reports'/path.parent.name/path.name
    dest.mkdir(parents=True,exist_ok=True)
    guard = subprocess.check_output([sys.executable,'experiments/audio-assets/guard.py',path],text=True)
    raw = (path/'frame-pacing.done').read_text()
    meta = dict(line.split('=',1) for line in raw.splitlines())
    rows = list(struct.iter_unpack('<7I',(path/'frame-pacing.bin').read_bytes()))
    data = defaultdict(list)
    for t,event,*fields in rows:
        data[event].append(fields)
    filtered = [r for r in rows if r[1]<39]
    (dest/'frame-pacing.bin').write_bytes(b''.join(struct.pack('<7I',*r) for r in filtered))
    (dest/'frame-pacing.done').write_text(raw.replace(f'rows={len(rows)}',f'rows={len(filtered)}'))
    pacing = subprocess.check_output([sys.executable,'experiments/frame-pacing/report.py',dest],text=True)
    loading = (path/'native-residency.log').read_text()
    result = dict(name=path.parent.name,mode=path.name)
    result.update(meta)
    durations = {round(r[2]*1e6/r[3]) for r in data[29]}
    assert len(durations)==1
    result['job_us'] = durations.pop()
    for line in pacing.splitlines():
        if line.startswith(('Frontend wall (fresh)','Vblank-proxy update intervals','Admission VI to swap (fresh)')):
            result[line.split(' n=')[0].strip()+' ms'] = re.search(r'mean=\s*([0-9.]+)',line)[1]
    result['package_us'] = '/'.join(re.findall(r' us=(\d+)',loading))
    result['queue'] = min(r[1] for r in data[34])
    result['empty_start'],result['empty_end'] = data[34][0][2],data[34][-1][2]
    result['outputs'] = len(data[34])
    result['faults'] = sum(a[3]+a[4] for a in data[34])+sum(a[1] for a in data[24]+data[39]+data[44])
    assert not result['faults']
    result['sources'] = '/'.join(str(sum(n[i]&65535 for n in data[41])) for i in (0,2,3))
    hits, misses = (sum(r[i] for r in data[43]) for i in range(2))
    result.update(hits=hits,misses=misses,hit_pct=round(100*hits/(hits+misses),3))
    for label,kind,col in [('synth',29,0),('commands',29,1),('range',30,0),('publication',30,1),
                           ('overflow_bits',30,4),('invalidate',32,0)]:
        if data[kind]:
            result[label] = round(mean(r[col] for r in data[kind]),2)
    result['notes'] = round(mean(sum(v>>16 for v in n[:4]) for n in data[41]),2)
    if data[44]:
        result.update(zip(('sync','sync95','sync99','sync_max'),summary(a[0] for a in data[44])))
    if data[31]:
        jobs,detail,trial,active = (data[k] for k in (31,32,39,40))
        assert len(jobs)==len(detail)==len(trial)==len(active)
        assert all(t[0]==int(meta['tier']) for t in trial)
        assert all(a[1]==d[3] for a,d in zip(active,detail))
        scale = median(((b[1]-a[1])&0xffffffff)/((b[0]-a[0])&0xffffffff) for a,b in zip(jobs,jobs[1:]))
        clean = [i for i,d in enumerate(detail) if d[1]==0]
        sampled = {d[3] for d in detail if d[1]}
        groups[path] = workloads(rows,scale)
        result.update(clean=len(clean),sampled=len(sampled),ticks_per_us=round(scale,4))
        result.update(zip(('service','p95','p99','maximum'),summary(sum(jobs[i][2:])/scale for i in clean)))
        result['clean_cmd'] = round(mean(detail[i][2] for i in clean),2)
        result['groups'] = sum(trial[i][2] for i in clean)
        result['vme_voices'] = sum(trial[i][3] for i in clean)
        result['hold'] = round(max(active[i][2] for i in clean)/scale,2)
        for opcode,name in [(1,'adpcm'),(5,'resample'),(19,'envelope'),(20,'loads'),(28,'pcm')]:
            result[name] = round(sum(t for op,n,w,t,job in data[33] if job in sampled and op==opcode)/scale/len(sampled),2)
        waits = []
        start = None
        for t,event,*_ in rows:
            if event==25:
                start=t
            elif event==26 and start is not None:
                waits.append((start,t))
                start=None
        margins = {}
        for i,(l,r) in enumerate(zip(jobs,jobs[1:])):
            dt=(r[0]-l[0])&0xffffffff
            spans=[(b-a)&0xffffffff for a,b in waits if (a-l[0])&0xffffffff<=dt and (b-l[0])&0xffffffff<=dt]
            if len(spans)==1:
                margins[i]=result['job_us']-dt+spans[0]
        result['margin'] = min(margins[i] for i in clean if i in margins)
        result['all_margin'] = min(margins.values())
    (dest/'analysis.txt').write_text(guard+'\n'.join(f'{k}={v}' for k,v in result.items())+'\n'+loading+pacing)
    return result


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('label',nargs='?',default='fixed')
parser.add_argument('--exclude',action='append',default=[],help='rejected capture label including prefix')
args = parser.parse_args()
label = args.label
paths = sorted(p.parent for p in root.parent.glob(label+'-*/*/pcm-mode.txt') if (p.parent/'frame-pacing.done').exists())
for rejected in args.exclude:
    assert any(p.parent.name==rejected for p in paths)
    print('Excluded',rejected)
    paths = [p for p in paths if p.parent.name!=rejected]
assert len({(p.parent/'sha256.txt').read_bytes() for p in paths})==1
reports = [collect(p) for p in paths]
for path,r in zip(paths,reports):
    base = r['name']
    ref = label+'-ref'
    for scene in ('meteo','zoness','scalar','switch','transition'):
        if base.startswith(label+'-'+scene):
            ref = label+'-'+scene+'-ref'
    if base==label+'-large-byte':
        ref=label+'-large'
    key = root.parent/ref/path.name
    if key in groups and path in groups and key!=path:
        r['matched_control'] = ref
        r.update(match(groups[key],groups[path]))
with (OUT/(label+'.csv')).open('w') as f:
    fields = dict.fromkeys(k for r in reports for k in r)
    w = csv.DictWriter(f,fields,lineterminator='\n')
    w.writeheader()
    for r in reports:
        w.writerow(r)
        print(*(r.get(k,'-') for k in 'name mode clean service p95 p99 maximum hit_pct synth clean_cmd margin queue sync matched ref_service test_service'.split()))
