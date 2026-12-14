"""Read US soundfonts using the game's big endian pointer layout."""
import sys
import hashlib
import re
import struct
from collections import Counter
from pathlib import Path

table = Path('src/audio/audio_tables.c').read_text()
data = Path('baserom/audio_table.us.rev1.bin').read_bytes()
fonts = Path('baserom/audio_bank.us.rev1.bin').read_bytes()
if (hashlib.sha256(data).hexdigest() != 'b6affda77a2b348bc7daef7747ea69fefcd48268247ab250c1ed3898d36a8835' or
    hashlib.sha256(fonts).hexdigest() != '565859977afa5257a3f114c97de557d91fa6456c229781aafc871a0462a35998'):
    if __name__ == '__main__':
        Path(sys.argv[1]).write_text('')
        sys.exit(0)
    raise ValueError('Unverified sample or soundfont bank')

banks = dict(zip(('SFX','MAP','VOICE','INST'), [(int(a,16), int(b,16)) for a,b in
    re.findall(r'\{ (0x\w+), (0x\w+), MEDIUM_CART',table.split('AudioTable gSeq')[0])]))
samples = {}
refs = []
slots = Counter()
objects = set()
headers = set()
books = set()
book_offsets = {}
for font, fields in enumerate(re.findall(r'^ +SOUNDFONT_ENTRY\((.+)\)', table, re.M)):
    base, size, _, _, bank, other, ni, nd = fields.split(', ')
    bank = bank.removeprefix('SAMPLES_')
    start, extent = banks[bank]
    assert other == 'SAMPLES_NONE'
    f = fonts[int(base,0):][:int(size,0)]

    def word(i):
        return struct.unpack_from('>I', f, i)[0]

    for kind, array, count in [('drum',word(0),int(nd)), ('instrument',4,int(ni))]:
        for index in range(count):
            obj = word(array + index*4)
            if not obj:
                continue
            slots[kind, bank] += 1
            objects.add((kind,font,obj))
            zones = [4] if kind == 'drum' else ([8] if f[obj+1] else [])+[16]+([24] if f[obj+2]!=127 else [])
            for zone in zones:
                head, tuning = struct.unpack_from('>If',f,obj+zone)
                assert head and head % 4 == 0
                headers.add((font,head))
                h, off, loop, book = struct.unpack_from('>4I',f,head)
                length = h & 0xffffff
                assert off+length <= extent
                offset = off+start
                lo, end, repeat = struct.unpack_from('>III',f,loop)
                history = f[loop+16:loop+48] if repeat else b''
                order, predictors = word(book), word(book+4)
                coefs = f[book+8:book+8+order*predictors*16]
                books.add((font,book))
                book_offsets[offset] = int(base,0)+book+8
                sample = dict(bank=bank, offset=offset, header=h>>24, length=length, start=lo, end=end,
                              count=repeat, history=history.hex(), order=order, predictors=predictors,
                              book=coefs.hex(), sha256=hashlib.sha256(data[offset:offset+length]).hexdigest())
                if dict(samples.setdefault(offset,sample), header=h>>24) != sample:
                    raise ValueError(f'Conflicting sample at {offset:#x}')
                refs.append((font,kind,index,zone,head,book,offset,tuning,h>>24))


def plan():
    lines = []
    sizes = [0]*7
    last = -1
    for line in Path('src/psp/audio_priority.txt').read_text().splitlines():
        k, mask = (int(x, 0) for x in line.split())
        s = samples[k]
        length = (s['end']+15)//16
        if not (last < k and 0 < mask < 128 and s['header'] in (0, 2) and s['order']==2 and
                s['predictors'] in (2, 4) and k+9*length <= len(data) and book_offsets[k]%2 == 0):
            raise ValueError(f'Invalid PCM sample {k:#x}')
        if any((v & 15) >= s['predictors'] for v in data[k:k+9*length:9]):
            raise ValueError(f'Invalid ADPCM predictor at {k:#x}')
        last = k
        for bit, kib in enumerate((128, 256, 512, 1024, 2048, 4096, 6144)):
            if mask & (1 << bit):
                sizes[bit] += (length+1)*32
                if sizes[bit] > kib*1024:
                    raise ValueError(f'PCM tier exceeds {kib} KiB')
        lines.append('    { %d, %d, %d, %d, %d },' % (k,s['end'],book_offsets[k],32*s['predictors'],mask))
    return '\n'.join(lines)+'\n'


if __name__ == '__main__':
    Path(sys.argv[1]).write_text(plan())
