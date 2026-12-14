"""Rotate the three pass reference and full or incremental staged wet sums."""
from pathlib import Path
from integrated import edit, gen

header = Path('src/psp/audio_envelope.h').read_text()
wet = header[header.index('static void wet_context'):header.index('static void envelope_contexts')]
wet = wet.replace('#pragma GCC unroll 35\n', '').replace('static const unsigned char changed', 'const unsigned char changed')
path = gen/'audio_me.c'
src = path.read_text()
src = edit(src, 'static int run_context(const u32* ctx) {', '''
static inline unsigned probe_count(void);
''' + wet + '''
static int run_context(const u32* ctx, int delta) {''')
src = edit(src, '    program(ctx);', '    if (delta) wet_update(ctx); else program(ctx);')
src = edit(src, 'active, check;', 'active, check, arm, entered, hold, wet[Words];')
src = edit(src, '        env->end = i+length;', '''        env->end = i+length;
        env->entered = probe_count();''')
src = edit(src, '    ++env->groups;', '''    unsigned held = probe_count() - env->entered;
    if (held > env->hold) env->hold = held;
    ++env->groups;''')
src = edit(src, '''    for (int pass = 0; pass < 3; ++pass) {
        if (run_context(env->ctx[pass])) {''', '''    for (int pass = 0; pass < (env->arm ? 2 : 3); ++pass) {
        int delta = env->arm == 2 && (env->count > 1 || pass);
        if (run_context((env->arm && pass) ? env->wet : env->ctx[pass], delta)) {''')
src = edit(src, '                    envelope_contexts(storage.ctx, Length);', '''
                    envelope_contexts(storage.ctx, Length);
                    wet_context(storage.wet);''')
src = edit(src, '            storage.check = JOB[7] == 2;', '''
            storage.arm = JOB[7];
            storage.hold = 0;
            storage.check = JOB[0];''')
src = edit(src, 'commands, commandCount, JOB[7] ? envelope : NULL);','commands, commandCount, envelope);')
src = edit(src, '            JOB[12] = JOB[14] = 0;', '''            JOB[12] = 0;
            JOB[14] = storage.hold;''')
a = src.index('        JOB[7] = 0;')
b = src.index('        JOB[11] =', a)
src = src[:a]+'''        JOB[7] = JOB[0] = 0;
        if (gPaceActive && ++windowJob <= gAguLimit) {
            JOB[7] = gAguArm ? gAguArm-1 : windowJob % 3;
            JOB[0] = windowJob <= 6 || !(windowJob % 17);
        }
''' + src[b:]
path.write_text(src)
path = gen/'renderer_bridge.c'
path.write_text(edit(path.read_text(), 'limit <= 640 && arm <= 2', 'limit <= 640 && arm <= 3'))
