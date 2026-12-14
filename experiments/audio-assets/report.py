"""Validate the rotation and separate clean service from command samples."""
from collections import defaultdict
from pathlib import Path
from statistics import mean
import struct
import subprocess
import sys
from banks import OUT
sys.path.insert(0,str(Path('experiments/vme-agu').resolve()))
from service import analyse


def report(path):
    rows, scale = analyse(path)
    details = {}
    op = defaultdict(dict)
    synth = publish = notes = None
    for _,event,a,b,c,d,e in rows:
        if event == 29:
            synth = (a,b)
        if event == 30:
            publish = (a,b,e)
        if event == 41:
            notes = a,b,c,d
        if event == 31:
            service = (c+d+e)/scale
        if event == 32:
            phase, serial, invalidate = b,d,a
            if synth and publish and notes:
                assert synth[1] == c
                details[d] = (synth[0],*publish[:2],invalidate,publish[2],sum(x>>16 for x in notes),service)
            synth = publish = notes = None
        if event == 33:
            op[e][a] = d/scale
        if event == 39 and serial in details:
            details[serial] += (a,phase,d)
    clean = [x for x in details.values() if len(x)==10 and x[-2]==0]
    ref = defaultdict(list)
    for x in clean:
        if x[-3]==0:
            ref[x[5]].append(x[6])
    for arm,name in enumerate(('ADPCM','PCM','VAG','hybrid')):
        group = [x for x in clean if x[-3]==arm]
        if not group:
            continue
        sampled = [op[k] for k,x in details.items() if len(x)==10 and x[-3:-1]==(arm,2)]
        print(name,'synth, range, publish, invalidate us, overflow bits, notes, VME voices',
              [round(mean(x[i] for x in group),2) for i in (0,1,2,3,4,5,9)])
        matches = [(mean(ref[x[5]]),x[6]) for x in group if x[5] in ref]
        if matches:
            print('matched note count',len(matches),[round(mean(col),2) for col in zip(*matches)])
        print('sampled',len(sampled),'opcode us', {k:round(sum(s.get(k,0) for s in sampled)/len(sampled),2)
                                                for k in (1,5,19,20,27,28) if sampled})
    dest = OUT/'reports'/path.parent.name/path.name
    dest.mkdir(parents=True,exist_ok=True)
    filtered = [r for r in rows if r[1]<39]
    (dest/'frame-pacing.bin').write_bytes(b''.join(struct.pack('<7I',*r) for r in filtered))
    meta = (path/'frame-pacing.done').read_text()
    print(meta,(path/'native-residency.log').read_text())
    (dest/'frame-pacing.done').write_text(meta.replace(f'rows={len(rows)}',f'rows={len(filtered)}'))
    sys.stdout.flush()
    subprocess.run([sys.executable,'experiments/frame-pacing/report.py',dest],check=True)


for path in sys.argv[1:]:
    report(Path(path))
