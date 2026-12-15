"""Run inside the isolated PCM source tree."""
from pathlib import Path
import runpy
import subprocess
import sys

assets = Path('experiments/audio-assets')
sys.path.insert(0, str(assets))
import decoder
from candidate import production

here = Path('experiments/audio-resampling')
candidate = (here/'scalar.h').read_text() if '--paired' in sys.argv else production()
m = decoder.mixer
start = m.index('void aResampleImpl(')
end = m.index('\n#else\n\nstatic const ALIGN_ASSET', start)
oracle = m[start:end].replace('aResampleImpl(', 'reference(')
wrapper = '''
static void aResampleImpl(uint8_t flags, uint16_t pitch, RESAMPLE_STATE state) {
    PspAudioMixerState* live = sRspa;
    PspAudioMixerState snapshot = *live;
    RESAMPLE_STATE history;
    memcpy(history,state,32);
    sRspa = &snapshot;
    reference(flags,pitch,history);
    sRspa = live;
    fir_pair(flags,pitch,state);
    if (__builtin_memcmp(history,state,32) || __builtin_memcmp(live,&snapshot,sizeof(snapshot))) {
        fprintf(stderr,"FIR mismatch flags %u pitch %u in %x out %x size %d\\n",
                flags,pitch,rspa.in,rspa.out,rspa.nbytes);
        abort();
    }
}
'''
decoder.mixer = m[:start] + oracle + candidate + wrapper + m[end:]
test = (decoder.prefix + m[m.index('#define ROUND_UP_64'):m.index('static inline int32_t clamp32')]
        + oracle + candidate + wrapper + (here/'stress.c').read_text())
binary = decoder.OUT/'stress'
subprocess.run(['cc','-std=c11','-O2','-fwrapv','-fno-strict-aliasing','-no-pie',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all','-x','c','-','-o',binary],
               text=True,input=test,check=True)
subprocess.run([binary],check=True)
sys.argv[1:] = ['A','B'] + [f'../pcm-{s}/B' for s in
    'corneria meteo zoness titania venom andross title menu ending'.split()]
runpy.run_path(str(assets/'replay.py'))
runpy.run_path(str(assets/'producer.py'))
