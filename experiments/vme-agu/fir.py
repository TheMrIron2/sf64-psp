"""Generate alternating fixed phase FIR and shipping controls with compact envelopes."""
from integrated import edit, gen
from pathlib import Path

path = gen/'audio_me.c'
src = edit(path.read_text(), 'static unsigned serial, windowJob;', '''
static unsigned serial, windowJob;
extern void fir_begin(unsigned);
extern void fir_report(volatile unsigned*);''')
src = edit(src, '            storage.check = JOB[7] == 2;', '''
            storage.check = 0;
            fir_begin(JOB[7]);''')
src = edit(src, 'commands, commandCount, JOB[7] ? envelope : NULL);', '''commands, commandCount, envelope);
            if (sampled) fir_report((volatile unsigned*)OPS);''')
src = edit(src, '        PACE_EVENT(39,', '''
        if (JOB[0]) {
            volatile unsigned* firRows = (volatile unsigned*)OPS;
            for (i = 0; i < 4; ++i)
                PACE_EVENT(46, i, firRows[4*i], firRows[4*i+1], firRows[4*i+2], firRows[4*i+3]);
        }
        PACE_EVENT(39,''')
path.write_text(src)
path = gen/'audio_mixer.c'
src = path.read_text()
start = src.index('void aResampleImpl(')
end = src.index('\n}', start)+2
original = src[start:end]
loop = original[original.index('    do {'):original.index('    state[4] =')]
fixed = Path('experiments/vme-agu/fir.inc.c').read_text()
candidate = original.replace('void aResampleImpl(', 'static void fixed_resample(')
candidate = edit(candidate, loop, fixed + '\n')
candidate = Path('experiments/vme-agu/fir_sample.inc.c').read_text() + candidate
probe = Path('experiments/vme-agu/fir_probe.inc.c').read_text()
src = src[:end] + '\n' + candidate + '\n' + probe + src[end:]
call = '                aResampleImpl((w0 >> 16) & 0xFF, w0 & 0xFFFF, (s16*) w1);'
src = src.replace(call, '''                if (firArm == 2) fir_check(w0 >> 16, w0, (s16*)w1);
                else if (firArm == 1) fixed_resample(w0 >> 16, w0, (s16*)w1);
                else aResampleImpl(w0 >> 16, w0, (s16*)w1);''', 1)
path.write_text(src)

path = gen/'audio_me.c'
src = edit(path.read_text(), '    program(ctx);\n    CONTROL = 0x18;', '''    program(ctx);
    return fir_trigger();
}

static int fir_trigger(void) {
    CONTROL = 0x18;''')
src = edit(src, 'static int run_context(', 'static int fir_trigger(void);\nextern void fir_edges(void);\nstatic int run_context(')
src = edit(src, '#undef STATUS', 'static inline unsigned probe_count(void);\n' +
           Path('experiments/vme-agu/fir_vme.inc.c').read_text() + '\n#undef STATUS')
src = edit(src, '    int vmeEnabled = 0;', '''    int vmeEnabled = 0;
    u32 firCtx[3][Words], edges = 1;''')
src = edit(src, '                    envelope_contexts(storage.ctx, Length);', '''
                    envelope_contexts(storage.ctx, Length);
                    fir_contexts(firCtx);''')
src = edit(src, '            if (sampled) fir_report((volatile unsigned*)OPS);', '''
            if (sampled) {
                volatile unsigned* rows = (volatile unsigned*)OPS;
                fir_report(rows);
                for (int k = 16; k < 27; ++k) rows[k] = 0;
                if (edges) {
                    fir_edges();
                    edges = 0;
                }
                if (envelope && !storage.failure && !storage.count && !sMeResult)
                    storage.failure = fir_measure(firCtx, rows+16);
            }''')
src = edit(src, '            volatile unsigned* firRows = (volatile unsigned*)OPS;', '''
            volatile unsigned* firRows = (volatile unsigned*)OPS;
            PACE_EVENT(47, firRows[16], firRows[17], firRows[18], firRows[19], firRows[20]);
            PACE_EVENT(48, firRows[21], firRows[22], firRows[23], firRows[24], firRows[25]);
            PACE_EVENT(49, firRows[26], firRows[27], JOB[8], 0, 0);''')
path.write_text(src)
