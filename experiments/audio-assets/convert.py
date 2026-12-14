"""Generate the optional boot package and local codec evaluation material."""
import ctypes as ct
import struct
from banks import samples, OUT, priority, order, selected
from decoder import compile_code, convert, here, original



def checksum(data):
    h = 2166136261
    for (x,) in struct.iter_unpack('<I',data):
        h = ((h^x)*16777619)&0xffffffff
    return h


def generate():
    decode = original()
    codec = compile_code('vag.so',(here/'encode.c').read_text())
    manifest, resident, diagnostic = bytearray(),bytearray(),bytearray()
    index, offsets, failed = [],[],[]
    with (OUT/'all.pcm').open('wb') as linear, (OUT/'all.vag').open('wb') as compact:
        for k in order:
            sample = samples[k]
            pcm,restart = convert(decode,sample)
            if restart:
                failed.append(k)
                continue
            n = len(pcm)//2
            vag = ct.create_string_buffer(20*((n+27)//28))
            restored = ct.create_string_buffer(len(pcm))
            codec.encode(pcm,n,sample['start']+16 if sample['count'] else -1,vag,restored)
            offsets.append((k,linear.tell(),compact.tell(),n))
            linear.write(pcm)
            compact.write(vag.raw)
            if k in priority:
                index.append((k,len(diagnostic)))
                diagnostic.extend(vag.raw)
            if k in selected:
                manifest.extend(struct.pack('<4I',k,sample['end'],len(pcm),checksum(pcm)))
                resident.extend(pcm)
    print('linear', (OUT/'all.pcm').stat().st_size, 'checkpointed',(OUT/'all.vag').stat().st_size,
          'resident',len(resident), 'entries',len(manifest)//16,'fallbacks',failed)
    assert not failed and len(resident)<=6144*1024 and len(manifest)//16<=192
    (OUT/'sf64.pcm').write_bytes(struct.pack('<3I',0x314d4350,len(manifest)//16,checksum(manifest))+manifest+resident)
    (OUT/'offsets.txt').write_text(''.join('%d %d %d %d\n'%r for r in offsets))
    (OUT/'trial.vag').write_bytes(diagnostic)
    (OUT/'vag.inc').write_text(''.join('{%d,%d},\n'%r for r in index))


if __name__ == '__main__':
    generate()
