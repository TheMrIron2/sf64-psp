"""Export the soundfont census and per-reference metadata."""
from pathlib import Path
import sys
sys.path.insert(0,str(Path('src/psp').resolve()))
from audio_banks import (Counter, samples, banks, data, refs, slots, headers, books,
                         objects)

priority = [int(x,0) for x in Path(__file__).with_name('rotation.txt').read_text().split()]
order = priority + sorted(set(samples)-set(priority),key=lambda k:(samples[k]['bank']!='INST',k))
selected = [k for k in order if k in priority or samples[k]['bank'] in ('SFX','INST')]

OUT = Path('build/experiments/audio-assets')
OUT.mkdir(parents=True, exist_ok=True)

if __name__ == '__main__':
    import csv
    print('slots',slots, 'objects',Counter(k for k,_,_ in objects),'headers',len(headers),'books',len(books))
    print(len(samples),'samples',len(refs),'refs',len(set(r[-2] for r in refs)), 'tunings', min(r[-2] for r in refs),max(r[-2] for r in refs))
    for bank, (base,size) in banks.items():
        group = [s for s in samples.values() if s['bank']==bank]
        print(bank, len(group), size, *(sum(s[k] for s in group) for k in ('length','end')),
              'loops',sum(bool(s['count']) for s in group), 'short/long', min(s['end'] for s in group), max(s['end'] for s in group))
    for k in ('header','order','predictors','count','book','sha256'):
        c = Counter(s[k] for s in samples.values())
        print(k,len(c), c if len(c)<30 else '')
    for fn in (lambda s:s['offset']%16, lambda s:s['length']-9*((s['end']+15)//16),
               lambda s:s['start']%16 if s['count'] else -1):
        print(Counter(fn(s) for s in samples.values()).most_common(24))
    with (OUT/'samples.csv').open('w') as fp:
        w = csv.DictWriter(fp,next(iter(samples.values())).keys())
        w.writeheader()
        w.writerows(samples.values())
    with (OUT/'refs.csv').open('w') as fp:
        w = csv.writer(fp)
        w.writerow('font kind slot zone header book offset tuning flags'.split())
        w.writerows(refs)
