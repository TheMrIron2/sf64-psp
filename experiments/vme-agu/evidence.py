"""Write the original context words and cost breakdowns from saved responses."""
from pathlib import Path
import struct
import sys

from run import metrics, fields

seen = {}
for name in sys.argv[1:]:
    for path in sorted(Path(name).glob('*.out')):
        env = path.stat().st_size == 1380
        data = struct.unpack('<345I' if env else '<316I', path.read_bytes())
        q = struct.unpack('<8I' if env else '<12I', path.with_suffix('.in').read_bytes())
        labels = metrics if env else fields
        context = data[len(labels):len(labels) + (318 if env else 106)]
        if context not in seen:
            seen[context] = len(seen)
            for i in range(len(context)//106):
                print('context', seen[context], i,
                      ' '.join(f'{k}={v:08x}' for k,v in enumerate(context[106*i:106*i+106]) if v))
        print(path.stem, 'context', seen[context], 'request', *q,
              'result', *data[:len(labels)])
        if not env and q[0] == 3:
            print('input', *data[294:])
            print('output', *data[118:294])
