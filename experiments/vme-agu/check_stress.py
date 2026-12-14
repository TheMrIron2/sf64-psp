"""Verify one synthetic rollback then a scalar-only suffix."""
from pathlib import Path
import struct
import sys

folder = Path(sys.argv[1])
meta = dict(line.split('=') for line in (folder/'frame-pacing.done').read_text().splitlines())
rows = list(struct.iter_unpack('<7I', (folder/'frame-pacing.bin').read_bytes()))
assert len(rows) == int(meta['rows']) and int(meta['dropped']) == 0
assert [int(meta[k]) for k in ('transitions','audio_start','audio_end','cpu_mhz','me_start','me_end')] == [5,2,2,333,1,1]
jobs = [r[2:] for r in rows if r[1] == 39]
out = [r[2:] for r in rows if r[1] == 34]
assert len(jobs) == sum(r[1] == 31 for r in rows)
assert abs(len(jobs)-len(out)) <= 4 and all(r[1] > 1 and r[2] == out[0][2] and not any(r[3:]) for r in out)
index = next(i for i,j in enumerate(jobs) if j[1])
assert jobs[index][0] == 1 and 249 <= index <= 255
assert all(j[1] == 12 for j in jobs[index:])
assert all(j[2:] == (0,0,0) for j in jobs[index+1:])
assert all(any(j[0] == mode and j[2] for j in jobs[:index]) for mode in (1,2))
print('checked jobs, batches, voices, max hold, error', [r[2:] for r in rows if r[1] == 42][-1])
print('rollback at', index, 'scalar suffix', len(jobs)-index-1, 'outputs', len(out))
