"""Measure the production worker and verify its replay on periodic jobs."""
from pathlib import Path
import subprocess
import sys
from live import edit, gen

mixer = gen/'audio_mixer.c'
mixer.write_text(mixer.read_text().split('#include "experiments/vme-agu/live.h"')[0])
path = gen/'audio_me.c'
src = path.read_text()
a = src.index('    u32 scratch[4096]')
b = src.index('    __asm__ volatile("mtc0', a)
src = src[:a] + src[b:]
src = edit(src, 'if (0 && !storage.failure)', 'if (PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_ENVELOPE] && !storage.failure)')
a = src.index('            JOB[9] = JOB[10]')
b = src.index('            finish = probe_count();', a)
src = src[:a]+'''            storage.groups = storage.voices = storage.active = 0;
            storage.check = JOB[7] == 2;
            sMeResult = PspAudioMixer_ExecuteCommandListMe(commands, commandCount, JOB[7] ? envelope : NULL);
            JOB[8] = storage.failure;
            JOB[9] = storage.groups;
            JOB[10] = storage.voices;
            JOB[12] = JOB[14] = 0;
            JOB[13] = storage.active;
''' + src[b:]
if Path(sys.argv[0]).stem in ('fir', 'wet', 'residual'):
    header = subprocess.check_output(['git', 'show', '9f7b2228cee6f3dcc7c4a84fdca4b2be8ffa395e:src/psp/audio_envelope.h'], text=True)
else:
    header = Path('src/psp/audio_envelope.h').read_text()
header = edit(header, 'end, count, failure;', 'end, count, failure, groups, voices, active, check;')
header = edit(header, '    u16* v = env->setup[env->count];', '''    if (a || b || rate[0] || rate[1]) ++env->active;
    u16* v = env->setup[env->count];''')
header = edit(header, '    // Publish only', '''    ++env->groups;
    env->voices += env->count;
    if (env->check) return 0;
    // Publish only''')
header = edit(header, '    if (env->failure) replay(env, pcm);', '''    if (env->failure) replay(env, pcm);
    else if (env->check && ((u32)(i+1) == env->end || env->count == Voices)) {
        replay(env, pcm);
        for (int l = 0; l < 4; ++l)
            for (int k = 0; k < Length; ++k)
                if (env->output[l][k+32] != channels[l*192+k]) env->failure = 13;
        env->count = 0;
    }''')
path.write_text(edit(src, '#include "src/psp/audio_envelope.h"', header))
