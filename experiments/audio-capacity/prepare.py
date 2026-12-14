"""Add service probes to generated copies of the campaign fixture."""

from pathlib import Path
import os
from sources import original, candidate

mode = os.environ.get('AUDIO_TRIAL', 'compare')
if mode not in ('compare', 'original', 'production', 'ranges', 'predictor'):
    raise ValueError(mode)


gen = Path('build/experiments/native-bolse/manual-gen')


def change(data, old, new):
    if data.count(old) != 1:
        raise ValueError((old, data.count(old)))
    return data.replace(old, new)


timer = '''
static inline unsigned probe_count(void) {
    unsigned t;
    __asm__ volatile("mfc0 %0, $9" : "=r"(t) :: "memory");
    return t;
}
typedef struct {
    unsigned calls, work, ticks;
} ProbeOp;
'''

mix = Path('src/psp/audio_mixer.c').read_text()
if mode == 'original':
    mix = original('audio_mixer.c')
if mode == 'compare':
    mix = candidate()
if mode == 'original':
    mix = mix.replace('s32 commandCount) {\n#endif\n    s32 i;', 's32 commandCount, PspAudioEnvelope* env) {\n#endif\n    s32 i;')
    mix = mix.replace('PspAudioMixer_ExecuteCommandListMe(const Acmd* commands, s32 commandCount)',
                      'PspAudioMixer_ExecuteCommandListMe(const Acmd* commands, s32 commandCount, PspAudioEnvelope* env)')
    mix = mix.replace('psp_audio_mixer_execute_command_list(commands, commandCount);',
                      'psp_audio_mixer_execute_command_list(commands, commandCount, NULL);')
if mode == 'compare':
    base = original('audio_mixer.c')
    decode = base[base.index('void aADPCMdecImpl'):].split('\n}\n', 1)[0] + '\n}\n'
    env = base[base.index('void aEnvMixerImpl'):].split('\n}\n', 1)[0] + '\n}\n'
    start = mix.index('#if PSP_AUDIO_PROFILE\nstatic s32 psp_audio_mixer_execute')
    mix = (mix[:start] + """
static PspAudioMixerState shadow __attribute__((aligned(64)));
#undef rspa
#define rspa (*target)
""" + decode.replace('void aADPCMdecImpl(', 'static void original_decode(PspAudioMixerState* target, ')
           + env.replace('void aEnvMixerImpl(', 'static void original_envelope(PspAudioMixerState* target, ')
           + '#undef rspa\n#define rspa (*sRspa)\n'
           + Path('experiments/audio-capacity/compare.inc.c').read_text()
           + mix[start:].replace('aADPCMdecImpl(', 'probe_decode(').replace('aEnvMixerImpl(', 'probe_envelope('))
mix = change(mix, '#if PSP_AUDIO_PROFILE\nstatic u32 psp_audio_profile_command_work',
             '#if 1\nstatic u32 psp_audio_profile_command_work')
start = mix.index('#if PSP_AUDIO_PROFILE\nstatic s32 psp_audio_mixer_execute')
end = mix.index('s32 PspAudioMixer_ExecuteCommandList(')
sample = mix[start:end].replace('psp_audio_mixer_execute_command_list', 'probe_execute')
sample = change(sample, '        switch (opcode) {', '''
            u32 units = psp_audio_profile_command_work(w0, w1);
            u32 stamp = probe_count();
        switch (opcode) {''')
sample = change(sample, '        }\n#if PSP_AUDIO_PROFILE\n        if (profile) {', '''
        }
        op[opcode].ticks += probe_count() - stamp;
        op[opcode].work += units;
        op[opcode].calls++;
        if (opcode == A_ENVMIXER) voices++;
        if (i == segmentEnd - 1) {
            if (voices > op[31].work) op[31].work = voices;
            if (voices >= 16) op[31].ticks++;
            op[31].calls++;
            voices = 0;
        }
#if PSP_AUDIO_PROFILE
        if (profile) {''')
sample = change(sample, 'static s32 probe_execute(const Acmd* commands,\n                                                s32 commandCount, PspAudioEnvelope* env) {',
                's32 probe_execute(const Acmd* commands, s32 commandCount, ProbeOp* op) {\n    PspAudioEnvelope* env = NULL;\n    unsigned voices = 0;')
(gen/'audio_mixer.c').write_text(mix + timer + sample)

me = (gen/'audio_me.c').read_text()
me = change(me, 'if (PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_ENVELOPE] &&', 'if (0 &&')

old = original('audio_me.c')
start = 'static void psp_audio_me_collect_ranges'
end = 'static void psp_audio_me_writeback_inputs'
control = old[old.index(start):old.index(end)]
if mode in ('compare', 'original', 'predictor'):
    me = me[:me.index(start)] + control + me[me.index(end):]
if mode == 'ranges':
    me = me[:me.index(start)] + control.replace('psp_audio_me_collect_ranges', 'collect_original') + me[me.index(start):]

me = change(me, '__attribute__((noinline, aligned(4))) void meLibOnProcess(void) {', timer + '''
extern s32 probe_execute(const Acmd*, s32, ProbeOp*);
static volatile unsigned probe[16] __attribute__((aligned(64), section(".uncached")));
static volatile ProbeOp stats[32] __attribute__((aligned(64), section(".uncached")));
#define JOB ((volatile unsigned*)(0x40000000 | (unsigned)probe))
#define OPS ((volatile ProbeOp*)(0x40000000 | (unsigned)stats))
static unsigned serial;

__attribute__((noinline, aligned(4))) void meLibOnProcess(void) {
    __asm__ volatile("mtc0 $zero, $9\\nmtc0 %0, $11\\nsync\\nnop\\nnop\\nnop" :: "r"(~0u) : "memory");''')
me = change(me, '            if (sMeInvalidateMixer) {', '''
            unsigned sampled = JOB[0];
            unsigned begin = probe_count(), mix, finish, end;
            if (sMeInvalidateMixer) {''')
me = change(me, '            sMeResult = PspAudioMixer_ExecuteCommandListMe(commands, commandCount, envelope);', '''
            mix = probe_count();
            if (sampled) {
                ProbeOp op[32];
                unsigned i;
                for (i = 0; i < 32; i++) {
                    op[i].calls = op[i].work = op[i].ticks = 0;
                }
                sMeResult = probe_execute(commands, commandCount, op);
                for (i = 0; i < 32; i++) OPS[i] = op[i];
            } else {
                sMeResult = PspAudioMixer_ExecuteCommandListMe(commands, commandCount, NULL);
            }
            finish = probe_count();''')
me = change(me, '            psp_audio_me_writeback_outputs_me(commands, commandCount);', '''
            psp_audio_me_writeback_outputs_me(commands, commandCount);
            meLibSync();
            end = probe_count();
            JOB[1] = begin;
            JOB[2] = mix - begin;
            JOB[3] = finish - mix;
            JOB[4] = end - finish;
            JOB[5] = probe_count();
            JOB[6] = probe_count() - JOB[5];''')
me = change(me, '    psp_audio_me_collect_ranges(commands, commandCount);\n    psp_audio_me_writeback_inputs();', '''
    {
        unsigned begin = sceKernelGetSystemTimeLow(), collected, published;
        psp_audio_me_collect_ranges(commands, commandCount);
        collected = sceKernelGetSystemTimeLow();
        psp_audio_me_writeback_inputs();
        published = sceKernelGetSystemTimeLow();
        JOB[0] = ++serial % 17 == 0;
        PACE_EVENT(30, collected - begin, published - collected, sInputRangeCount,
                   sWriteRangeCount, sInputRangeOverflow | (sWriteRangeOverflow << 1));
    }''')
me = change(me, '    psp_audio_me_invalidate_writes();', '''
    {
        unsigned begin = sceKernelGetSystemTimeLow(), elapsed, i;
        psp_audio_me_invalidate_writes();
        elapsed = sceKernelGetSystemTimeLow() - begin;
        PACE_EVENT(31, sPendingStart, JOB[1], JOB[2], JOB[3], JOB[4]);
        PACE_EVENT(32, elapsed, JOB[0], sPendingCommandCount, serial, JOB[6]);
        if (JOB[0] && gPaceActive) {
            for (i = 0; i < 32; i++) {
                if (OPS[i].calls) PACE_EVENT(33, i, OPS[i].calls, OPS[i].work, OPS[i].ticks, serial);
            }
        }
    }''')
if mode == 'compare':
    me = change(me, 'static unsigned serial;', """
static unsigned serial;
unsigned gAudioArm;
extern void Probe_Select(unsigned, unsigned);
extern unsigned Probe_Checked(unsigned);""")
    me = change(me, '        JOB[0] = ++serial % 17 == 0;', """        JOB[0] = ++serial % 17 == 0;
        gAudioArm = serial & 3;
        JOB[7] = gAudioArm;""")
    me = change(me, '            mix = probe_count();', """            Probe_Select(JOB[7], sampled);
            mix = probe_count();""")
    me = change(me, '            JOB[5] = probe_count();', """            JOB[8] = Probe_Checked(0);
            JOB[9] = Probe_Checked(1);
            JOB[10] = Probe_Checked(2);
            JOB[5] = probe_count();""")
    me = change(me, '        if (JOB[0] && gPaceActive) {', """        PACE_EVENT(36, JOB[7], JOB[8], JOB[9], JOB[10], serial);
        if (JOB[0] && gPaceActive) {""")
(gen/'audio_me.c').write_text(me)

thread = Path('src/audio/audio_thread.c').read_text()
thread = change(thread, '        gCurAbiCmdBuffer =\n            AudioSynth_Update', '''
        unsigned begin = sceKernelGetSystemTimeLow();
        gCurAbiCmdBuffer =
            AudioSynth_Update''')
thread = change(thread, '                            aiBuffer, gAiBuffLengths[aiBuffIndex]);', '''
                            aiBuffer, gAiBuffLengths[aiBuffIndex]);
        PACE_EVENT(29, sceKernelGetSystemTimeLow() - begin, abiCmdCount,
                   gAiBuffLengths[aiBuffIndex], gAudioBufferParams.samplingFrequency, audioMode);''')
(gen/'audio_thread.c').write_text('#include "experiments/frame-pacing/trace.h"\n' + thread)

out = (gen/'audio_output.c').read_text()
out = change(out, '        sceKernelDcacheWritebackInvalidateRange(block->samples, blockBytes);', '''
        unsigned begin = sceKernelGetSystemTimeLow(), cache;
        sceKernelDcacheWritebackInvalidateRange(block->samples, blockBytes);
        cache = sceKernelGetSystemTimeLow() - begin;''')
out = change(out, '        sReadIndex = (sReadIndex + 1)', '''
        PACE_EVENT(34, cache, sQueuedBlocks, sStarvations, sOutputErrors + (outputResult < 0), sRejectedSubmissions);
        sReadIndex = (sReadIndex + 1)''')
if mode in ('original', 'compare'):
    base = original('audio_output.c')
    out = out[:out.index('int PspAudioOutput_Commit(')] + base[base.index('int PspAudioOutput_Commit('):]
    out = out.replace("    for (i = 0; i < sampleCount; i++) {\n        int sample = inputSamples[i];\n        unsigned int magnitude", """
    unsigned scan = sceKernelGetSystemTimeLow();
    for (i = 0; i < sampleCount; i++) {
        int sample = inputSamples[i];
        unsigned int magnitude""", 1)
    out = change(out, '    block->frames = frames;\n    sReservedBlock = NULL;', '''
    PACE_EVENT(35, sceKernelGetSystemTimeLow() - scan, frames, nonzeroSamples, peakSampleMagnitude, 0);
    block->frames = frames;
    sReservedBlock = NULL;''')
if mode == 'compare':
    out = change(out, '    unsigned scan = sceKernelGetSystemTimeLow();', """
    extern unsigned gAudioArm;
    unsigned scan = sceKernelGetSystemTimeLow();
    if (!(gAudioArm & 1))""")
    out = change(out, 'peakSampleMagnitude, 0);', 'peakSampleMagnitude, gAudioArm);')
(gen/'audio_output.c').write_text(out)

if mode in ('production', 'predictor'):
    bridge = (gen/'renderer_bridge.c').read_text()
    fixture = Path('experiments/frame-pacing/trace.inc.c').read_text()
    fixture = change(fixture, 'static int sPaceMode;', 'static int sPaceMode;\nunsigned gAudioControl;')
    fixture = change(fixture, '    scePowerSetClockFrequency(333, 333, 166);', '''
    if (sPaceMode == 'B') {
        gAudioControl = options;
        options = 0;
        if (gAudioControl == 1) PspSettings_SetGraphicsQuality(PSP_GRAPHICS_ACCURATE);
    }
    scePowerSetClockFrequency(333, 333, 166);''')
    fixture = change(fixture, "sPaceMode == 'O' ? PSP_AUDIO_OFF : PSP_AUDIO_ASYNC",
                     "(sPaceMode == 'O' || gAudioControl == 3) ? PSP_AUDIO_OFF : "
                     "gAudioControl == 1 ? PSP_AUDIO_SYNC : PSP_AUDIO_ASYNC")
    fixture = change(fixture, 'PspSettings_GetActiveGraphicsQuality() == PSP_GRAPHICS_FAST',
                     'PspSettings_GetActiveGraphicsQuality() == '
                     '(gAudioControl == 1 ? PSP_GRAPHICS_ACCURATE : PSP_GRAPHICS_FAST)')
    fixture = change(fixture, '    fclose(file);\n}\n\nvoid Pace_Boundary', '''
    fprintf(file, "quality=%d\\ncontrol=%u\\n", PspSettings_GetActiveGraphicsQuality(), gAudioControl);
    fclose(file);
}

void Pace_Boundary''')
    (gen/'renderer_bridge.c').write_text(change(bridge, '#include "experiments/frame-pacing/trace.inc.c"', fixture))
    me = change(me, 'static unsigned serial;', 'static unsigned serial;\nextern unsigned gAudioControl;')
    me = change(me, '        JOB[0] = ++serial % 17 == 0;', '''        JOB[0] = ++serial % 17 == 0;
        JOB[11] = gAudioControl == 2 ? 166000 : 0;''')
    me = change(me, '            if (sMeInvalidateMixer) {', '''
            unsigned delay = JOB[11];
            if (delay) while (probe_count() - begin < delay) {}
            if (sMeInvalidateMixer) {''')
    (gen/'audio_me.c').write_text(me)

if mode == 'ranges':
    me = change(me, '        psp_audio_me_collect_ranges(commands, commandCount);', '''
        if (serial & 1) {
            psp_audio_me_collect_ranges(commands, commandCount);
        } else {
            collect_original(commands, commandCount);
        }''')
    me = change(me, '        JOB[0] = ++serial % 17 == 0;', '''
        PACE_EVENT(38, serial & 1, collected - begin, published - collected, commandCount, serial);
        JOB[0] = ++serial % 17 == 0;''')
    (gen/'audio_me.c').write_text(me)
    synth = Path('src/audio/audio_synthesis.c').read_text()
    synth = change(synth, '    aCmdPtr = aList;\n    for (i = gAudioBufferParams.ticksPerUpdate;', '''
    unsigned begin = sceKernelGetSystemTimeLow(), build;
    aCmdPtr = aList;
    for (i = gAudioBufferParams.ticksPerUpdate;''')
    synth = change(synth, '    aiBufPtr = (s32*) aiBufStart;', '''
    build = sceKernelGetSystemTimeLow();
    aiBufPtr = (s32*) aiBufStart;''')
    synth = change(synth, '    *cmdCount = aCmdPtr - aList;', '''
    *cmdCount = aCmdPtr - aList;
    PACE_EVENT(37, build - begin, sceKernelGetSystemTimeLow() - build, *cmdCount, 0, 0);''')
    (gen/'audio_synthesis.c').write_text('#include "experiments/frame-pacing/trace.h"\n' + synth)
else:
    (gen/'audio_synthesis.c').write_text(Path('src/audio/audio_synthesis.c').read_text())
