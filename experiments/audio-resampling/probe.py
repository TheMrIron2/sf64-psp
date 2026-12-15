"""Extend only the generated fixed PCM diagnostic."""
from pathlib import Path
import os
from candidate import production

gen = Path('build/experiments/native-bolse/manual-gen')
here = Path('experiments/audio-resampling')


def edit(src, old, new, n=1):
    assert src.count(old) == n, old
    return src.replace(old, new)


path = gen/'audio_mixer.c'
src = path.read_text()
point = src.index('void aResampleImpl(')
candidate = (here/'scalar.h').read_text()
if os.getenv('FIR_SCHEDULE'):
    candidate = production()
src = src[:point] + candidate + '\n' + src[point:]
call = 'aResampleImpl((w0 >> 16) & 0xFF, w0 & 0xFFFF, (s16*) w1);'
src = edit(src, call, '''if (firArm & 32) fir_pair(w0 >> 16, w0, (s16*)w1);
                else '''+call, 2)
src = edit(src, '    s32 segmentStart;', '    const unsigned firArm = OPTIONS[2];\n    s32 segmentStart;', 2)
src = edit(src, '    unsigned decodes = 0;', '''    unsigned source = 0, firCount = 0, checks = 0, errors = 0;
    static PspAudioMixerState shadow[2] __attribute__((aligned(64)));
    s16 histories[2][16];
    costs[0] = costs[1] = 0;''')
src = edit(src, '            u32 stamp = probe_count();', '''            if (opcode == A_ADPCM) source |= 2;
            if (opcode == A_LOADBUFF && w1 >= OPTIONS[0] && w1 < OPTIONS[1]) source |= 1;
            if (opcode == A_RESAMPLE && firCount < 192) {
                volatile unsigned* rec = costs + 2 + firCount*5;
                unsigned flags = (w0 >> 16) & 255;
                s16* st = (s16*)w1;
                rec[0] = (w0 & 65535) | ((flags & A_INIT ? 0u : (u16)st[4]) << 16);
                rec[1] = rspa.in | ((unsigned)rspa.out << 16);
                rec[2] = rspa.nbytes | (flags << 16) | (source << 24) |
                         ((flags & 2 ? (unsigned)(-st[5]) : 0) << 28);
                unsigned seq = i << 16;
                for (int j = 1; j <= 3 && i+j < commandCount; ++j)
                    seq |= (commands[i+j].words.w0 >> 24) << (5*(j-1));
                rec[3] = seq;
                source = 0;
                if ((firArm & 64) && checks < 5 && !errors) {
                    PspAudioMixerState* live = sRspa;
                    for (int k = 0; k < 2; ++k) {
                        sRspa = shadow+k;
                        for (int m = 0; m < sizeof(*live)/4; ++m)
                            ((u32*)sRspa)[m] = ((u32*)live)[m];
                        for (int m = 0; m < 16; ++m) histories[k][m] = st[m];
                        if (k) fir_pair(flags,w0,histories[k]);
                        else aResampleImpl(flags,w0,histories[k]);
                    }
                    sRspa = live;
                    for (int m = 0; m < sizeof(*live)/4; ++m)
                        errors += ((u32*)shadow)[m] != ((u32*)(shadow+1))[m];
                    for (int m = 0; m < 16; ++m) errors += histories[0][m] != histories[1][m];
                    ++checks;
                    costs[1] = checks | (errors << 16);
                }
            }
            u32 stamp = probe_count();''')
src = edit(src, '        if (opcode == A_ADPCM && decodes < 256) costs[decodes++] = ticks;', '''        if (opcode == A_RESAMPLE) {
            if (firCount < 192) costs[6+firCount*5] = ticks;
            costs[0] = ++firCount;
        }
        if (opcode == A_SAVEBUFF) source = 0;''')
path.write_text(src)

path = gen/'audio_me.c'
src = edit(path.read_text(), 'static unsigned costs[256]', 'static unsigned costs[1024]')
src = edit(src, '        JOB[7] = chosen;', '        JOB[15] = options;\n        JOB[7] = chosen;')
src = edit(src, '            for (i = 0; i < 31; i++) {', '''            PACE_EVENT(51, serial, COSTS[0], COSTS[1], JOB[15], 0);
            for (i = 0; i < COSTS[0] && i < 192; ++i) {
                volatile unsigned* r = COSTS + 2 + i*5;
                PACE_EVENT(50, r[0], r[1], r[2], r[3], r[4]);
            }
            for (i = 0; i < 31; i++) {''')
path.write_text(src)

if os.getenv('FIR_GRAPH'):
    src = edit(src, '    CONTROL = 0x18;\n    SYNC();\n    for (int i = 0; i < 8192; ++i) {',
               '''    return fir_trigger();
}

static int fir_trigger(void) {
    CONTROL = 0x18;
    SYNC();
    for (int i = 0; i < 8192; ++i) {''')
    src = edit(src, 'static int run_context(', 'static int fir_trigger(void);\nstatic int run_context(')
    src = edit(src, '#undef STATUS', Path('../images.h').read_text() + (here/'transport.h').read_text() + '\n#undef STATUS')
    src = edit(src, '    int vmeEnabled = 0;', '''    int vmeEnabled = 0;
    FirProbe fir __attribute__((aligned(64)));
    fir.serial = 0;''')
    src = edit(src, '            JOB[8] = storage.failure;', '''            if (sampled && (JOB[15]&128)) {
                for (int k = 970; k < 985; ++k) COSTS[k] = 0;
                if (envelope && !storage.failure && !storage.count && !sMeResult)
                    storage.failure = fir_trial(&fir, COSTS+970);
            }
            JOB[8] = storage.failure;''')
    src = edit(src, '            PACE_EVENT(51,', '''            if (JOB[15]&128) {
                volatile unsigned* q = COSTS+970;
                PACE_EVENT(52, q[0], q[1], q[2], q[3], q[4]);
                PACE_EVENT(53, q[5], q[6], q[7], q[8], q[9]);
                PACE_EVENT(54, q[10], q[11], q[12], q[13], q[14]);
            }
            PACE_EVENT(51,''')
    path.write_text(src)
    path = gen/'audio_mixer.c'
    path.write_text(path.read_text()+'\n'+(here/'vectors.h').read_text())

if os.getenv('FIR_SCHEDULE'):
    path = gen/'audio_me.c'
    src = edit(path.read_text(), '        JOB[15] = options;', '''        extern unsigned assetOptions[16];
        JOB[15] = options | ((options & 256) && (serial & 1) ? 32 : 0);
        ((volatile unsigned*)(0x40000000 | (unsigned)assetOptions))[3] = JOB[15];''')
    src = edit(src, 'JOB[14], 0, 0);', 'JOB[14], JOB[15], 0);')
    path.write_text(src)
    path = gen/'audio_mixer.c'
    src = edit(path.read_text(), 'const unsigned firArm = OPTIONS[2];',
               'const unsigned firArm = OPTIONS[3];', 2)
    path.write_text(src)

if os.getenv('FIR_VERIFY'):
    assert os.getenv('FIR_SCHEDULE')
    path = gen/'audio_mixer.c'
    path.write_text(path.read_text()+'\n'+(here/'stress.c').read_text())
    path = gen/'main.c'
    src = edit(path.read_text(), '    PspAudioPcm_Init();', r'''    extern int fir_selftest(void);
    int matched = fir_selftest();
    FILE* report = fopen("host0:/fir-verify.txt", "w");
    if (!report) return 1;
    fprintf(report, "%d\n", matched);
    fclose(report);
    if (matched != 132736) return 1;
    PspAudioPcm_Init();''')
    path.write_text('#include <stdio.h>\n'+src)

if os.getenv('FIR_FINAL'):
    assert os.getenv('FIR_SCHEDULE')
    path = gen/'audio_mixer.c'
    src = edit(path.read_text(), 'OPTIONS[3];', '(OPTIONS[2] & 256) ? OPTIONS[3] : OPTIONS[2];', 2)
    src = edit(src, 'checks < 5', 'checks < 16 && (flags || firCount % 4 == 0)')
    path.write_text(src)
