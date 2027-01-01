"""Generate a unified diagnostic with same-image controls."""

from pathlib import Path
import subprocess
import sys

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)


def edit(name, *pairs):
    path = out / (name + ".c")
    data = path.read_text()
    for old, new in pairs:
        if data.count(old) != 1:
            raise ValueError(f"{name} expected one hook for {old!r}")
        data = data.replace(old, new)
    path.write_text(data)


edit("audio_me",
     ("    meLibExceptionHandlerInit(0);\n    vmeLibEnable();\n    vmeLibConfigTransfer(0);\n    envelope_contexts(storage->ctx, Length);",
      r'''    meLibExceptionHandlerInit(0);
    vmeLibEnable();
    vmeLibConfigTransfer(0);
    __asm__ volatile("mtc0 $zero, $9\nmtc0 %0, $11\nsync\nnop\nnop\nnop" :: "r"(~0u) : "memory");
    envelope_contexts(storage->ctx, Length);'''),
     ("    sMeState = PSP_AUDIO_ME_BOOTING;", """    LINK.publish = LINK.done = LINK.cancel = 0;
    sMeState = PSP_AUDIO_ME_BOOTING;"""),
     ("__attribute__((noinline, aligned(4))) void meLibOnProcess(void) {",
      '''#include "experiments/parallel/worker.inc.c"
__attribute__((noinline, aligned(4))) void meLibOnProcess(void) {
    unsigned consumed = 0;'''),
     ("            const Acmd* commands = (const Acmd*) (uintptr_t) sMeCommands;",
      '''            LINK.audioStart = media_ticks();
            const Acmd* commands = (const Acmd*) (uintptr_t) sMeCommands;'''),
     ("            meLibSync();\n            sMeState = PSP_AUDIO_ME_IDLE;",
      '''            LINK.vme = envelope != NULL;
            LINK.audioEnd = media_ticks();
            meLibSync();
            sMeState = PSP_AUDIO_ME_IDLE;'''),
     ("            // Back off idle ME polls",
      '''            unsigned seq = LINK.publish;
            if (consumed != seq) {
                media_batch(seq);
                consumed = seq;
                continue;
            }
            // Back off idle ME polls'''),
     ("PACE_ME_WAIT_END, reason, sLastError, 0, 0, 0",
      "PACE_ME_WAIT_END, reason, sLastError, LINK.audioStart, LINK.audioEnd, LINK.vme"))

if sys.argv[2:] in (["--water"], ["--macbeth"], ["--guard"], ["--intro"]):
    include = '#include "experiments/parallel/worker.inc.c"'
    edit("audio_me", (include, '#define PARALLEL_WATER\n' + include))
    (out / "fox_bg.c").write_text(Path("src/engine/fox_bg.c").read_text())
    edit("fox_bg",
         ("    return pool;\n}\n#endif\n\nstatic Gfx sZonessWaterRebatch",
          '''    return pool;
}
#include "experiments/parallel/water.inc.c"
#endif

static Gfx sZonessWaterRebatch'''),
         ("Background_PublishDynaFloor(waterVtx", "water_dispatch(waterVtx"))
    if "--guard" in sys.argv:
        edit("gfx_psp_retained_mesh.inc",
             ("    sideClipOk = !psp_gfx_dl_has_subviewport(ctx)", """    PspGfxViewportPolicy clipViewport = viewport;
    if (viewport == PSP_GFX_VIEWPORT_CENTERED_UI && ctx->projection[3][3] == 0.0f &&
        gPaceActive && (Pace_ActorOptions() & (1u << 20)) && PspGfxBackendGu_MeshViewportSupported(viewport)) {
        clipViewport = PSP_GFX_VIEWPORT_FULL;
    }
    sideClipOk = !psp_gfx_dl_has_subviewport(ctx)"""),
             ("PspGfxBackendGu_MeshSideClipSupported(viewport);",
              "PspGfxBackendGu_MeshSideClipSupported(clipViewport);"))
    if "--intro" in sys.argv:
        trace = Path("experiments/frame-pacing/trace.inc.c").read_text()
        edit("renderer_bridge",
             ('#include "experiments/frame-pacing/trace.inc.c"', trace),
             ("    if (sPaceSaved || sPaceLevel < 0) return;", """    static int initialized;
    if (sPaceSaved || sPaceLevel < 0) return;
    if (gGameState == GSTATE_PLAY && gCurrentLevel == sPaceLevel && !gGameFrameCount) initialized = 1;
    if (!initialized) return;"""))
    if "--macbeth" in sys.argv or "--intro" in sys.argv:
        edit("fox_bg",
             ("    for (side = -1; side <= 1; side += 2) {",
              """    if (gPaceActive && gCurrentLevel == LEVEL_MACBETH && (Pace_ActorOptions() & (1u << 21))) return;
    for (side = -1; side <= 1; side += 2) {"""))
    edit("gfx_psp_dl",
         ("                sActiveDynaFloor = (const PspDynaFloorPool*) cmd->words.w1;",
          """                extern const PspDynaFloorPool* Parallel_WaterBind(const PspDynaFloorPool*);
                sActiveDynaFloor = Parallel_WaterBind((const PspDynaFloorPool*) cmd->words.w1);"""))
    edit("gfx_psp_gu_device",
         ("    PACE_EVENT(PACE_GE_WAIT_END,", """    extern void Parallel_GeDone(void);
    if (syncResult == 0) Parallel_GeDone();
    PACE_EVENT(PACE_GE_WAIT_END,"""))
elif sys.argv[2:] in ([], ["--probe"], ["--period"]):
    edit("frame_interpolation",
         ("static u32 sPacePresentationVi;", '''#include "experiments/parallel/producer.inc.c"
static u32 sPacePresentationVi;'''),
         ("    psp_frame_interpolation_match_matrices(current, previous);",
          "    dispatch_map(current, previous, pool, (f32) offset / (f32) span);"),
         ("        (current->flags[index] != (u8) flags) || (sPreviousMatrix[index] < 0)) {",
          '''        (current->flags[index] != (u8) flags)) {
        return false;
    }
    if (pendingMap) consume_map();
    int old = useBatch ? parallelJob.output.old[index] : sPreviousMatrix[index];
    if (old < 0) {'''),
         ("    currentValue = (const Matrix*) currentMatrix;",
          '''    if (useBatch && !current->wrapAxis[index] && !compareBatch) {
        __builtin_memcpy(result, parallelJob.output.matrices + index, sizeof(Matrix));
        observed++;
        presentation->matricesInterpolated++;
        return true;
    }
    currentValue = (const Matrix*) currentMatrix;'''),
         ("mtx[sPreviousMatrix[index]]", "mtx[old]"),
         ("    presentation->matricesInterpolated++;\n    return true;",
          '''    if (useBatch && !current->wrapAxis[index]) {
        observed++;
        for (u32 j = 0; j < 16; ++j) {
            float x = result->m[j / 4][j % 4];
            float y = parallelJob.output.matrices[index].m[j];
            float tolerance = 0.00001f * (1.0f + __builtin_fabsf(x));
            if (!(__builtin_fabsf(x - y) <= tolerance)) differences++;
        }
    }
    presentation->matricesInterpolated++;
    return true;'''),
         ("    PspProfiler_RecordInterpolation(presentation->requested,", """    finish_map();
    PspProfiler_RecordInterpolation(presentation->requested,"""))

else:
    raise ValueError("use BUILD_DIR [--water|--macbeth|--guard|--intro|--probe|--period]")

edit("gfx_psp_gu_device",
     ("            sceGeListUpdateStallAddr(ge_list_executed[0], gu_list->current);",
      '''            if (gPaceActive && (Pace_ActorOptions() & (1u << 18))) {
                int state = sceGeListSync(ge_list_executed[0], 1);
                PACE_EVENT(PACE_SPIKE, 120, state, (uintptr_t)gu_list->current, 0, 0);
            }
            sceGeListUpdateStallAddr(ge_list_executed[0], gu_list->current);'''))

if "--probe" in sys.argv:
    edit("gfx_psp_gu_device",
         ("int PspGfxGuDevice_BeginFrame(void) {",
          '''#include "experiments/parallel/probe.inc.c"
int PspGfxGuDevice_BeginFrame(void) {'''),
         ("    sFrameActive = 1;", "    sFrameActive = 1;\n    probe_begin();"),
         ("    PACE_EVENT(PACE_GE_WAIT_END,", "    probe_end();\n    PACE_EVENT(PACE_GE_WAIT_END,"))
    edit("audio_me",
         ("    unsigned consumed = 0;", "    unsigned consumed = 0, delay = 64;"),
         ("            LINK.audioStart = media_ticks();", """            LINK.audioStart = media_ticks();
            delay = LINK.mode ? 1024 : 64;"""),
         ("            u32 n = 64;", "            u32 n = delay;"),
         ("    sMeCommands = (u32) (uintptr_t) commands;", """    LINK.mode = Pace_ActorOptions() & (1u << 19);
    sMeCommands = (u32) (uintptr_t) commands;"""))

if "--period" in sys.argv:
    include = '#include "experiments/parallel/worker.inc.c"'
    edit("audio_me", (include, '#define PARALLEL_AUDIO_PERIOD\n' + include))
    edit("audio_output",
         ("static volatile unsigned int sQueuedBytes;",
          "volatile unsigned parallelFrames;\nstatic volatile unsigned int sQueuedBytes;"),
         ("    sReservedFrames = frames;",
          "    sReservedFrames = frames;\n    parallelFrames = frames;"))
