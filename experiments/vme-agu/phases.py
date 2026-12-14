"""Measure exact FIR coefficient and relative sample reuse without moving commands."""
from collections import Counter
from math import gcd
from pathlib import Path
import sys

from workload import lists


def describe(folder):
    pitches, phases, lengths, periods = (Counter() for _ in range(4))
    pairs, tables, taps, following = (Counter() for _ in range(4))
    adjacent = segment = task = same_inputs = 0
    for job in lists(folder):
        previous = None
        seen, inputs, whole = set(), set(), set()
        for i, (x, y) in enumerate(job):
            op = x >> 24
            if op == 21:
                previous = None
                seen.clear()
                inputs.clear()
            if op != 5:
                continue
            pitch = x & 65535
            phase = y & 65535
            n = ((y >> 16) + 15 & ~15) // 2
            assert n and (not (x & 65536) or phase == 0)
            steps = [phase + 2*pitch*j for j in range(n)]
            table = bytes(t >> 10 & 63 for t in steps)
            relative = tuple(t >> 16 for t in steps)
            key = (table, relative)
            pitches[pitch] += 1
            phases[phase] += 1
            lengths[n] += 1
            periods[32768 // gcd(32768, pitch)] += 1
            pairs[pitch,phase] += 1
            tables[table] += 1
            taps.update(table)
            following[tuple(w >> 24 for w,_ in job[i+1:i+4])] += 1
            adjacent += table == previous
            previous = table
            segment += table in seen
            same_inputs += key in inputs
            task += table in whole
            seen.add(table)
            inputs.add(key)
            whole.add(table)
    print(folder, 'samples', lengths, 'following', following.most_common(3))
    for label, counts in [('pitch', pitches), ('phase', phases), ('pair', pairs),
                          ('period', periods), ('row', taps)]:
        print(label, len(counts), counts.most_common(6))
    print('period <= 22', sum(v for k,v in periods.items() if k <= 22))
    print('distinct schedules', len(tables), 'adjacent', adjacent, 'same save region', segment,
          'also same relative input', same_inputs, 'same job', task)
    print('top schedules', [(list(k[:8]),v) for k,v in tables.most_common(4)])


if __name__ == '__main__':
    for name in sys.argv[1:]:
        describe(Path(name))
