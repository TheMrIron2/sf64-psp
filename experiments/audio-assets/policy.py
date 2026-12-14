"""Solve one offline knapsack per budget and compare the same sets across scenes."""
from collections import Counter
import csv
import struct
from rank import root, size, samples, OUT
from convert import checksum

budgets = (128,256,512,1024,2048,4096,6144)
paths = {'aquas': root/'A', 'bolse': root/'B'}
for name in 'corneria meteo zoness titania venom andross title menu ending'.split():
    paths[name] = root.parent/('pcm-'+name)/'B'


def optimum(scores):
    keys = sorted(scores)
    limit = min(sum(map(size,keys)),1024*max(budgets))//32
    best, picks = [0]*(limit+1), [0]*(limit+1)
    for i,k in enumerate(keys):
        cost = size(k)//32
        bit = 1 << i
        for b in range(limit,cost-1,-1):
            value = best[b-cost]+scores[k]
            if value > best[b]:
                best[b], picks[b] = value, picks[b-cost]|bit
    return {b:{k for i,k in enumerate(keys) if picks[min(b*32,limit)] & (1 << i)} for b in budgets}


def greedy(order, budget, stop=False):
    selected = set()
    for k in order:
        if size(k) <= budget:
            selected.add(k)
            budget -= size(k)
        elif stop:
            break
    return selected


def percent(cost, selected):
    return round(100*sum(cost[k] for k in selected)/sum(cost.values()),3)


def main():
    normalized = []
    per_second = Counter()
    scenes, calls, raw, scores = {},Counter(),Counter(),Counter()
    for name,p in paths.items():
        events = list(struct.iter_unpack('<7I',(p/'frame-pacing.bin').read_bytes()))
        durations = {round(r[4]*1e6/r[5]) for r in events if r[1]==29}
        assert len(durations)==1
        duration = durations.pop()
        jobs = sum(r[1]==31 for r in events)
        buf = (p/'samples.bin').read_bytes()
        assert buf[:4]==bytes(4) and jobs
        cost = scenes[name] = Counter()
        for job,ticks,k,pos,flags,note in struct.iter_unpack('<6I',buf[4:]):
            assert flags>>24 == 0 and k in samples
            cost[k] += ticks
            calls[k] += 1
        raw.update(cost)
        normalized.append(Counter({k:round(v*1000/jobs) for k,v in cost.items()}))
        scores.update(normalized[-1])
        per_second.update({k:round(v*1e6/(jobs*duration)) for k,v in cost.items()})
        print(name,jobs,len(cost),sum(map(size,cost)),Counter(samples[k]['bank'] for k in cost))
    print('union',len(scores),sum(map(size,scores)),sum(calls.values()))
    order = sorted(scores,key=lambda k:(-scores[k]/size(k),k))
    with (OUT/'campaign.csv').open('w') as f:
        w = csv.writer(f,lineterminator='\n')
        w.writerow(['offset','bank','bytes','calls','ticks','scenes','score_per_KiB',*scenes])
        for k in order:
            w.writerow([hex(k),samples[k]['bank'],size(k),calls[k],raw[k],sum(k in s for s in scenes.values()),
                        round(scores[k]*1024/size(k)),*(s[k] for s in scenes.values())])
    tiers = optimum(scores)
    timed = optimum(per_second)
    cold = sorted((k for k in samples if k not in scores and samples[k]['bank'] in ('INST','SFX')),
                  key=lambda k:(samples[k]['bank']!='INST',size(k),k))
    manifest = Counter()
    pcm = (OUT/'all.pcm').read_bytes()
    chunks = {k:pcm[a:a+2*n] for k,a,_,n in (map(int,l.split()) for l in (OUT/'offsets.txt').read_text().splitlines())}
    with (OUT/'coverage.csv').open('w') as f:
        w = csv.writer(f,lineterminator='\n')
        w.writerow(['KiB','count','bytes','id_hash','pool_hash','prefix','skip','shared','scene_ceiling',*scenes])
        local = [optimum(s) for s in normalized]
        for bit,(b,keys) in enumerate(tiers.items()):
            if len(keys)==len(scores):
                keys.update(greedy(cold,1024*b-sum(map(size,keys))))
            print(b,'KiB equal duration coverage',percent(per_second,keys),'optimum',percent(per_second,timed[b]))
            for k in keys:
                manifest[k] |= 1<<bit
            blob = b''.join(chunks[k] for k in sorted(keys))
            assert len(blob)==sum(map(size,keys))<=1024*b
            ids = b''.join(struct.pack('<I',k) for k in sorted(keys))
            upper = 100*sum(sum(scores_for_scene[k] for k in opt[b]) for scores_for_scene,opt in
                            zip(normalized,local))/sum(scores.values())
            w.writerow([b,len(keys),len(blob),f'{checksum(ids):08x}',f'{checksum(blob):08x}',
                        *(percent(scores,greedy(order,1024*b,stop)) for stop in (True,False)),
                        percent(scores,keys),round(upper,3),*(percent(s,keys) for s in scenes.values())])
    (OUT/'priority.txt').write_text(''.join(f'{k:#x} {manifest[k]:#x}\n' for k in sorted(manifest)))


if __name__ == '__main__':
    main()
