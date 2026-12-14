"""Compile the accepted scalar mixer for offline conversion and replay."""
import ctypes as ct
import os
import re
import subprocess
from pathlib import Path
from banks import OUT, data

here = Path(__file__).parent
mixer = Path('src/psp/audio_mixer.c').read_text()
abi = Path('include/PR/abi.h').read_text()
prefix = '''
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef uint64_t u64;
typedef s16 ADPCM_STATE[16], RESAMPLE_STATE[16];
typedef struct PspAudioEnvelope PspAudioEnvelope;
typedef struct { struct { unsigned w0, w1; } words; } Acmd;
#define PspAudioProfile_RecordEnvMixer(...) ((void)0)
#undef __SSE2__
''' + '\n'.join(re.findall(r'^#define A_\w+[ \t]+(?:0x)?[0-9A-F]+\b',abi,re.M))+'\n'


def compile_code(name, code, shared=True):
    path = OUT/name
    flags = ['-shared','-fPIC'] if shared else ['-no-pie']
    if not shared and os.environ.get('PCM_ASAN'):
        flags += ['-g', '-fsanitize=address', '-fno-omit-frame-pointer']
    subprocess.run(['cc','-O3','-fwrapv','-fno-strict-aliasing','-Wno-int-to-pointer-cast','-Wno-pointer-to-int-cast','-Wno-int-conversion',
                    '-I.',*flags,'-x','c','-','-lm','-o',path],input=code,text=True,check=True)
    return ct.CDLL(str(path)) if shared else path


def original():
    code = prefix + mixer[mixer.index('#define ROUND_UP_64'):mixer.index('void aSaveBufferImpl')]
    code += mixer[mixer.index('void aLoadADPCMImpl'):mixer.index('void aInterleaveImpl')]
    code += mixer[mixer.index('void aSetLoopImpl'):mixer.index('static uint16_t lower_4bit')]+'''\n#endif
void decode(const void* book, unsigned bytes, const void* input, unsigned frames, short* out, void* loop) {
    ADPCM_STATE state;
    unsigned flags = loop ? A_LOOP : A_INIT;
    if (loop) aSetLoopImpl(loop);
    aLoadADPCMImpl(bytes, book);
    while (frames) {
        unsigned n = frames > 32 ? 32 : frames;
        aSetBufferImpl(0,0x450,0x650,n*32);
        memcpy(BUF_U8(0x450),input,n*9);
        aADPCMdecImpl(flags,state);
        memcpy(out,BUF_U8(0x650),32+n*32);
        frames -= n;
        input = (const unsigned char*)input + n*9;
        out += n*16;
        flags = A_CONTINUE;
    }
}
'''
    return compile_code('original.so',code).decode


def convert(decode, s):
    frames = (s['end']+15)//16
    book = bytes.fromhex(s['book'])
    assert s['header'] & ~2 == 0 and s['order']==2 and len(book)==32*s['predictors'] <= 256
    inp = data[s['offset']:s['offset']+9*frames]
    assert len(inp) == 9*frames and all((x&15)<s['predictors'] for x in inp[::9])
    output = ct.create_string_buffer(32*(frames+1))
    decode(book,len(book),inp,frames,output,None)
    pcm = output.raw
    restart = None
    if s['count']:
        first = s['start']//16+1
        hist = bytes.fromhex(s['history'])
        decode(book,len(book),inp[first*9:],frames-first,output,hist)
        restart = output.raw[:(frames-first+1)*32]
        if pcm[first*32:] == restart:
            restart = None
    return pcm,restart


if __name__ == '__main__':
    from banks import samples
    decode = original()
    total = loops = 0
    for s in samples.values():
        pcm, restart = convert(decode,s)
        total += len(pcm)
        if restart:
            print('distinct loop',hex(s['offset']),s['start'],len(restart))
            loops += len(restart)
    print(total,loops)
