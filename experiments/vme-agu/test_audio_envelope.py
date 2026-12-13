"""Check the shipping dependency scan and four-channel commit with fake DMA."""
from pathlib import Path
import os
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
src = (root / 'src/psp/audio_envelope.h').read_text()
abi = (root / 'include/PR/abi.h').read_text().split('ACMD_SIZE')[0]
ops = re.findall(r'^#define (A_\w+)\s+(\d+)\s*$', abi, re.M)
test = ''.join(f'#define {op} {number}\n' for op, number in ops)
test += """
#include <assert.h>
#include <stdint.h>
#include <string.h>
typedef uint32_t u32;
typedef uint16_t u16;
typedef int16_t s16;
typedef struct { struct { unsigned w0, w1; } words; } Acmd;
typedef struct PspAudioEnvelope PspAudioEnvelope;
"""
test += src[src.index('enum { Words'):src.index('#define STATUS')]
test += src[src.index('static int envelope_scratch'):src.index('enum { Dry')]
test += src[src.index('struct PspAudioEnvelope {'):src.index('static int run_context')]
test += """
#define meCoreDcacheWritebackInvalidateRange(p,n) ((void)0)
#define meCoreDcacheInvalidateRange(p,n) ((void)0)
#define meCoreMemcpy memcpy
#define offset(lane) (lane)
#define program(p) ((void)0)
static int fault, corrupt;
static int transfer(s16* out, int lane, int count, unsigned control) {
    assert(control == 0x5a && count == Length);
    for (int i = 0; i < count; ++i) out[i] = lane + 1;
    if (lane == corrupt) out[count] = 0;
    return lane == fault;
}
"""
test += src[src.index('static int finish_group'):src.index('static void replay')]
test += """
int main(void) {
    Acmd voice = {{0x1345b000, 0x99b1c9e1}};
    Acmd list[] = {voice, {{0, 0}}, voice};
    list[2].words.w0 |= 2;
    assert(envelope_span(list, 3, 176, 2) == 3);
    assert(envelope_span(list, 2, 176, 2) == 1);
    list[2].words.w0 |= 1;
    assert(envelope_span(list, 3, 176, 2) == 1);
    list[2] = voice;
    for (int op = 0; op < 256; ++op) {
        list[1].words.w0 = (unsigned)op << 24;
        int valid = op == A_SPNOOP || op == A_SETBUFF || op == A_SETLOOP ||
                    op == A_LOADADPCM || op == A_ENVSETUP1 || op == A_ENVSETUP2;
        assert(envelope_span(list, 3, 176, 2) == (valid ? 3 : 1));
    }
    list[1] = (Acmd){{0x0a000450, 0x09800010}};
    assert(envelope_span(list, 3, 176, 2) == 3);
    ++list[1].words.w1;
    assert(envelope_span(list, 3, 176, 2) == 1);
    PspAudioEnvelope env = {0};
    s16 channels[4*192] = {0};
    for (int i = 0; i <= 8; ++i) {
        fault = i < 4 ? i : -1;
        corrupt = i - 4;
        env.count = 4;
        assert(finish_group(&env, channels) == (i < 4 ? 5 : i < 8 ? 6 : 0));
        assert(env.count == (i < 8 ? 4 : 0));
        for (int j = 0; j < 4*192; ++j)
            assert(channels[j] == (i < 8 || j%192 >= Length ? 0 : j/192+1));
    }
}
"""
with tempfile.TemporaryDirectory() as work:
    exe = Path(work)/'envelope'
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-x', 'c', '-', '-o', str(exe)], input=test, text=True, check=True)
    subprocess.run([exe], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
print('Envelope barriers and atomic publication PASS')
