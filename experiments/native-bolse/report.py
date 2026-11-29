"""Compare PSPLink captures of the seeded Bolse windows."""
import argparse
import csv
import math
import statistics
import struct
import zlib
from pathlib import Path

WINDOWS = {'centre': (105, 243), 'edge': (405, 480)}

def records(path):
    with path.open() as stream:
        return [{key: int(value) for key, value in row.items()} for row in csv.DictReader(stream)]

def window(rows, name):
    lo, hi = WINDOWS[name]
    return [r for r in rows if lo <= r['tick'] <= hi]

def avg(rows, column):
    return statistics.mean(r[column] for r in rows)

def quantile(rows, column, q):
    values = sorted(r[column] for r in rows)
    return values[math.ceil(len(values)*q)-1]

def print_pacing(rows):
    mean = avg(rows, 'interval')
    print(f'  {len(rows)} presentations, {1e6/mean:.2f} FPS, intervals '
          f'{mean/1000:.3f} / {quantile(rows,"interval",.95)/1000:.3f} / '
          f'{quantile(rows,"interval",.99)/1000:.3f} ms (mean/p95/p99)')

def read_rgb565(path):
    data = path.read_bytes()
    if len(data) != 480*272*2:
        raise ValueError(f'incomplete framebuffer {path}')
    return bytes(c for (v,) in struct.iter_unpack('<H', data)
                 for c in ((v&31)*255//31, ((v>>5)&63)*255//63, (v>>11)*255//31))

def chunk(kind, data):
    return struct.pack('>I',len(data))+kind+data+struct.pack('>I',zlib.crc32(kind+data))

def compare_image(stock, native, tick, output):
    images = [read_rgb565(p/f'view-{tick}.rgb565') for p in (stock,native)]
    raw = bytearray()
    for y in range(272):
        raw.append(0)
        for image in images:
            raw.extend(image[y*1440:(y+1)*1440])
    output.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',960,272,8,2,0,0,0))+
                       chunk(b'IDAT',zlib.compress(raw))+chunk(b'IEND',b''))
    a,b = (image[12*1440:] for image in images)
    print(f'  tick {tick}, RGB mean absolute error excluding top 12 rows '
          f'{sum(abs(x-y) for x,y in zip(a,b))/len(a):.2f}/255')

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('control','native','isolated'):
        parser.add_argument(name,type=Path)
    args = parser.parse_args()
    control, native = (records(p/'frames.csv') for p in (args.control,args.native))
    for name in WINDOWS:
        arms = [window(rows,name) for rows in (control,native)]
        for label,rows in zip(('control','native'),arms):
            print(name,label)
            print_pacing(rows)
            for key in ('front','world_us','game_draw_us','prep','pack','finish_us','ge_wait_us',
                        'publications','all_draws','texture_binds','all_vertices','all_triangles','objects',
                        'draws','indices','materials','passes','interp','cache_edram','cache_ram'):
                print(f'  {key} {avg(rows,key):.2f}')
            print('  audio/ME/clock',sorted({(r['audio'],r['me'],r['cpu_mhz']) for r in rows}))
        if any(r['passes']!=1 for r in arms[1]):
            raise ValueError(f'{name} contains a compatibility world presentation')
        signatures = [{r['game_tick']:r['signature'] for r in rows} for rows in arms]
        common = signatures[0].keys() & signatures[1].keys()
        print(f'  identical gameplay signatures {sum(signatures[0][t]==signatures[1][t] for t in common)}/{len(common)} common ticks')
        frames = window(records(args.isolated/'isolated.csv'),name)
        for queued in (False, True):
            rows = [r for r in frames if (r['phase']>=24)==queued]
            print('  isolated', 'queued' if queued else 'direct',sorted({r['tick'] for r in rows}))
            print_pacing(rows)
            print('  frontend / world / enqueue and completion us',
                  *(round(avg(rows,k),2) for k in ('front','world_us','enqueue_wait_us')))
            if not rows or any(r['interp']==0 for r in rows): raise ValueError('missing interpolation')
    for tick,name in ((185,'centre'),(440,'edge')):
        compare_image(args.control,args.native,tick,args.native/f'{name}.png')

if __name__ == '__main__':
    main()
