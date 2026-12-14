"""Add sampled ABI lists and incoming resampler phases to the generated fixture."""
from pathlib import Path

gen = Path("build/experiments/native-bolse/manual-gen")


def edit(name, old, new):
    path = gen / (name + ".c")
    text = path.read_text()
    assert text.count(old) == 1, (name, old)
    path.write_text(text.replace(old, new))


edit("renderer_bridge", "#define PACE_CAPACITY 24576", "#define PACE_CAPACITY 40960")
edit("audio_me", "static unsigned serial;", """
static unsigned serial;
volatile unsigned aguPhases[1024] __attribute__((aligned(64), section(".uncached")));
""")
edit("audio_mixer", "unsigned voices = 0;", """
    unsigned voices = 0;
    extern volatile unsigned aguPhases[1024];
    volatile unsigned* phases = (volatile unsigned*)(0x40000000 | (unsigned)aguPhases);""")
edit("audio_mixer", "            u32 units = psp_audio_profile_command_work(w0, w1);", """
            if (opcode == A_RESAMPLE && i < 1024) {
                unsigned phase = (w0 & (A_INIT << 16)) ? 0 : (u16)((s16*)w1)[4];
                phases[i] = (rspa.nbytes << 16) | phase;
            }
            u32 units = psp_audio_profile_command_work(w0, w1);""")
edit("audio_me", "        if (JOB[0] && gPaceActive) {", """
        if (JOB[0] && gPaceActive) {
            const Acmd* list = (const Acmd*)sMeCommands;
            volatile unsigned* phases = (volatile unsigned*)(0x40000000 | (unsigned)aguPhases);
            for (s32 k = 0; k < sPendingCommandCount; k += 2) {
                u32 pair[4] = {0};
                for (s32 j = k; j <= k+1 && j < sPendingCommandCount; ++j) {
                    u32 cmd = list[j].words.w0;
                    pair[(j-k)*2] = cmd;
                    pair[(j-k)*2+1] = (cmd >> 24) == A_RESAMPLE && j < 1024
                        ? phases[j] : list[j].words.w1;
                }
                PACE_EVENT(39, serial, pair[0], pair[1], pair[2], pair[3]);
            }""")
