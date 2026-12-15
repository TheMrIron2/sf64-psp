"""Add PSPLink fixture and sampled audio diagnostics to the production terrain path."""

from pathlib import Path
import runpy

legacy = runpy.run_path(str(Path(__file__).with_name("hooks.py")))["HOOKS"]
HOOKS = {source: list(legacy[source]) for source in ("src/sys/sys_main.c", "src/psp/renderer_bridge.c")}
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

void Pace_GeOutputStats(unsigned* out) {
    out[0] = sSubmittedBlocks;
    out[1] = sPaceAudioOutputs;
    out[2] = sPaceAudioSampled;
    out[3] = sPaceAudioNonSilent;
    out[4] = sStarvations;
    out[5] = sOutputErrors;
}

static int psp_audio_output_thread(SceSize args, void* argp) {'''),
    ("        sceKernelDcacheWritebackInvalidateRange(block->samples, blockBytes);",
     '''        if (gPaceActive && !(sPaceAudioOutputs & 31)) {
            unsigned i;
            unsigned nonzero = 0;

            for (i = 0; i < blockBytes / sizeof(short); i++) nonzero |= (unsigned short)block->samples[i];
            sPaceAudioSampled++;
            sPaceAudioNonSilent += nonzero != 0;
        }
        sceKernelDcacheWritebackInvalidateRange(block->samples, blockBytes);'''),
    ("        if (sQueuedBlocks == 1) {", '''        if (gPaceActive && outputResult >= 0) sPaceAudioOutputs++;
        if (sQueuedBlocks == 1) {'''),
]
