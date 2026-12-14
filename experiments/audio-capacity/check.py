"""Compare the two changed scalar operations on the host."""

from pathlib import Path
import subprocess
import tempfile
from sources import candidate, original

base = original('audio_mixer.c')
now = candidate()


def function(text, start):
    return text[text.index(start):].split('\n}\n', 1)[0] + '\n}\n'


def routines(text):
    return function(text, 'void aADPCMdecImpl') + function(text, 'void aEnvMixerImpl')


source = '''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <math.h>
#define A_INIT 1
#define A_LOOP 2
#define PspAudioProfile_RecordEnvMixer(...) ((void)0)
typedef int16_t ADPCM_STATE[16];
'''
source += now[now.index('#define ROUND_UP_64'):now.index('static PspAudioMixerState sRspaStorage')]
source += 'static PspAudioMixerState states[2], *sRspa;\n#define rspa (*sRspa)\n'
source += function(now, 'static inline int16_t clamp16')
source += routines(base).replace('aADPCMdecImpl', 'old_decode').replace('aEnvMixerImpl', 'old_env')
source += function(now, 'static inline int32_t adpcm_madd') + function(now, 'static inline int16_t* adpcm_frames') + routines(now)
source += Path('experiments/audio-capacity/cases.c').read_text()
with tempfile.TemporaryDirectory() as folder:
    binary = Path(folder) / 'compare'
    subprocess.run(['cc', '-std=gnu11', '-O2', '-fwrapv', '-fno-strict-aliasing',
                    '-fsanitize=address,undefined', '-fno-sanitize=shift', '-fno-sanitize-recover=all',
                    '-x', 'c', '-', '-o', binary], input=source, text=True, check=True)
    subprocess.run([binary], check=True)

out = Path('src/psp/audio_output.c').read_text()
queue = '''
#include <assert.h>
#include <stddef.h>
#include <string.h>
typedef int SceUID;
#define sceKernelWaitSema(...) ((void)0)
#define sceKernelSignalSema(...) ((void)0)
#define PspPlatform_LogFrame(...) ((void)0)
#define PspPlatform_LogValue(...) ((void)0)
#define PspPlatform_LogLine(...) ((void)0)
'''
queue += out[out.index('#define PSP_AUDIO_RATE'):out.index('static void psp_audio_cleanup_init')]
queue += '\n#endif\n'
queue += function(out, 'static unsigned int psp_audio_record_rejection')
queue += out[out.index('void* PspAudioOutput_Reserve'):]
queue += '''
int main(void) {
    short pcm[2304];
    sThread = 1;
    for (unsigned frames = 1; frames <= 1152; frames++) {
        unsigned bytes = frames * 4;
        for (unsigned i = 0; i < frames * 2; i++) pcm[i] = (short)(i * 3719 + frames);
        pcm[0] = -32768;
        pcm[1] = 32767;
        psp_audio_reset_state();
        void* samples = PspAudioOutput_Reserve(bytes);
        assert(samples);
        memcpy(samples, pcm, bytes);
        assert(PspAudioOutput_Commit(samples, bytes - 1) < 0);
        assert(PspAudioOutput_Commit(samples, bytes) == 0);
        assert(PspAudioOutput_Submit(pcm, bytes) == 0);
        assert(PspAudioOutput_GetQueuedBytes() == 2 * bytes && sQueuedBlocks == 2);
        for (int j = 0; j < 2; j++) {
            assert(sBlocks[j].frames == frames);
            assert(!memcmp(sBlocks[j].samples, pcm, bytes));
        }
#if PSP_LOG_ENABLED
        assert(sPeakSampleMagnitude == 32768 && sNonzeroSamples >= 4);
#else
        assert(!sPeakSampleMagnitude && !sNonzeroSamples);
#endif
    }
}
'''
with tempfile.TemporaryDirectory() as folder:
    binary = Path(folder) / 'queue'
    for logging in (0, 1):
        subprocess.run(['cc', '-std=gnu11', '-O2', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        f'-DPSP_LOG_ENABLED={logging}', '-x', 'c', '-', '-o', binary], input=queue, text=True, check=True)
        subprocess.run([binary], check=True)
    print('Reserved and copied PCM matched for 1 to 1152 frames with logging off and on')

me = Path('src/psp/audio_me.c').read_text()
ranges = '''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
typedef unsigned u32;
typedef int s32;
typedef short s16;
typedef s16 ADPCM_STATE[16];
typedef struct { struct { u32 w0, w1; } words; } Acmd;
'''
abi = Path('include/PR/abi.h').read_text()
ranges += abi[abi.index('#define A_SPNOOP'):abi.index('#define A_CONTINUE')]
ranges += me[me.index('#define PSP_AUDIO_ME_CACHE_LINE_SIZE'):me.index('#define PSP_AUDIO_VME_SMOKE_SAMPLES')]
ranges += me[me.index('typedef struct {\n    void* address;'):me.index('static s32 sPendingCommandCount')]
ranges += me[me.index('static PspAudioMeCacheRange sInputRanges'):me.index('static void psp_audio_me_completion_interrupt')]
ranges += me[me.index('static u32 psp_audio_me_command_dma_size'):me.index('static void psp_audio_me_writeback_inputs')]
ranges += function(original('audio_me.c'), 'static void psp_audio_me_collect_ranges').replace(
    'psp_audio_me_collect_ranges', 'original_collect')
ranges += Path('experiments/audio-capacity/ranges.c').read_text()
with tempfile.TemporaryDirectory() as folder:
    binary = Path(folder) / 'ranges'
    subprocess.run(['cc', '-std=gnu11', '-O2', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-x', 'c', '-', '-o', binary], input=ranges, text=True, check=True)
    subprocess.run([binary], check=True)
