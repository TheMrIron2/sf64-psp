"""Exercise handovers and one synthetic precommit fault in the Bolse fixture."""
from qualify import edit, gen
from pathlib import Path

path = gen / 'renderer_bridge.c'
src = edit(path.read_text(), 'void Pace_Boundary(void) {', '''
static unsigned transitions, phaseStart;
void Pace_Boundary(void) {''')
src = edit(src, '    if (sPaceSaved || sPaceLevel < 0) return;', '''
    if (sPaceSaved || sPaceLevel < 0) return;
    if (gAguArm == 2 && !gPaceActive && gGameState == GSTATE_PLAY &&
        gGameFrameCount > 60 && gGameFrameCount >= phaseStart + 25) {
        unsigned mode = PspAudioMode_GetActive();
        switch (transitions) {
            case 0:
                if (mode != PSP_AUDIO_ASYNC) return;
                PspAudioMode_Request(PSP_AUDIO_SYNC);
                break;
            case 1:
                if (mode != PSP_AUDIO_SYNC) return;
                PspAudioMode_Request(PSP_AUDIO_OFF);
                break;
            case 2:
                if (mode != PSP_AUDIO_OFF) return;
                scePowerSetClockFrequency(222, 222, 111);
                break;
            case 3:
                if (mode != PSP_AUDIO_OFF || scePowerGetCpuClockFrequencyInt() != 222) {
                    scePowerSetClockFrequency(333, 333, 166);
                    transitions = 99;
                    PspAudioMode_Request(PSP_AUDIO_ASYNC);
                    return;
                }
                scePowerSetClockFrequency(333, 333, 166);
                PspAudioMode_Request(PSP_AUDIO_ASYNC);
                break;
            case 4:
                if (mode != PSP_AUDIO_ASYNC || scePowerGetCpuClockFrequencyInt() != 333) return;
                break;
            default:
                break;
        }
        if (transitions < 5) ++transitions;
        phaseStart = gGameFrameCount;
    }''')
src = edit(src, 'static unsigned transitions, phaseStart;', '')
src = edit(src, 'static void Pace_Save(void) {', 'static unsigned transitions, phaseStart;\nstatic void Pace_Save(void) {')
src = edit(src, '    fprintf(file, "quality=', '    fprintf(file, "transitions=%u\\n", transitions);\n    fprintf(file, "quality=')
path.write_text(src)
path = gen / 'audio_me.c'
src = edit(path.read_text(), '        JOB[0] = JOB[7] == 2;', '''
        if (gAguArm == 2 && windowJob >= 100) JOB[7] = 1;
        JOB[15] = windowJob >= 250 && gPaceActive;
        JOB[0] = JOB[7] == 2;''')
path.write_text(src)
path = gen / 'audio_mixer.c'
header = Path('experiments/vme-agu/live.h').read_text()
header = edit(header, 'entered, hold;', 'entered, hold, inject;')
header = edit(header, '    program(NULL);', '''    program(NULL);
    if (live->inject && !live->shadow && live->count >= 4) return 12;''')
header = edit(header, '    if (live->failure && !live->shadow) replay(live);', '''
    if (live->failure && !live->shadow) {
        replay(live);
        if (live->failure == 12) {
            for (int l = 0; l < 4; ++l)
                for (int k = 0; k < Length; ++k)
                    if (live->output[l][k+32] != (BUF_S16(0x990+l*384))[k]) live->failure = 13;
        }
    }''')
header = header.replace('#include "', '#include "experiments/vme-agu/')
src = edit(path.read_text(), '#include "experiments/vme-agu/live.h"', header)
src = edit(src, '    live->shadow = job[7] == 2;', '''    live->shadow = job[7] == 2;
    live->inject = job[15];''')
path.write_text(src)
