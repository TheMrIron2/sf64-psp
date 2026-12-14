"""Differentially test the generated PSP FIR arms with persistent history."""
from pathlib import Path
import subprocess
import tempfile

src = Path('build/experiments/vme-agu/fir/audio_mixer.c').read_text()
test = '''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define A_INIT 1
typedef int16_t s16;
typedef uint16_t u16;
typedef int16_t ADPCM_STATE[16], RESAMPLE_STATE[16];
'''
test += src[src.index('#define ROUND_UP_64'):src.index('static PspAudioMixerState sRspaStorage')]
test += 'static PspAudioMixerState data[3], *sRspa;\n#define rspa (*sRspa)\n'
test += src[src.index('static int16_t resample_table'):src.index('static inline int32_t clamp32')]
test += src[src.index('void aResampleImpl('):src.index('s16 firExample')]
test += src[src.index('s16 firExample'):src.index('static inline unsigned fir_ticks')]
test += 'static unsigned fir_ticks(void) { return 0; }\n'
test += src[src.index('static void fir_check('):src.index('void fir_edges(')]
test += '''
int main(void) {
    RESAMPLE_STATE history[3] = {0};
    unsigned seed = 41;
    const unsigned pitch[] = {0x8000,0x4000,0x5800,0xffff,0x8001,0x3fff,0};
    for (int t = 0; t < 65536; ++t) {
        unsigned p = pitch[t < 32768 ? t%3 : t%7];
        unsigned flags = t == 0 || (t > 32768 && t%19 == 0) ? 1 : (t%5==1 ? 2 : 0);
        data[0].in = 0x620 + (t%8)*2;
        data[0].out = t%23 ? 0x450 : 0x626;
        data[0].nbytes = t < 32768 || t%3 ? 352 : 320 + t%65;
        for (int j=0;j<1400;++j) {
            seed=1664525*seed+1013904223;
            data[0].buf[j]=t%7 ? seed>>24 : (j&1 ? 0x80 : 0);
        }
        data[2] = data[1] = data[0];
        sRspa=data;
        aResampleImpl(flags,p,history[0]);
        sRspa=data+1;
        fixed_resample(flags,p,history[1]);
        sRspa=data+2;
        fir_check(flags,p,history[2]);
        assert(!memcmp(data,data+2,sizeof(data[0])));
        assert(!memcmp(history[0],history[2],sizeof(RESAMPLE_STATE)));
        assert(!memcmp(data,data+1,sizeof(data[0])));
        assert(!memcmp(history[0],history[1],sizeof(RESAMPLE_STATE)));
    }
    for (int i=0;i<3;++i) assert(!fir.rows[i][3]);
    assert(fir.overlap);
    printf("%u overlapping shadow checks PASS\\n", fir.overlap);
    puts("65536 FIR comparisons including 32768 fixed schedule calls PASS");
}
'''
with tempfile.TemporaryDirectory() as d:
    binary = Path(d)/'fir'
    subprocess.run(['cc', '-std=c11', '-O2', '-fwrapv', '-fno-strict-aliasing',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-x', 'c', '-', '-o', binary], input=test, text=True, check=True)
    subprocess.run([binary], check=True)
