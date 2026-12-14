"""Sample the production interpreter separately from clean and PCM check jobs."""
from wet import edit, gen

mixer = gen/'audio_mixer.c'
src = mixer.read_text()
a = src.index('static inline int16_t* adpcm_frames(')
b = src.index('\n}', a)+2
frames = src[a:b].replace('adpcm_frames(', 'feedback_frames(unsigned* elapsed, ')
a = src.index('void aADPCMdecImpl(')
b = src.index('\n}', a)+2
decode = src[a:b].replace('void aADPCMdecImpl(', 'static void feedback_decode(unsigned* elapsed, ')
decode = frames+'\n'+decode.replace('adpcm_frames(', 'feedback_frames(elapsed, ')
decode = edit(decode, '            int j, k;', '            int j, k;\n            unsigned start;')
decode = decode.replace('#if defined(TARGET_PSP)\n#pragma GCC unroll 8', '''            start = probe_count();
#if defined(TARGET_PSP)
#pragma GCC unroll 8''', 1)
decode = edit(decode, '                *out++ = clamp16(acc);\n            }', '''                *out++ = clamp16(acc);
            }
            *elapsed += probe_count() - start;''')
a = src.index('static s32 probe_execute')
probe = src[a:]
probe = edit(probe, 'ProbeOp* op) {\n    PspAudioEnvelope* env = NULL;', 'ProbeOp* op, PspAudioEnvelope* env, unsigned work) {')
probe = edit(probe, '            case A_ADPCM:', '''            case A_ADPCM:
                if (work) {
                    feedback_decode(&op[30].ticks, (w0 >> 16) & 0xFF, (s16*) w1);
                    op[30].calls++;
                    break;
                }''')
mixer.write_text(src[:a].removesuffix('#if PSP_AUDIO_PROFILE\n')+decode+'\n#if PSP_AUDIO_PROFILE\n'+probe)

path = gen/'audio_me.c'
src = path.read_text()
src = edit(src, 'ProbeOp*);','ProbeOp*, PspAudioEnvelope*, unsigned);')
src = edit(src, 'wet[Words];', '''wet[Words];
    u32 profile, prep, program, wait, gather, dma, checks, both, ticks, mask;
    volatile int planes[6][4];''')
src = edit(src, '    const unsigned char changed[]', '    static const unsigned char changed[]')
src = edit(src, '    for (unsigned j = 0; j < sizeof(changed);', '''#pragma GCC unroll 35
    for (unsigned j = 0; j < sizeof(changed);''')
src = edit(src, '    unsigned held = probe_count() - env->entered;\n    if (held > env->hold) env->hold = held;\n','')
src = edit(src,'    env->count = 0;\n    return 0;', '''    unsigned held = probe_count() - env->entered;
    if (held > env->hold) env->hold = held;
    env->count = 0;
    return 0;''')
# Clone only the sampled implementation to keep timing jobs free of per pass probes
a = src.index('static int run_context(')
b = src.index('#undef STATUS',a)
sample = src[a:b].replace('run_context(', 'sample_run(').replace('finish_group(', 'sample_finish(').replace('replay(', 'sample_replay(')
sample = sample.replace('int PspAudioEnvelope_Mix(', 'static int sample_mix(')
sample = edit(sample, 'sample_run(const', 'sample_run(PspAudioEnvelope* env, const')
sample = edit(sample, 'if (sample_run((', 'if (sample_run(env, (')
sample = edit(sample, '    if (delta) wet_update(ctx); else program(ctx);', '''    unsigned start = probe_count();
    if (delta) wet_update(ctx); else program(ctx);
    unsigned issued = probe_count();
    env->program += issued-start;''')
sample = edit(sample, '    CONTROL = 0x18;\n    SYNC();', '''    CONTROL = 0x18;
    SYNC();
    if (env->profile == 3) {
        unsigned busy = STATUS;
        unsigned before = probe_count(), mask = 0;
        int x = env->checks & 31;
        for (int p = 0; p < 6; ++p) {
            volatile int* v = env->planes[p];
            int d = v[0]*x + v[1]*(x-8) + v[2]*(x+5) + v[3];
            mask |= (d < -4) << p;
        }
        env->mask = env->mask*33 + mask;
        unsigned elapsed = probe_count()-before;
        if (busy & STATUS & 0x800) {
            ++env->both;
            env->ticks += elapsed;
        }
        ++env->checks;
    }''')
sample = edit(sample,'            return STATUS & 0xa00;', '''            env->wait += probe_count()-issued;
            return STATUS & 0xa00;''')
sample = edit(sample,'        if (transfer(row+32, offset(lane), Length, 0x5a)) return 5;', '''        unsigned before = probe_count();
        if (transfer(row+32, offset(lane), Length, 0x5a)) return 5;
        env->dma += probe_count()-before;''')
sample = edit(sample,'    if (env->failure) return 0;', '''    unsigned start = probe_count();
    if (env->failure) return 0;''')
sample = edit(sample,'    for (int pass = 0;', '''    env->prep += probe_count()-start;
    for (int pass = 0;''')
sample = edit(sample, '        env->failure = sample_finish(env, channels);', '''    {
        start = probe_count();
        env->failure = sample_finish(env, channels);
        env->gather += probe_count()-start;
    }''')
src = src[:a]+sample+src[a:]
k = src.index('int PspAudioEnvelope_Mix(')
src = src[:k]+edit(src[k:], '    if (env->failure) return 0;', '''    if (env->profile)
        return sample_mix(env, list, i, end, pcm, channels, vol, rate, wet, wetRate);
    if (env->failure) return 0;''')
src = edit(src,'            storage.check = JOB[0];\n            sMeResult = PspAudioMixer_ExecuteCommandListMe(commands, commandCount, envelope);','''            storage.check = sampled == 1;
            storage.profile = sampled >= 2 ? sampled : 0;
            ProbeOp op[32];
            if (storage.profile) {
                for (int i = 0; i < 32; ++i) op[i].calls = op[i].work = op[i].ticks = 0;
                storage.prep = storage.program = storage.wait = storage.gather = storage.dma = 0;
                storage.checks = storage.both = storage.ticks = storage.mask = 0;
                for (int i = 0; i < 6; ++i)
                    for (int j = 0; j < 4; ++j) storage.planes[i][j] = (i*3+j*5)%11-5;
                sMeResult = probe_execute(commands, commandCount, op, envelope, sampled == 3);
            } else sMeResult = PspAudioMixer_ExecuteCommandListMe(commands, commandCount, envelope);''')
src = edit(src, '            JOB[1] = begin;', '''            if (storage.profile) {
                for (int i = 0; i < 32; ++i) OPS[i] = op[i];
                OPS[27] = (ProbeOp){storage.prep, storage.program, storage.wait};
                OPS[28] = (ProbeOp){storage.gather, storage.dma, storage.checks};
                OPS[29] = (ProbeOp){storage.both, storage.ticks, storage.mask};
            }
            JOB[1] = begin;''')
src = edit(src, '        PACE_EVENT(40, JOB[13], serial, JOB[14], 0, 0);', '''        PACE_EVENT(40, JOB[13], serial, JOB[14], 0, 0);
        if (JOB[0] >= 2 && gPaceActive) {
            for (i = 0; i <= 30; ++i)
                if (OPS[i].calls || i >= 27)
                    PACE_EVENT(33, i, OPS[i].calls, OPS[i].work, OPS[i].ticks, serial);
        }''')
src = edit(src, '            JOB[0] = windowJob <= 6 || !(windowJob % 17);', '''            JOB[0] = windowJob <= 6 || !(windowJob % 29) ? 1 :
                     !(windowJob % 11) ? 2 : !(windowJob % 23) ? 3 : 0;''')
path.write_text(src)
