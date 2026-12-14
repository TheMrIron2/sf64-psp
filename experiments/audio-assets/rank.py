"""Rank every sample by measured time and incremental resident bytes."""
import csv
import struct
from collections import Counter
from pathlib import Path
from statistics import median
from banks import samples, OUT

root = Path('build/experiments/frame-pacing/captures/assets-census')


def capture(scene):
    raw = (root/scene/'samples.bin').read_bytes()
    assert raw[:4]==bytes(4) and len(raw)>4
    return list(struct.iter_unpack('<6I',raw[4:]))


def size(k):
    return ((samples[k]['end']+15)//16+1)*32


def rank(scenes):
    costs, calls, starts = Counter(), Counter(), Counter()
    for scene in scenes:
        events = struct.iter_unpack('<7I',(root/scene/'frame-pacing.bin').read_bytes())
        jobs = [r[2:] for r in events if r[1]==31]
        scale = median(((b[1]-a[1])&0xffffffff)/((b[0]-a[0])&0xffffffff) for a,b in zip(jobs,jobs[1:]))
        rows = capture(scene)
        print(scene, len(rows),'bookOffsets',Counter(r[4]>>24 for r in rows),'flags',Counter((r[4]>>16)&255 for r in rows))
        for job,ticks,k,pos,flags,note in rows:
            costs[k] += ticks/scale
            calls[k] += 1
            starts[k] += flags >> 16 & 1
    total = sum(costs.values())
    print(scenes,len(costs),'active',sum(map(size,costs)),'bytes')
    fields = ['id','bank','pcm_bytes','commands','starts','decode_us','us_per_KiB']
    order = sorted(samples,key=lambda k:(-costs[k]/size(k),k))
    with (OUT/f'rank-{scenes}.csv').open('w') as fp:
        w = csv.writer(fp)
        w.writerow(fields)
        for k in order:
            w.writerow([hex(k),samples[k]['bank'],size(k),calls[k],starts[k],round(costs[k],2),round(1024*costs[k]/size(k),2)])
    for kib in (128,256,512,1024,2048,4096,8192,16384,32768):
        used = saved = 0
        for k in order:
            if used+size(k)<=1024*kib:
                used += size(k)
                saved += costs[k]
        print(kib,'KiB',used,round(100*saved/total,3),'%')
    return [k for k in order if costs[k]]


if __name__ == '__main__':
    for scenes in ('A','B','AB'):
        keys = rank(scenes)
    print(' '.join(hex(k) for k in keys))
