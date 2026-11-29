"""Generate the isolated game hooks from the checked out production sources."""
from pathlib import Path

import os

manual = os.environ.get('NATIVE_BOLSE_MANUAL') == '1'
capture = os.environ.get('NATIVE_CORNERIA_CAPTURE') == '1'
profile = capture and os.environ.get('NATIVE_CORNERIA_PROFILE') == '1'
profile_define = '#define NATIVE_CORNERIA_PROFILE\n' if profile else ''
out = Path('build/experiments/native-bolse/manual-gen' if manual else 'build/experiments/native-bolse/gen')
out.mkdir(parents=True, exist_ok=True)
exp = 'experiments/native-bolse'
def edit(source, changes):
    data = Path(source).read_text()
    for old, new in changes:
        expected = 6 if source == 'src/engine/fox_bg.c' and 'gSPDisplayList(gMasterDisp++, aCoGroundOnRailsDL)' in old else 1
        if data.count(old) != expected:
            raise ValueError((source, old))
        data = data.replace(old, new)
    p = out / Path(source).name
    if not p.exists() or p.read_text() != data:
        p.write_text(data)

if not manual or capture:
    edit('src/mods/levelselect.c', [('static PlanetId sPlanetArray', f'#include "{exp}/seed.inc.c"\nstatic PlanetId sPlanetArray'),
        ('    nextPlanetId = (sPlanetArray', """    if (!sFixtureStarted && sMapState == MAP_IDLE) {
        Bench_Start();
        return;
    }
        nextPlanetId = (sPlanetArray""")])
    edit('src/overlays/ovl_menu/fox_map.c', [('void Map_Update(void) {', 'void Map_Update(void) {\n    if (sMapState == MAP_PROLOGUE) gControllerPress[gMainController].button |= START_BUTTON;'), ('#include "../../mods/levelselect.c"',
          f'#include "{out}/levelselect.c"')])
elif manual:
    edit('src/overlays/ovl_menu/fox_map.c', [])
if manual:
    edit('src/engine/fox_game.c', [
        ('#include "global.h"', '#define MODS_BOOT_STATE 4\n#include "global.h"')
    ] if capture else [])
edit('src/engine/fox_display.c', [('void Display_Update(void) {',
    f'#include "{exp}/world.h"\n#include "{exp}/world.inc.c"\nvoid Display_Update(void) {{\n    Gfx* worldStart = NULL;\n    u32 worldTime = 0;'
    + ('\n    Gfx* corneriaStart = NULL;' if manual else '')),
    ('    Background_DrawSun();','    Background_DrawSun();\n    if (World_Enabled()) { worldStart = gMasterDisp; worldTime = sceKernelGetSystemTimeLow(); }'
    + ('''
    if (World_RegionEnabled()) {
        gMasterDisp->words.w0 = WORLD_REGION_COMMAND;
        (gMasterDisp++)->words.w1 = LEVEL_CORNERIA;
        corneriaStart = gMasterDisp++;
        gSPNoOp(corneriaStart);
    }''' if manual else '')),
    ('    BonusText_DrawAll();','    if (worldStart) World_Build(worldStart, &gMasterDisp, worldTime);'
    + ('''
    if (corneriaStart) {
        World_BuildCorneria(corneriaStart, gMasterDisp);
        gMasterDisp->words.w0 = WORLD_REGION_COMMAND;
        (gMasterDisp++)->words.w1 = WORLD_REGION_END;
    }''' if manual else '') + '\n    BonusText_DrawAll();')]
    + ([(f'    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_{name});',
         f'    WORLD_SOURCE(WORLD_SOURCE_{source});\n    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_{name});')
        for name, source in [('PLAYER', 'PLAYER'), ('PLAYER_REFLECTION', 'REFLECTED'), ('SHOTS', 'OTHER')]]
       if manual else []))
if manual:
    edit('src/engine/fox_bg.c', [
        ('void Background_DrawGround(void) {',
         f'#include "{exp}/world.h"\nvoid Background_DrawGround(void) {{'),
        ('                gSPDisplayList(gMasterDisp++, aCoGroundOnRailsDL);',
         '''                if (gGroundSurface != SURFACE_WATER && World_RegionEnabled() &&
                    (gCorneriaTrial == WORLD_CORNERIA_TRIAL || gCorneriaTrial == WORLD_CORNERIA_LOG)) {
                    gMasterDisp->words.w0 = WORLD_GROUND_COMMAND;
                    (gMasterDisp++)->words.w1 = 0;
                }
                gSPDisplayList(gMasterDisp++, aCoGroundOnRailsDL);''')])
    edit('src/engine/fox_edisplay.c', [
        ('void Object_DrawAll(s32 cullDirection) {',
         f'#include "{exp}/world.h"\nvoid Object_DrawAll(s32 cullDirection) {{\n'
         '    WORLD_SOURCE(cullDirection < 0 ? WORLD_SOURCE_REFLECTED : WORLD_SOURCE_SCENERY);'),
        ('    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_BOSS);',
         '    WORLD_SOURCE(WORLD_SOURCE_OTHER);\n    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_BOSS);'),
        ('    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_ITEM);',
         '    WORLD_SOURCE(WORLD_SOURCE_OTHER);\n    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_ITEM);'),
        ('    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_ACTOR);',
         '    WORLD_SOURCE(cullDirection < 0 ? WORLD_SOURCE_REFLECTED : WORLD_SOURCE_ACTOR);\n'
         '    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_ACTOR);')])
    edit('src/psp/renderer_bridge.c', [
        ('#include <stdio.h>', '#include <stdio.h>\n' +
         ('#define NATIVE_CORNERIA_CAPTURE\n' if capture else '') + profile_define + f'#include "{exp}/manual.inc.c"'),
        ('    sRendererInitAttempted = 1;', '    sRendererInitAttempted = 1;\n    World_ResetLogs();'),
        ('        PspGfxDevice_BeginFrame();', '        World_BeginPresentation();\n'
         '#ifdef NATIVE_CORNERIA_CAPTURE\n        u32 captureStart = sceKernelGetSystemTimeLow();\n#endif\n'
         '        PspGfxDevice_BeginFrame();'),
        ('        PspGfxDevice_Submit();',
         '#ifdef NATIVE_CORNERIA_CAPTURE\n        u32 captureFrontend = sceKernelGetSystemTimeLow() - captureStart;\n#endif\n'
         '        PspGfxDevice_Submit();'),
        ('        presented = PspGfxDevice_Present();',
         '#ifdef NATIVE_CORNERIA_CAPTURE\n        Corneria_CaptureImage();\n#endif\n'
         '        presented = PspGfxDevice_Present();\n'
         '#ifdef NATIVE_CORNERIA_CAPTURE\n        if (presented) Corneria_CaptureRow(captureFrontend);\n#endif\n'
         '        World_FlushFallbacks();'),
        ('    PspOverlay_End();\n    return 1;',
         '    if (perf && gWorldStats.region) World_DrawCorneriaOverlay();\n    PspOverlay_End();\n    return 1;'),
        ('        PspOverlay_Rect(0, 0, width * 6, 8, 0xFF000000);',
         '        if (width > 0 && (unsigned)width < sizeof(text))\n'
         '            width += World_Overlay(text + width, sizeof(text) - width);\n'
         '        PspOverlay_Rect(0, 0, width * 6, 8, 0xFF000000);')])
else:
    edit('src/psp/renderer_bridge.c', [('#include <stdio.h>', f'#include <stdio.h>\n#include "{exp}/bench.inc.c"'),
        ('        PspGfxDevice_BeginFrame();','        Bench_Isolate(task,taskIndex);\n        u32 start = sceKernelGetSystemTimeLow();\n        World_ResetStats();\n        PspGfxDevice_BeginFrame();'),
        ('        PspGfxDevice_Submit();','        u32 front = sceKernelGetSystemTimeLow();\n        PspGfxDevice_Submit();\n        u32 sync = sceKernelGetSystemTimeLow();'),
        ('        presented = PspGfxDevice_Present();','        Bench_Image();\n        presented = PspGfxDevice_Present();\n        if (presented) Bench_Record(task, front-start, sync-front);')])
edit('src/psp/gfx/gfx_psp_dl.c', [('static int psp_gfx_dl_run_internal(PspGfxDlContext* ctx, const Gfx* dl, u32 depth) {',
    profile_define + f'#include "{exp}/render.inc.c"\n'
    + (f'#include "{exp}/compat-profile.inc.c"\n' if profile else '')
    + (f'#include "{exp}/schedule-render.inc.c"\n#include "{exp}/ground-render.inc.c"\n' if manual else '')
    + 'static int psp_gfx_dl_run_internal(PspGfxDlContext* ctx, const Gfx* dl, u32 depth) {'),
    *([('        if (World_TryRegionMarker(ctx, cmd)) continue;',
         '        if (World_TryRegionMarker(ctx, cmd)) continue;\n'
         '        if (cmd->words.w0 == WORLD_SOURCE_COMMAND) continue;\n'
         '        if (cmd->words.w0 == WORLD_INFO_COMMAND) {\n'
         '            World_ScheduleInfo(cmd);\n'
         '            continue;\n'
         '        }\n'
         '        if (cmd->words.w0 == WORLD_RUN_COMMAND) {\n'
         '            pc = World_RenderRun(ctx, cmd, depth);\n'
         '            continue;\n'
         '        }\n'
         '        if (cmd->words.w0 == WORLD_GROUND_COMMAND) {\n'
         '            const Gfx* ground = World_RenderGround(ctx, pc);\n'
         '            gWorldStats.groundFallback += ground == pc;\n'
         '            pc = ground;\n'
         '            continue;\n'
         '        }')] if manual else []),
    *([('            ctx->stats.nestedDlFollowed++;',
        '            WorldProfileCall call = World_ProfileBegin(ctx, depth);\n'
        '            unsigned profileCommands = ctx->stats.commandCount;\n'
        '            ctx->stats.nestedDlFollowed++;'),
       ('            if (noPush) {\n                return 1;',
        '            World_ProfileEnd(&call, child, depth, ctx->stats.commandCount - profileCommands);\n'
        '            if (noPush) {\n                return 1;')] if profile else []),
    ('        // Consume adjacent triangles', '''        if (cmd->words.w0 == WORLD_COMMAND) {
            psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
            World_Render(ctx, cmd->words.w1);
            continue;
        }
        // Consume adjacent triangles''')])
edit('src/psp/gfx/gfx_psp_backend_gu.c', [('void PspGfxBackendGu_EndFrame(void) {','''void World_GuEnter(void) {
    psp_gfx_gu_select_viewport(PSP_GFX_VIEWPORT_FULL);
}
void World_GuLeave(void) {
    psp_gfx_gu_state_invalidate();
}
''' + ('''static void psp_gfx_gu_set_mesh_lighting(const PspGfxGuMeshLighting* lighting);
void World_GuLights(const PspGfxGuMeshLighting* lighting) {
    psp_gfx_gu_set_mesh_lighting(lighting);
    sceGuColorMaterial(0);
}
''' if manual else '') + '''
void PspGfxBackendGu_EndFrame(void) {''')])
if not manual:
    edit('src/psp/gfx/gfx_psp_gu_device.c', [
        ('static u32 sDrawsUntilPublication', '''#include <pspkernel.h>
    int gBenchSerial;
    unsigned gBenchDraws, gBenchVertices, gBenchTriangles, gBenchTexBinds, gBenchFinish, gBenchWait, gBenchPublications;
    void __real_sceGuTexImage(int, int, int, int, const void*);
    void __wrap_sceGuTexImage(int level, int w, int h, int stride, const void* data) {
        gBenchTexBinds++;
        __real_sceGuTexImage(level,w,h,stride,data);
    }
    static u32 sDrawsUntilPublication'''),
        ('if (sceGuStart(GU_DIRECT, sGuList) < 0) {\n        psp_gfx_gu_device_log_failure("[gu] frame','if (sceGuStart(gBenchSerial ? GU_SEND : GU_DIRECT, sGuList) < 0) {\n        psp_gfx_gu_device_log_failure("[gu] frame'),
        ('    if (vtype) {', '''    gBenchDraws++;
        gBenchVertices += count;
        if (prim==GU_TRIANGLES) gBenchTriangles+=count/3;
        else if (prim==GU_TRIANGLE_STRIP || prim==GU_TRIANGLE_FAN) gBenchTriangles+=count-2;
        else if (prim==GU_SPRITES) gBenchTriangles+=count;
        if (vtype) {'''),
        ('        sceGeListUpdateStallAddr','        gBenchPublications++;\n        sceGeListUpdateStallAddr'),
        ('    sDrawsUntilPublication = 1;', '    gBenchDraws=gBenchVertices=gBenchTriangles=gBenchTexBinds=gBenchPublications=0;\n    sDrawsUntilPublication = 1;'),
        ('    listResult = sceGuFinish();\n    sFrameActive = 0;','    unsigned finishStart=sceKernelGetSystemTimeLow();\n    listResult = sceGuFinish();\n    sFrameActive = 0;'),
        ('    syncResult = sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);\n    PspProfiler_PhaseEnd','    unsigned waitStart=sceKernelGetSystemTimeLow();\n    if (gBenchSerial) {\n        sceKernelDcacheWritebackRange(sGuList, listResult);\n        if (sceGuSendList(GU_TAIL,sGuList,NULL)<0) return 0;\n    }\n    gBenchFinish=sceKernelGetSystemTimeLow()-finishStart;\n    syncResult = sceGuSync(gBenchSerial ? GU_SYNC_SEND : GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);\n    PspProfiler_PhaseEnd'),
        ('    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_FINISH_SYNC);\n    if (syncResult', '    gBenchWait=sceKernelGetSystemTimeLow()-waitStart;\n    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_FINISH_SYNC);\n    if (syncResult')])
    edit('src/psp/gfx/gfx_psp_gu_texture.c', [('int PspGfxGuTexture_Init(void) {','''void World_TextureBytes(unsigned* ram, unsigned* edram) {
        *ram=sPspGfxGuTextureRamUsedBytes;
        *edram=sPspGfxGuTextureEdramUsedBytes;
    }
    int PspGfxGuTexture_Init(void) {''')])

    edit('src/psp/frame_interpolation.c', [('s32 PspFrameInterpolation_ShouldPresent', """float World_SampleAlpha(float alpha) {
        float previous = sPresentation.alpha;
        if (!sPresentation.interpolated) return -1;
        sPresentation.alpha = alpha;
        PspStarfield_PreparePresentation(sPresentation.pool,sPresentation.previousPool,alpha);
        return previous;
    }
    s32 PspFrameInterpolation_ShouldPresent""")])

    edit('src/engine/fox_game.c', [('void Game_Update(void) {',f'#include "{exp}/world.h"\nvoid Game_Update(void) {{\n    u32 drawStart;'),
        ('        PspFrameInterpolation_SetWorldScope(true);','        drawStart=sceKernelGetSystemTimeLow();\n        PspFrameInterpolation_SetWorldScope(true);'),
        ('        Audio_dummy_80016A50();','        gWorldPackets[gGfxPool-gGfxPools].gameDraw=sceKernelGetSystemTimeLow()-drawStart;\n        Audio_dummy_80016A50();')])

edit('src/overlays/ovl_i4/fox_bo.c', [('void Bolse_BoBaseShield_Update(', 'extern unsigned gWorldShieldPhase;\nvoid Bolse_BoBaseShield_Update('),
    ('    Lib_Texture_Scroll(aBoBaseShieldTex, 16, 16, 0);\n\n', '    Lib_Texture_Scroll(aBoBaseShieldTex, 16, 16, 0);\n    gWorldShieldPhase=(gWorldShieldPhase+1)&7;\n\n')])
