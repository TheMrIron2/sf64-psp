"""Generate the isolated game hooks from the checked out production sources."""
from pathlib import Path

out = Path('build/experiments/native-bolse/gen')
out.mkdir(parents=True, exist_ok=True)
exp = 'experiments/native-bolse'
fixture = 'build/experiments/radio-atlas-acceptance/harness'
def edit(source, changes):
    data = Path(source).read_text()
    for old, new in changes:
        if data.count(old) != 1:
            raise ValueError((source, old))
        data = data.replace(old, new)
    p = out / Path(source).name
    if not p.exists() or p.read_text() != data:
        p.write_text(data)

edit('src/overlays/ovl_menu/fox_map.c', [('void Map_Update(void) {', 'void Map_Update(void) {\n    if (sMapState == MAP_PROLOGUE) gControllerPress[gMainController].button |= START_BUTTON;'), ('#include "../../mods/levelselect.c"',
      f'#include "{fixture}/levelselect.c"')])
edit('src/engine/fox_display.c', [('void Display_Update(void) {',
    f'#include "{exp}/world.h"\n#include "{exp}/world.inc.c"\nvoid Display_Update(void) {{\n    Gfx* worldStart = NULL;\n    u32 worldTime = 0;'),
    ('    Background_DrawSun();','    Background_DrawSun();\n    if (World_Enabled()) { worldStart = gMasterDisp; worldTime = sceKernelGetSystemTimeLow(); }'),
    ('    BonusText_DrawAll();','    if (worldStart) World_Build(worldStart, &gMasterDisp, worldTime);\n    BonusText_DrawAll();')])
edit('src/psp/renderer_bridge.c', [('#include <stdio.h>', f'#include <stdio.h>\n#include "{exp}/bench.inc.c"'),
    ('        PspGfxDevice_BeginFrame();','        Bench_Isolate(task,taskIndex);\n        u32 start = sceKernelGetSystemTimeLow();\n        World_ResetStats();\n        PspGfxDevice_BeginFrame();'),
    ('        PspGfxDevice_Submit();','        u32 front = sceKernelGetSystemTimeLow();\n        PspGfxDevice_Submit();\n        u32 sync = sceKernelGetSystemTimeLow();'),
    ('        presented = PspGfxDevice_Present();','        Bench_Image();\n        presented = PspGfxDevice_Present();\n        if (presented) Bench_Record(front-start, sync-front);')])
edit('src/psp/gfx/gfx_psp_dl.c', [('static int psp_gfx_dl_run_internal(PspGfxDlContext* ctx, const Gfx* dl, u32 depth) {',
    f'#include "{exp}/render.inc.c"\nstatic int psp_gfx_dl_run_internal(PspGfxDlContext* ctx, const Gfx* dl, u32 depth) {{'),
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
void PspGfxBackendGu_EndFrame(void) {''')])
edit('src/psp/gfx/gfx_psp_gu_device.c', [
    ('static u32 sDrawsUntilPublication', '''#include <pspkernel.h>
unsigned gBenchDraws, gBenchVertices, gBenchTriangles, gBenchTexBinds, gBenchFinish, gBenchWait, gBenchPublications;
void __real_sceGuTexImage(int, int, int, int, const void*);
void __wrap_sceGuTexImage(int level, int w, int h, int stride, const void* data) {
    gBenchTexBinds++;
    __real_sceGuTexImage(level,w,h,stride,data);
}
static u32 sDrawsUntilPublication'''),
    ('    if (vtype) {','''    gBenchDraws++;
    gBenchVertices += count;
    if (prim==GU_TRIANGLES) gBenchTriangles+=count/3;
    else if (prim==GU_TRIANGLE_STRIP || prim==GU_TRIANGLE_FAN) gBenchTriangles+=count-2;
    else if (prim==GU_SPRITES) gBenchTriangles+=count;
    if (vtype) {'''),
    ('        sceGeListUpdateStallAddr','        gBenchPublications++;\n        sceGeListUpdateStallAddr'),
    ('    sDrawsUntilPublication = 1;', '    gBenchDraws=gBenchVertices=gBenchTriangles=gBenchTexBinds=gBenchPublications=0;\n    sDrawsUntilPublication = 1;'),
    ('    listResult = sceGuFinish();\n    sFrameActive = 0;','    unsigned finishStart=sceKernelGetSystemTimeLow();\n    listResult = sceGuFinish();\n    sFrameActive = 0;'),
    ('    syncResult = sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);\n    PspProfiler_PhaseEnd','    unsigned waitStart=sceKernelGetSystemTimeLow();\n    gBenchFinish=waitStart-finishStart;\n    syncResult = sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);\n    PspProfiler_PhaseEnd'),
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
