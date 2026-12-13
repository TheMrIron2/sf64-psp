"""Generate an isolated bounded ME interpreter beside the production scalar one."""
import os
from pathlib import Path

gen = Path("build/experiments/native-bolse/manual-gen")


def edit(src, old, new):
    assert src.count(old) == 1, old
    return src.replace(old, new)


path = gen/"audio_mixer.c"
src = path.read_text()
start = src.index("#if PSP_AUDIO_PROFILE\nstatic s32 psp_audio_mixer_execute")
end = src.index("s32 PspAudioMixer_ExecuteCommandList(")
body = src[src.index("    s32 i;", start):end]
body = edit(body, "            case A_ENVMIXER:", """            case A_ENVMIXER:
                if (live_voice(live, commands, i, segmentEnd)) break;""")
body = edit(body, "#else\n    return 0;\n#endif\n}", """#else
    job[8] = live->failure;
    job[9] = live->groups;
    job[10] = live->voices;
    job[12] = live->longest;
    job[13] = live->active;
    job[14] = live->hold;
    return 0;
#endif
}""")
path.write_text(src + '''
#include "experiments/vme-agu/live.h"
s32 live_execute(const Acmd* commands, s32 commandCount, void* scratch, volatile unsigned* job) {
    PspAudioEnvelope* env = NULL;
    Live* live = scratch;
    live->failure = live->count = live->groups = live->voices = live->active = live->longest = live->hold = 0;
    live->shadow = job[7] == 2;
    contexts(live->ctx, Length);
''' + body)

path = gen/"renderer_bridge.c"
src = edit(path.read_text(), "unsigned gAudioControl;", "unsigned gAudioControl, gAguLimit, gAguArm;")
src = edit(src, "    sPaceMode = mode;", """    sPaceMode = mode;
    FILE* trial = fopen("host0:/agu-trial.txt", "r");
    if (trial) {
        unsigned limit, arm;
        if (fscanf(trial, "%u %u", &limit, &arm) == 2 && limit <= 640 && arm <= 2) {
            gAguLimit = limit;
            gAguArm = arm;
        }
        fclose(trial);
    }""")
path.write_text(src)
path = gen/"fox_game.c"
src = edit(path.read_text(), "    if (fixtureLevel >= 0) {", """    if (fixtureLevel >= 0) {
        Audio_SetVolume(AUDIO_TYPE_MUSIC, 99);
        Audio_SetVolume(AUDIO_TYPE_VOICE, 99);
        Audio_SetVolume(AUDIO_TYPE_SFX, 99);""")
path.write_text(src)
if not os.environ.get("AGU_MUSIC_ONLY"):
    src = edit(src, "    Game_SetGameState();", """    Game_SetGameState();
    if (gSysFrameCount == 240 && gGameState == GSTATE_PLAY) {
        SEQCMD_SET_SEQPLAYER_VOLUME(SEQ_PLAYER_SFX, 0, 127);
        SEQCMD_SET_SEQPLAYER_VOLUME(SEQ_PLAYER_VOICE, 0, 127);
    }""")
    path.write_text(src)
    path = gen/"audio_synthesis.c"
    src = edit(path.read_text(), "Acmd* AudioSynth_Update(Acmd* aList,", """
#include "experiments/frame-pacing/trace.h"
static unsigned noteCount[4];

Acmd* AudioSynth_Update(Acmd* aList,""")
    src = edit(src, "    *cmdCount = aCmdPtr - aList;", """    *cmdCount = aCmdPtr - aList;
    PACE_EVENT(41, noteCount[0], noteCount[1], noteCount[2], noteCount[3],
               ((unsigned)(gSeqPlayers[2].appliedFadeVolume * 1024) << 16) |
               (unsigned)(gSeqPlayers[3].appliedFadeVolume * 1024));
    for (i = 0; i < 4; ++i) noteCount[i] = 0;""")
    src = edit(src, "    note = &gNotes[noteIndex];", """    note = &gNotes[noteIndex];
    SequenceLayer* layer = note->playbackState.parentLayer;
    if (layer && layer != NO_LAYER && layer->channel) {
        int p;
        for (p = 0; p < 4; ++p) {
            if (layer->channel->seqPlayer == &gSeqPlayers[p]) {
                noteCount[p] += 65536 + (sampleState->resampleRate &&
                                        (sampleState->panVolLeft || sampleState->panVolRight));
            }
        }
    }""")
    path.write_text(src)
path = gen/"audio_me.c"
src = edit(path.read_text(), "static unsigned serial;", """
static unsigned serial, windowJob;
extern unsigned gAguLimit, gAguArm;
extern s32 live_execute(const Acmd*, s32, void*, volatile unsigned*);""")
src = edit(src, "void meLibOnProcess(void) {", """void meLibOnProcess(void) {
    u32 scratch[4096] __attribute__((aligned(64)));
    unsigned enabled = 0, failed = 0;""")
a = src.index("            if (sampled) {")
b = src.index("            finish = probe_count();", a)
src = src[:a] + """            JOB[9] = JOB[10] = JOB[12] = JOB[13] = JOB[14] = 0;
            if (JOB[7] && !enabled && !failed) {
                if (meCoreGetTableIdFromWitnessWord() != ME_CORE_T2_IMG_TABLE) {
                    failed = 11;
                } else {
                    meLibExceptionHandlerInit(0);
                    vmeLibEnable();
                    vmeLibConfigTransfer(0);
                    enabled = 1;
                }
            }
            if (JOB[7] && !failed) {
                sMeResult = live_execute(commands, commandCount, scratch, JOB);
                failed = JOB[8];
            } else {
                JOB[8] = failed;
                sMeResult = PspAudioMixer_ExecuteCommandListMe(commands, commandCount, NULL);
            }
""" + src[b:]
src = edit(src, "        JOB[0] = ++serial % 17 == 0;", """        ++serial;
        JOB[7] = 0;
        if (gPaceActive && ++windowJob <= gAguLimit) {
            if (windowJob <= 3 || !(windowJob % 17) || gAguArm == 2) JOB[7] = 2;
            else JOB[7] = gAguArm ? 1 : windowJob & 1;
        }
        JOB[0] = JOB[7] == 2;""")
a = src.index("        if (JOB[0] && gPaceActive) {")
b = src.index("        sLastError = (s32) sMeResult;", a)
src = src[:a] + """        PACE_EVENT(39, JOB[7], JOB[8], JOB[9], JOB[10], JOB[12]);
        PACE_EVENT(40, JOB[13], serial, JOB[14], 0, 0);
""" + src[b:]
path.write_text(src)
