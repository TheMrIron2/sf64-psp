"""Add PSPLink fixture and sampled audio diagnostics to the production terrain path."""

from pathlib import Path
import runpy

legacy = runpy.run_path(str(Path(__file__).with_name("hooks.py")))["HOOKS"]
HOOKS = {source: list(legacy[source]) for source in ("src/sys/sys_main.c", "src/psp/renderer_bridge.c")}
HOOKS["src/engine/fox_game.c"] = [
    ("        PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_DRAW_GENERATION);",
     "        unsigned paceDraw = gPaceActive ? sceKernelGetSystemTimeLow() : 0;\n"
     "        PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_DRAW_GENERATION);"),
    ("        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_DRAW_GENERATION);",
     "        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_DRAW_GENERATION);\n"
     "        if (paceDraw) PACE_EVENT(PACE_DRAW_GENERATION, sceKernelGetSystemTimeLow() - paceDraw,\n"
     "                                 gGameFrameCount, 0, 0, 0);"),
]
HOOKS["src/psp/audio_me.c"] = [
    ("        sWorkerError = error;", "        sWorkerError = error;\n"
     "        PACE_EVENT(PACE_TITANIA_ME_FAULT, error, sPending, sMeState, sMeResult, sPendingStart);"),
]
dispatch, replacement = HOOKS["src/sys/sys_main.c"][1]
HOOKS["src/sys/sys_main.c"][1] = (dispatch, replacement.replace(
    "                Pace_GeDispatch(gGameFrameCount, renderOnly, signature);",
    "                Pace_GeDispatch(gGameFrameCount, renderOnly, signature);\n"
    "                if (Pace_TitaniaFixture() && !renderOnly)\n"
    "                    PACE_EVENT(PACE_TITANIA_PROGRESS, gGameFrameCount, gPlayer[0].state,\n"
    "                               motion[3], gPlayer[0].shields, gRadioState ? gRadioMsgId : 0);"))
HOOKS["src/overlays/ovl_i5/fox_ground.c"] = [
    ('void Ground_801B58AC(Gfx** dList, f32 arg1) {',
     '''void Ground_801B58AC(Gfx** dList, f32 arg1) {
    unsigned geProducer = gPaceActive ? sceKernelGetSystemTimeLow() : 0;'''),
    ('        PSP_RENDERER_DL_VIEWPORT_AUTO_MARKER((*dList)++);\n    }',
     '''        PSP_RENDERER_DL_VIEWPORT_AUTO_MARKER((*dList)++);
    }
    if (geProducer) PACE_EVENT(PACE_GE_PRODUCER, sceKernelGetSystemTimeLow() - geProducer, 0, 0, 0, 0);'''),
]
HOOKS["src/psp/audio_output.c"] = [
    ("static int psp_audio_output_thread(SceSize args, void* argp) {",
     '''static unsigned sPaceAudioOutputs, sPaceAudioSampled, sPaceAudioNonSilent;
static unsigned sPacePcmPeak, sPacePcmSpan, sPacePcmSignal;

void Pace_GeOutputStats(unsigned* out) {
    out[0] = sSubmittedBlocks;
    out[1] = sPaceAudioOutputs;
    out[2] = sPaceAudioSampled;
    out[3] = sPaceAudioNonSilent;
    out[4] = sStarvations;
    out[5] = sOutputErrors;
}

void Pace_GePcmStats(unsigned* out) {
    out[0] = sPacePcmPeak;
    out[1] = sPacePcmSpan;
    out[2] = sPacePcmSignal;
}

static int psp_audio_output_thread(SceSize args, void* argp) {'''),
    ("        if (sQueuedBlocks == 1) {",
     '''        if (gPaceActive && outputResult >= 0 && !(sPaceAudioOutputs & 31)) {
            unsigned i;
            unsigned span = 0, peak = 0;
            int low[2] = {32767, 32767}, high[2] = {-32768, -32768};

            for (i = 0; i < blockBytes / sizeof(short); i++) {
                int sample = block->samples[i];
                unsigned ch = i & 1;

                if (sample < low[ch]) low[ch] = sample;
                if (sample > high[ch]) high[ch] = sample;
            }
            for (i = 0; i < 2; i++) {
                if ((unsigned)(high[i] - low[i]) > span) span = high[i] - low[i];
                if (high[i] > 0 && (unsigned)high[i] > peak) peak = high[i];
                if (low[i] < 0 && (unsigned)-low[i] > peak) peak = -low[i];
            }
            sPaceAudioSampled++;
            sPaceAudioNonSilent += peak != 0;
            if (peak > sPacePcmPeak) sPacePcmPeak = peak;
            if (span > sPacePcmSpan) sPacePcmSpan = span;
            sPacePcmSignal += span >= 256;
        }
        if (gPaceActive && outputResult >= 0) sPaceAudioOutputs++;
        if (sQueuedBlocks == 1) {'''),
]
