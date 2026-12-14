"""Rotate four arms on successive jobs and charge all handovers separately."""
from pathlib import Path


def generate(gen, edit):
    path = gen/'audio_synthesis.c'
    src = path.read_text()
    src = edit(src, 'static unsigned noteCount[4];', r'''static unsigned noteCount[4];
unsigned assetArm, assetSwitch;
static unsigned window;
static const unsigned trial[][2] = {
#include "build/experiments/audio-assets/vag.inc"
};
extern const unsigned char vagData[];
__asm__(".pushsection .rodata\n.balign 64\nvagData:\n.incbin \"build/experiments/audio-assets/trial.vag\"\n.balign 64\n.popsection");
static const unsigned char* vagFor[64];
static unsigned rankFor[64];
''')
    src = edit(src, '    aCmdPtr = aList;', '''    assetSwitch = 0;
    if (gPaceActive) {
        assetArm = (window/6)%4;
        assetSwitch = window%6 == 0;
        ++window;
    }
    aCmdPtr = aList;''')
    src = edit(src, 'AudioSynth_FindPcm(Sample* sample,', 'AudioSynth_FindPcm(unsigned note, Sample* sample,')
    src = edit(src, '    return PspAudioPcm_Find(', '''    for (i = 0; i < ARRAY_COUNT(trial); ++i)
        if (trial[i][0] == (uintptr_t)ptr - gSampleBankTable->base.romAddr) break;
    rankFor[note] = i;
    vagFor[note] = i < ARRAY_COUNT(trial) ? vagData + trial[i][1] : NULL;
    return PspAudioPcm_Find(''')
    src = edit(src, 'AudioSynth_FindPcm(bookSample,', 'AudioSynth_FindPcm(noteIndex, bookSample,')
    src = edit(src, '            pcm = asset->pcm;', '''            pcm = asset->pcm;
            if (assetArm == 0 || (assetArm == 2 && !vagFor[noteIndex]) ||
                (assetArm == 3 && rankFor[noteIndex] >= 5)) pcm = NULL;''')
    src = edit(src, '                    aLoadBuffer(aList++, first, dest, (nFramesToDecode + 1) * 32);', '''                    if (assetArm == 2) {
                        unsigned pos = first-pcm;
                        aList->words.w0 = (27u<<24) | ((nFramesToDecode+1)<<17) | ((pos%28)<<12) | dest;
                        aList->words.w1 = (uintptr_t)(vagFor[noteIndex] + (pos/28)*20);
                        ++aList;
                    } else {
                        aLoadBuffer(aList++, first, dest, (nFramesToDecode + 1) * 32);
                    }''')
    path.write_text(src)

    path = gen/'audio_mixer.c'
    src = path.read_text()
    src = edit(src, '#include "sys.h"', '#include "sys.h"\n#include "experiments/audio-assets/vag.h"')
    src = src.replace('            case A_LOADBUFF:', '''            case 27:
                vag_read((const VagBlock*)w1, (w0>>12)&31, BUF_S16(w0&4095), ((w0>>17)&127)*16);
                break;
            case A_LOADBUFF:''')
    src = edit(src, '        op[opcode].ticks += ticks;', '''        if (opcode == A_LOADBUFF && (w0&65535) >= 0x5f0 && (w0&65535) < 0x800) {
            ++op[28].calls;
            op[28].ticks += ticks;
            op[28].work += ((w0>>16)&255)*16;
        }
        op[opcode].ticks += ticks;''')
    path.write_text(src)

    path = gen/'audio_me.c'
    src = path.read_text()
    src = edit(src, 'static unsigned serial, windowJob;', '''static unsigned serial, windowJob;
extern unsigned assetArm, assetSwitch;''')
    src = edit(src, '        JOB[7] = 1;', '        JOB[7] = assetArm;')
    src = edit(src, '        JOB[0] = gPaceActive && (++windowJob % 11 == 0);',
               '        JOB[0] = gPaceActive ? (assetSwitch ? 1 : ++windowJob % 7 == 0 ? 2 : 0) : 1;')
    src = edit(src, '            if (sampled) {', '            if (sampled == 2) {')
    src = edit(src, '        if (JOB[0] && gPaceActive) {', '        if (JOB[0] == 2 && gPaceActive) {')
    src = edit(src, '        case A_LOADBUFF:\n            return envelope_scratch', '''        case 27:
            return envelope_scratch(a&4095, (f>>1)*32);
        case A_LOADBUFF:
            return envelope_scratch''')
    src = edit(src, '            case A_LOADBUFF:\n            case A_SAVEBUFF:\n                psp_audio_me_invalidate_range_me', '''            case 27:
                psp_audio_me_invalidate_range_me((void*)w1, ((((w0>>17)&127)*16 + ((w0>>12)&31) + 27)/28)*20);
                break;
            case A_LOADBUFF:
            case A_SAVEBUFF:
                psp_audio_me_invalidate_range_me''')
    src = edit(src, 'end, count, failure, groups, voices, active, check;', 'end, count, failure, groups, voices, active, check, entered, hold;')
    src = edit(src, '    if (a || b || rate[0]', '    if (!env->count) env->entered = probe_count();\n    if (a || b || rate[0]')
    src = edit(src, '    env->count = 0;\n    return 0;', '''    unsigned elapsed = probe_count()-env->entered;
    if (elapsed > env->hold) env->hold = elapsed;
    env->count = 0;
    return 0;''')
    src = edit(src, 'storage.groups = storage.voices = storage.active = 0;', 'storage.hold = storage.groups = storage.voices = storage.active = 0;')
    src = edit(src, 'JOB[12] = JOB[14] = 0;', 'JOB[12] = 0; JOB[14] = storage.hold;')
    src = 'static inline unsigned probe_count(void);\n'+src
    path.write_text(src)

    path = gen/'main.c'
    src = edit(path.read_text(), 'int main(int argc, char* argv[]) {', 'unsigned loadUs;\nint main(int argc, char* argv[]) {')
    src = edit(src, '    PspAudioPcm_Init(', '    loadUs = sceKernelGetSystemTimeLow();\n    PspAudioPcm_Init(')
    src = edit(src, '    (void) PspAudioMe_Boot();', '    loadUs = sceKernelGetSystemTimeLow() - loadUs;\n    (void) PspAudioMe_Boot();')
    path.write_text(src)
    path = gen/'renderer_bridge.c'
    src = edit(path.read_text(), '    fprintf(file, "peak=', r'''    extern unsigned loadUs;
    fprintf(file, "pcm_load_us=%u\n",loadUs);
    fprintf(file, "peak=''')
    path.write_text(src)

    path = gen/'audio_synthesis.c'
    src = edit(path.read_text(), 'unsigned assetArm, assetSwitch;', 'unsigned assetArm, assetSwitch;\nextern unsigned gAguLimit;')
    path.write_text(edit(src, '        assetArm = (window/6)%4;', '''        assetArm = gAguLimit >= 1 && gAguLimit <= 4 ? gAguLimit-1 : (window/6)%4;'''))
