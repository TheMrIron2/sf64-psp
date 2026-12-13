"""Reweight scalar costs to the timed window by exact command count."""
from collections import defaultdict
from pathlib import Path
from statistics import mean, median
import struct
import sys


def jobs(folder, arm):
    rows = list(struct.iter_unpack('<7I', (folder/'frame-pacing.bin').read_bytes()))
    def group(event):
        return [r[2:] for r in rows if r[1] == event]
    service = group(31)
    scale = median(((b[1]-a[1]) & 0xffffffff)/((b[0]-a[0]) & 0xffffffff)
                   for a,b in zip(service, service[1:]))
    for job,detail,trial in zip(service, group(32), group(39), strict=True):
        assert trial[1] == 0
        if trial[0] == arm:
            yield detail[2], sum(job[2:])/scale


root = Path(sys.argv[1])
for level in 'AB':
    left, right = root/'agu-scalar', root/'agu-levels'
    assert (left/'sha256.txt').read_bytes() == (right/'sha256.txt').read_bytes()
    scalar = defaultdict(list)
    for count, cost in jobs(left/level, 0):
        scalar[count].append(cost)
    paired = [(mean(scalar[n]), cost) for n,cost in jobs(right/level, 1) if n in scalar]
    baseline, candidate = map(mean, zip(*paired))
    print(level, len(paired), 'matched jobs, scalar and VME us', baseline, candidate)
