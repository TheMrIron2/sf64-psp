"""Verify every full image after alternating incremental updates."""
from pathlib import Path
import tempfile
import subprocess

header = Path('src/psp/audio_envelope.h').read_text()
sdk = Path(subprocess.check_output(['psp-config','--pspdev-path'],text=True).strip())/'psp/include/me-core-mapper'
test = '''
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef unsigned u32;
enum { Words = 106, Ring = 2048, Length = 176 };
static volatile u32 REG[Words], CONTROL;
#define SYNC() ((void)0)
'''
for name in ['vme-lib.h','vme-opcodes.h']:
    for l in (sdk/name).read_text().splitlines():
        if l.startswith('#define VME_') and '0x' in l and '(' not in l.split()[1]:
            test += l+'\n'
test += header[header.index('enum { Dry'):header.index('#define TOP')]
test += header[header.index('static void address'):header.index('static void program')]
test += '''
int main(void) {
    u32 ctx[2][Words], *wet = ctx[1];
    envelope_contexts(ctx, Length);
    for(int i=0;i<Words;++i)REG[i]=ctx[0][i];
    for(int n=0;n<100;n++) {
        wet_update(wet);
        for(int i=0;i<Words;++i)assert(REG[i]==wet[i]);
        ctx[0][4] = VME_MUX_BACK_STAGING_0 | (n&1 ? VME_FU_OPCODE_NOT : VME_FU_OPCODE_CLAMP_BACK);
        wet_update(ctx[0]);
        for(int i=0;i<Words;++i)assert(REG[i]==ctx[0][i]);
    }
    puts("200 wet and dry image transitions PASS");
}
'''
with tempfile.TemporaryDirectory() as d:
    binary = Path(d)/'wet'
    subprocess.run(['cc','-std=c11','-O2','-x','c','-','-o',binary], input=test, text=True, check=True)
    subprocess.run([binary],check=True)
