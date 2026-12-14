"""Stop the hardware series on incomplete, silent or faulted windows."""
from pathlib import Path
import struct
import sys
p = Path(sys.argv[1])
meta = dict(line.split('=',1) for line in (p/'frame-pacing.done').read_text().splitlines())
rows = list(struct.iter_unpack('<7I',(p/'frame-pacing.bin').read_bytes()))
assert len(rows) == int(meta['rows']) and not int(meta['dropped'])
assert meta['cpu_mhz']=='333'
jobs = [r for r in rows if r[1]==39]
out = [r for r in rows if r[1]==34]
assert not any(r[3] for r in jobs) and not any(r[3] for r in rows if r[1]==24)
assert out and all(r[3]>1 and r[4]==out[0][4] and not any(r[5:]) for r in out)
if meta['me_start']=='1' and meta['audio_start']=='2':
    assert abs(len(jobs)-len(out))<=4 and meta['me_end']=='1'
notes = [sum(r[2+i]&65535 for r in rows if r[1]==41) for i in range(4)]
print(p,len(jobs),len(out),notes,flush=True)
assert sum(notes)
if (p/'samples.bin').exists():
    blob = (p/'samples.bin').read_bytes()
    assert len(blob)>4 and blob[:4]==bytes(4)
if 'tier' in meta:
    import csv
    cap, flags = map(int,(p/'pcm-mode.txt').read_text().split())
    assert (cap,flags)==(int(meta['tier']),int(meta['options']))
    if cap:
        with Path('build/experiments/audio-assets/coverage.csv').open() as fp:
            row = next(r for r in csv.DictReader(fp) if int(r['KiB'])==cap)
        assert [row[k] for k in ('count','bytes','id_hash','pool_hash')]==[
            meta[k] for k in ('entries','asset_bytes','id_hash','asset_hash')]
    else:
        assert int(meta['asset_bytes'])==0
    if flags&4:
        assert (meta['modes'],meta['switches'])==('7','5')
    assert meta['me_start']==meta['me_end']==str(int(not flags&8))
    assert meta['audio_start']==meta['audio_end']==('1' if p.name=='B1' else '2')
    if p.name=='B1':
        sync = [r for r in rows if r[1]==44]
        assert not jobs and abs(len(sync)-len(out))<=4 and not any(r[3] for r in sync)
    if flags&8:
        assert not jobs
    if jobs:
        assert bool(sum(r[4] for r in jobs))==bool(not flags&2)
    if meta['level'] in ('13','17'):
        assert all(notes[i] for i in (0,2,3))
if (p.parents[1]/'pause-audio-assets').exists():
    sys.exit('Paused between completed captures')
