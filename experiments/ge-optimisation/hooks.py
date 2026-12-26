"""Add terrain publication and measurement to the isolated campaign."""

EXP = "experiments/ge-optimisation"

HOOKS = {
    "src/overlays/ovl_i5/fox_ground.c": [
        ("void Ground_801B5FE0(s32 arg0, s32 arg1, s32 arg2) {",
         f'#include "{EXP}/producer.inc.c"\n\nvoid Ground_801B5FE0(s32 arg0, s32 arg1, s32 arg2) {{'),
        ("            sp90 = (sp90 + 1) % 27;",
         "            GeTerrain_Dirty(sp90);\n            sp90 = (sp90 + 1) % 27;"),
        ("    for (i = 0; i < 26; i++) {", """    if (gGeTerrainCapture) {
        GeTerrainPool* pool = gGeTerrainMode && !sGroundWidescreen ? GeTerrain_Publish(row) : NULL;

        (*dlist)->words.w0 = GE_TERRAIN_BEGIN;
        (*dlist)++->words.w1 = (uintptr_t)pool;
    }

    for (i = 0; i < 26; i++) {"""),
        ("    PspFrameInterpolation_SetMatrixIdentity(NULL);",
         """    if (gGeTerrainCapture) {
        (*dlist)->words.w0 = GE_TERRAIN_END;
        (*dlist)++->words.w1 = 0;
    }
    PspFrameInterpolation_SetMatrixIdentity(NULL);"""),
        ("void Ground_801B58AC(Gfx** dList, f32 arg1) {",
         """void Ground_801B58AC(Gfx** dList, f32 arg1) {
#ifndef WORLD_GE_PREVIEW
    unsigned geProducer = gPaceActive ? sceKernelGetSystemTimeLow() : 0;
#endif"""),
        ("        PSP_RENDERER_DL_VIEWPORT_AUTO_MARKER((*dList)++);\n    }",
         """        PSP_RENDERER_DL_VIEWPORT_AUTO_MARKER((*dList)++);
    }
#ifndef WORLD_GE_PREVIEW
    if (geProducer) PACE_EVENT(PACE_GE_PRODUCER, sceKernelGetSystemTimeLow() - geProducer, 0, 0, 0, 0);
#endif"""),
        ('#include "prevent_bss_reordering.h"', f'#include "prevent_bss_reordering.h"\n#include "{EXP}/trial.h"'),
    ],
    "src/psp/gfx/gfx_psp_dl.c": [
        ("static void psp_gfx_dl_load_vertices(PspGfxDlContext* ctx, const Vtx* src, u32 count, s32 v0) {",
         """#ifndef WORLD_GE_PREVIEW
static unsigned sGeTerrainLoadCount;
static int sGeTerrainCountLoads;
#endif

static void psp_gfx_dl_load_vertices(PspGfxDlContext* ctx, const Vtx* src, u32 count, s32 v0) {
#ifndef WORLD_GE_PREVIEW
    if (sGeTerrainCountLoads) sGeTerrainLoadCount += count;
#endif"""),
        ("#endif\n#if PSP_GFX_BACKEND_GU && !PROFILE_HW_COUNTERS\n        if (!depth",
         """        if (cmd->words.w0 == GE_TERRAIN_BEGIN) {
            GeTerrain_Measure(ctx, 1);
            if (cmd->words.w1) {
                if (GeTerrain_Render(ctx, pc, (const GeTerrainPool*)cmd->words.w1, depth)) {
                    pc += GE_TERRAIN_DRAW_ROWS * 3;
                } else {
                    GE_TERRAIN_COUNT(rejected, 1);
                }
            }
            continue;
        }
        if (cmd->words.w0 == GE_TERRAIN_END) {
            GeTerrain_Measure(ctx, 0);
            continue;
        }
#endif
#if PSP_GFX_BACKEND_GU && !PROFILE_HW_COUNTERS
        if (!depth"""),
    ],
    "src/psp/gfx/gfx_psp_backend_gu.c": [
        ("void PspGfxBackendGu_DrawMesh(", f'#include "{EXP}/backend.inc.c"\n\nvoid PspGfxBackendGu_DrawMesh('),
    ],
    "src/sys/sys_main.c": [
        ("    PspInput_FilterGameInput(sNextController);",
         """    PspInput_FilterGameInput(sNextController);
    if (Pace_GeSteering() && gGameFrameCount >= 800 && gPlayer && gPlayer[0].state == PLAYERSTATE_ACTIVE) {
        sNextController[gMainController].stick_x = (gGameFrameCount / 44) & 1 ? 68 : -68;
        sNextController[gMainController].stick_y = (gGameFrameCount / 80) & 1 ? 45 : -45;
    }"""),
        ("            if (Graphics_SubmitTask(task) == 0) {", """            if (gPaceActive && gPlayer && gGameState == GSTATE_PLAY) {
                u32 motion[5];
                u32 signature = 2166136261u;

                __builtin_memcpy(motion, &gPlayer[0].pos, 3 * sizeof(u32));
                __builtin_memcpy(motion + 3, &gPathProgress, sizeof(u32));
                motion[4] = ((u32)gPlayer[0].state << 16) | (u16)gPlayer[0].shields;
                for (unsigned i = 0; i < 5; i++) signature = (signature ^ motion[i]) * 16777619u;
                Pace_GeDispatch(gGameFrameCount, renderOnly, signature);
            }
            if (Graphics_SubmitTask(task) == 0) {"""),
    ],
    "src/psp/renderer_bridge.c": [
        ("        presented = PspGfxDevice_Present();",
         "        if (!(Pace_ActorOptions() & PACE_TIMING_ONLY)) Pace_GeImage();\n        presented = PspGfxDevice_Present();"),
    ],
}
