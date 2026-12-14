"""Verify one synthetic exit with no retry and continuous output."""
from pathlib import Path
import struct
import sys

folder = Path(sys.argv[1])
meta = dict(line.split('=', 1) for line in (folder/'frame-pacing.done').read_text().splitlines())
rows = list(struct.iter_unpack('<7I', (folder/'frame-pacing.bin').read_bytes()))
assert len(rows) == int(meta['rows']) and not int(meta['dropped'])
assert [int(meta[k]) for k in ('me_start', 'me_end', 'audio_start', 'audio_end')] == [1, 0, 2, 2]


def events(k):
    return [r[2:] for r in rows if r[1] == k]


exit_row, = events(43)
assert exit_row == (6, 0xfffffffe, 0xfffffffe, 0, 0xfffffffe)
assert events(45) == [(0, 2112, 1, 0, 0)]
assert not any(r[1] for r in events(39))
assert sum(r[2] for r in events(39)) > 0
assert not any(r[1] in (30, 31) for r in rows[1+next(i for i,r in enumerate(rows) if r[1]==43):])
cpu = events(44)
assert cpu and all(r[0] and not any(r[1:]) for r in cpu)
output = events(34)
assert output and abs(len(output)-len(cpu)-len(events(31))) <= 4
assert all(r[1] > 1 and r[2] == output[0][2] and not any(r[3:]) for r in output)
print('ME completions including injected exit', len(events(31)), 'exit/boot/init/owner/error', exit_row)
print('Silenced bytes', events(45)[0][1], 'scalar jobs', len(cpu), 'outputs', len(output),
      'empty count at entry and exit', output[0][2], output[-1][2])
