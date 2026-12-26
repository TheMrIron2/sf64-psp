"""Generate the isolated game hooks from the checked out production sources."""
from pathlib import Path

import os
import sys

import draw_prep

manual = os.environ.get('NATIVE_BOLSE_MANUAL') == '1'
pacing = manual and os.environ.get('NATIVE_FRAME_PACING') == '1'
ge_wide = pacing and os.environ.get('NATIVE_GE_WIDE') == '1'
ge_trial = pacing and not ge_wide and os.environ.get('NATIVE_GE_TRIAL') == '1'
ge_preview = manual and not pacing and os.environ.get('NATIVE_GE_PREVIEW') == '1'
if pacing:
    sys.path.insert(0, 'experiments/frame-pacing')
    from hooks import HOOKS
else:
    HOOKS = {}
if ge_trial or ge_preview:
    import runpy

    for source, hooks in runpy.run_path('experiments/ge-optimisation/hooks.py')['HOOKS'].items():
        if not ge_preview or source not in ('src/sys/sys_main.c', 'src/psp/renderer_bridge.c'):
            HOOKS.setdefault(source, []).extend(hooks)
if ge_wide:
    import runpy

    for source, hooks in runpy.run_path('experiments/ge-optimisation/wide_hooks.py')['HOOKS'].items():
        HOOKS.setdefault(source, []).extend(hooks)
    for source, hooks in runpy.run_path('experiments/actor-geometry/hooks.py')['HOOKS'].items():
        HOOKS.setdefault(source, []).extend(hooks)

capture = not pacing and os.environ.get('NATIVE_CORNERIA_CAPTURE') == '1'
draw_profile = capture and os.environ.get('NATIVE_AQUAS_DRAW_PROFILE') == '1'
atan_trial = capture and os.environ.get('NATIVE_AQUAS_ATAN_TRIAL') == '1'
profile = capture and os.environ.get('NATIVE_CORNERIA_PROFILE') == '1'
profile_define = '#define NATIVE_CORNERIA_PROFILE\n' if profile else ''
census = manual and os.environ.get('NATIVE_WORLD_CENSUS') == '1'
census_define = '#define NATIVE_WORLD_CENSUS\n' if census else ''
quiet = manual and not (census or capture or pacing)
profile_define += census_define + ('#define NATIVE_WORLD_QUIET\n' if quiet else '')
out = Path('build/experiments/native-bolse/manual-gen' if manual else 'build/experiments/native-bolse/gen')
out.mkdir(parents=True, exist_ok=True)
exp = 'experiments/native-bolse'
aquas_header = f'#include "{exp}/aquas-capture.h"\n'
def edit(source, changes):
    data = Path(source).read_text()
    for old, new, *count in [*changes, *HOOKS.get(source, ())]:
        expected = count[0] if count else (
            6 if source == 'src/engine/fox_bg.c' and 'gSPDisplayList(gMasterDisp++, aCoGroundOnRailsDL)' in old else 1
        )
        if data.count(old) != expected:
            raise ValueError((source, old))
        data = data.replace(old, new)
    if draw_profile:
        data = draw_prep.instrument(source, data)
    p = out / Path(source).name
    if not p.exists() or p.read_text() != data:
        p.write_text(data)

if ge_wide:
    edit('src/psp/gfx/gfx_psp_retained_mesh.inc.c', [])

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
    edit('src/overlays/ovl_i5/fox_ground.c', [])
    edit('src/engine/fox_game.c', [
        ('#include "global.h"', ('' if quiet else '#define MODS_BOOT_STATE 4\n') + '#include "global.h"\n' + aquas_header),
        ('    Game_SetGameState();\n\n    if (gGameStandby)',
         '    extern int Bench_BootLevel(void);\n'
         '    extern void Bench_Arm(void);\n'
         '    int fixtureLevel = gSysFrameCount == 180 && gGameState != GSTATE_PLAY ? Bench_BootLevel() : -1;\n'
         '    if (fixtureLevel >= 0) {\n'
         '        gNextGameState = GSTATE_PLAY;\n'
         '        gNextLevel = fixtureLevel;\n'
         '        if (fixtureLevel == LEVEL_METEO || fixtureLevel == LEVEL_AQUAS) Rand_SetSeed(1234, 5678, 9012);\n'
         '        Bench_Arm();\n'
         '    }\n'
         '    Game_SetGameState();\n'
         '    if (gGameState == GSTATE_PLAY && (gCurrentLevel == LEVEL_METEO || (gAquasMode && gCurrentLevel == LEVEL_AQUAS)) &&\n'
         '        gPlayState == PLAY_UPDATE && gPlayer &&\n'
         '        gPlayer[0].state == PLAYERSTATE_ACTIVE) gPlayer[0].shields = 255;\n'
         '    extern int Bench_Arena(void);\n'
         '    if (Bench_Arena() && gGameState == GSTATE_PLAY && gCurrentLevel == LEVEL_CORNERIA &&\n'
         '        gPlayState == PLAY_UPDATE && gLevelMode == LEVELMODE_ON_RAILS && gPlayer &&\n'
         '        gPlayer[0].state == PLAYERSTATE_ACTIVE && gGameFrameCount >= 500) {\n'
         '        gCsFrameCount = 0;\n'
         '        gPlayer[0].csState = 0;\n'
         '        gPlayer[0].state = PLAYERSTATE_START_360;\n'
         '    }\n\n'
         '    if (gGameStandby)'),
        ('    s32 fullViewSlot = -1;', '    s32 fullViewSlot = -1;\n    u32 aqDrawStart = 0;'),
        ('        PSP_TRACE("game update: draw");',
         '        if (gAquasMode && gGameFrameCount >= AQ_FIRST - 2 && gGameFrameCount < AQ_LAST + 2)\n'
         '            aqDrawStart = sceKernelGetSystemTimeLow();\n        PSP_TRACE("game update: draw");'),
        ('        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_DRAW_GENERATION);',
         '        if (aqDrawStart) gAquasGameDraw = sceKernelGetSystemTimeLow() - aqDrawStart;\n'
         '        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_DRAW_GENERATION);'),
    ] if capture else [])

if manual:
    edit('src/sys/sys_main.c', [
        ('static void Graphics_PrepareTask(void) {', f'#include "{exp}/world.h"\n'
         'static void Graphics_PrepareTask(void) {\n'
         '    gGfxPool->masterDL[0].words.w1 = gGameState == GSTATE_PLAY ? (u32)gCurrentLevel : WORLD_REGION_END;'),
        ('    gMasterDisp = gGfxPool->masterDL;', '    gMasterDisp = gGfxPool->masterDL;\n'
         '    gMasterDisp->words.w0 = WORLD_MISSION_COMMAND;\n'
         '    (gMasterDisp++)->words.w1 = WORLD_REGION_END;'),
        *([
        ('#include "global.h"', '#include "global.h"\n' + aquas_header),
        ('    MQ_WAIT_FOR_MESG(&gControllerMesgQueue, NULL);\n    PspInput_FilterGameInput(sNextController);',
         '    u32 controllerStart = gAquasMode && gAquasWake.id ? sceKernelGetSystemTimeLow() : 0;\n'
         '    MQ_WAIT_FOR_MESG(&gControllerMesgQueue, NULL);\n'
         '    if (controllerStart) gAquasWake.controller += sceKernelGetSystemTimeLow() - controllerStart;\n'
         '    PspInput_FilterGameInput(sNextController);'),
        ('    Game_Update();\n    if (measure)', '    u32 gameStart = gAquasMode && gAquasWake.id ? sceKernelGetSystemTimeLow() : 0;\n'
         '    gAquasGameDraw = 0;\n    Game_Update();\n'
         '    if (gameStart) {\n'
         '        gAquasWake.game += sceKernelGetSystemTimeLow() - gameStart;\n'
         '        gAquasWake.draw += gAquasGameDraw;\n    }\n    if (measure)'),
        ('    MQ_WAIT_FOR_MESG(&gGfxTaskMesgQueue, NULL);\n    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_GFX_TASK_BACKPRESSURE);',
         '    u32 waitStart = gAquasMode && gAquasWake.id ? sceKernelGetSystemTimeLow() : 0;\n'
         '    MQ_WAIT_FOR_MESG(&gGfxTaskMesgQueue, NULL);\n'
         '    if (waitStart) gAquasWake.taskWait += sceKernelGetSystemTimeLow() - waitStart;\n'
         '    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_GFX_TASK_BACKPRESSURE);'),
        ('    Audio_Update();\n    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_AUDIO_UPDATE);',
         '    u32 audioStart = gAquasMode && gAquasWake.id ? sceKernelGetSystemTimeLow() : 0;\n'
         '    Audio_Update();\n'
         '    if (audioStart) gAquasWake.audio += sceKernelGetSystemTimeLow() - audioStart;\n'
         '    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_AUDIO_UPDATE);'),
        ('    while (true) {\n        PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_VBLANK_WAIT);',
         '    unsigned wakeId = 0;\n    while (true) {\n'
         '        u32 vblankStart = gAquasMode && gGameFrameCount >= AQ_FIRST - 2 && gGameFrameCount <= AQ_LAST ?\n'
         '                          sceKernelGetSystemTimeLow() : 0;\n'
         '        PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_VBLANK_WAIT);'),
        ('        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_VBLANK_WAIT);\n        if (PspProfiler_ExitRequested())',
         '        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_VBLANK_WAIT);\n'
         '        u32 aqWakeStart = vblankStart ? sceKernelGetSystemTimeLow() : 0;\n'
         '        gAquasWake = (AquasWake) { .id = aqWakeStart ? ++wakeId : 0,\n'
         '                                  .vblank = aqWakeStart - vblankStart };\n'
         '        if (PspProfiler_ExitRequested())'),
        ('            PspCensus_Prepare(0, renderOnly);',
         '            u32 prepareStart = aqWakeStart ? sceKernelGetSystemTimeLow() : 0;\n'
         '            PspCensus_Prepare(0, renderOnly);'),
        ('            PspCensus_Prepare(1, renderOnly);',
         '            PspCensus_Prepare(1, renderOnly);\n'
         '            if (prepareStart) gAquasWake.prepare = sceKernelGetSystemTimeLow() - prepareStart;\n'
         '            gAquasDispatch = (AquasWake) { .id = gAquasWake.id, .simVIs = scheduler.simulationVIs,\n'
         '                                              .presentVIs = scheduler.presentationVIs };'),
        ('        PspRenderer_RecordSimulationTicks(simulationTicks);',
         '        PspRenderer_RecordSimulationTicks(simulationTicks);\n'
         '        if (aqWakeStart && gGameFrameCount <= AQ_LAST && gAquasWakeCount < AQ_CAPACITY) {\n'
         '            gAquasWake.work = sceKernelGetSystemTimeLow() - aqWakeStart;\n'
         '            gAquasWake.tick = gGameFrameCount;\n'
         '            gAquasWake.vi = currentVi;\n'
         '            gAquasWake.simulation = simulationTicks;\n'
         '            gAquasWake.renderOnly = renderOnly;\n'
         '            gAquasWake.due = schedule.presentationDue;\n'
         '            gAquasWake.missed = schedule.missedPresentationDeadlines + submitFailed;\n'
         '            gAquasWake.simVIs = scheduler.simulationVIs;\n'
         '            gAquasWake.presentVIs = scheduler.presentationVIs;\n'
         '            gAquasWakes[gAquasWakeCount] = gAquasWake;\n'
         '            __asm__ volatile("" ::: "memory");\n'
         '            gAquasWakeCount++;\n        }'),
        ] if capture else [])])
    edit('src/psp/menu.c', [
        ('#include "src/psp/menu.h"', '#define NATIVE_WORLD_QUIET\n#include "src/psp/menu.h"'),
    ] if quiet else [])
    edit('src/psp/main.c', [
        ('    PspSettings_Init(argc > 0 ? argv[0] : NULL, buildBackend);',
         '    PspSettings_Init(argc > 0 ? argv[0] : NULL, buildBackend);\n'
         '    extern void World_ResidencyInit(const char* executable);\n'
         '    World_ResidencyInit(argc > 0 ? argv[0] : "EBOOT.PBP");' +
         ('\n    PspSettings_SetDisplayMode(N64PSP_DISPLAY_PSP_362X272);\n'
          '    PspSettings_SetPresentationHz(60);' if ge_preview else '') +
         ('\n    extern void World_CensusInit(const char* executable);\n'
          '    World_CensusInit(argc > 0 ? argv[0] : "EBOOT.PBP");' if census else ''))
    ])
edit('src/engine/fox_display.c', [('void Display_Update(void) {',
    ('#define NATIVE_METEO_BENCH\n' + aquas_header if capture else '') + census_define + f'#include "{exp}/world.h"\n#include "{exp}/world.inc.c"\nvoid Display_Update(void) {{\n    Gfx* worldStart = NULL;\n    u32 worldTime = 0;'
    + ('\n    Gfx* orderedStart = NULL;' if manual else '')),
    *([('    sDrawCockpit = false;',
        '    if (gCamCount == 1 && (World_MissionFlags(gCurrentLevel) & WORLD_POLICY_CENSUS)) World_CensusTag();\n    sDrawCockpit = false;')] if census else []),
    ('    Background_DrawSun();', '    Background_DrawSun();\n'
     '    if (World_Enabled()) { worldStart = gMasterDisp; worldTime = sceKernelGetSystemTimeLow();'
     + (' gMasterDisp++; worldStart->words.w0 = 0; worldStart->words.w1 = 0;' if manual else '')
     + ' }'
     + ('''
    if (World_RegionEnabled()) {
        gMasterDisp->words.w0 = WORLD_REGION_COMMAND;
        (gMasterDisp++)->words.w1 = gCurrentLevel;
        orderedStart = gMasterDisp++;
        gSPNoOp(orderedStart);
    }''' if manual else '')),
    ('    BonusText_DrawAll();','    if (worldStart) World_Build(worldStart, &gMasterDisp, worldTime);'
    + ('''
    if (orderedStart) {
        World_BuildOrdered(orderedStart, gMasterDisp);
        gMasterDisp->words.w0 = WORLD_REGION_COMMAND;
        (gMasterDisp++)->words.w1 = WORLD_REGION_END;
    }''' if manual else '') + '\n    BonusText_DrawAll();')]
    + ([(f'    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_{name});',
         f'    WORLD_SOURCE(WORLD_SOURCE_{source});\n    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_{name});')
        for name, source in [('PLAYER', 'PLAYER'), ('PLAYER_REFLECTION', 'REFLECTED'),
                             ('SHOTS', 'SHOTS' if census else 'OTHER')]]
       if manual else [])
    + ([(f'PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_{name});',
         f'WORLD_SOURCE(WORLD_SOURCE_{source});\n{indent}PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_{name});')
        for name, source, indent in [('BACKDROP', 'BACKDROP', '    '), ('STARFIELD', 'BACKDROP', '        '),
                                      ('EFFECTS_REFLECTION', 'REFLECTED', '        '), ('HUD', 'HUD', '    ')]]
       if census else [])
    + ([(f'{indent}PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_{name});\n{indent}{following}',
         f'{indent}WORLD_SOURCE(WORLD_SOURCE_{source});\n{indent}PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_{name});\n{indent}{following}')
        for indent, name, following, source in [
            ('    ', 'PLAYER_DETAILS', 'gReflectY = -1;', 'PLAYER_DETAILS'),
            ('    ', 'PLAYER_DETAILS', 'gReflectY = 1;', 'PLAYER_DETAILS'),
            ('        ', 'GROUND', 'Background_DrawGround();', 'GROUND'),
            ('            ', 'GROUND', 'Background_DrawGround();', 'GROUND'),
        ]] if census else []))
if manual:
    for source in ('src/sys/sys_matrix.c', 'src/engine/fox_rcp.c', 'src/engine/fox_enmy.c'):
        edit(source, [])

if manual:
    edit('src/libc_math64.c', [
        ('#include "sys.h"', '#include "sys.h"\n' + aquas_header),
        ('    for (z = i = 24; i != 0; i--) {',
         '    if (gAquasMode != \'p\') {\n'
         f'#include "{exp}/atan-recurrence.inc.c"\n'
         '    } else {\n    for (z = i = 24; i != 0; i--) {'),
        ('        z -= 1.0f;\n    }', '        z -= 1.0f;\n    }\n    }'),
    ] if atan_trial else [])

if manual:
    edit('src/engine/fox_std_lib.c', [
        ('void Lib_Texture_Scroll(u16* texture,', f'#include "{exp}/world.h"\nvoid Lib_Texture_Scroll(u16* texture,'),
        ('    PSP_RENDERER_DL_INVALIDATE_RGBA16(gMasterDisp++, pixel);',
         '    World_NoteTextureScroll(pixel, width, height, mode);\n'
         '    PSP_RENDERER_DL_INVALIDATE_RGBA16(gMasterDisp++, pixel);')])
    edit('src/engine/fox_bg.c', [
        ('void Background_DrawGround(void) {',
         f'#include "{exp}/world.h"\nvoid Background_DrawGround(void) {{'),
        ('                gSPDisplayList(gMasterDisp++, aCoGroundOnRailsDL);',
         '''                if (gCurrentLevel == LEVEL_CORNERIA && gGroundSurface != SURFACE_WATER && World_RegionEnabled() &&
                    (gCorneriaTrial == WORLD_CORNERIA_TRIAL || gCorneriaTrial == WORLD_CORNERIA_LOG)) {
                    gMasterDisp->words.w0 = WORLD_GROUND_COMMAND;
                    (gMasterDisp++)->words.w1 = 0;
                }
                gSPDisplayList(gMasterDisp++, aCoGroundOnRailsDL);''')])
    edit('src/engine/fox_edisplay.c', [
        *([('#include "global.h"', '#include "global.h"\n' + aquas_header),
           ('!PspSettings_UseFastGraphics() || !Display_SecondLightDirectionFast',
            "gAquasMode != 's' || !Display_SecondLightDirectionFast")]
          if capture else []),
        ('void Object_DrawAll(s32 cullDirection) {',
         f'#include "{exp}/world.h"\nvoid Object_DrawAll(s32 cullDirection) {{\n'
         '    WORLD_SOURCE(cullDirection < 0 ? WORLD_SOURCE_REFLECTED : WORLD_SOURCE_SCENERY);'),
        ('    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_BOSS);',
         f'    WORLD_SOURCE(WORLD_SOURCE_{"BOSS" if census else "OTHER"});\n'
         '    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_BOSS);'),
        ('    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_ITEM);',
         f'    WORLD_SOURCE(WORLD_SOURCE_{"ITEM" if census else "OTHER"});\n'
         '    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_ITEM);'),
        *([('    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_SPRITE);',
            '    WORLD_SOURCE(WORLD_SOURCE_SPRITE);\n    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_SPRITE);'),
           ('void Effect_DrawAll(s32 arg0) {',
            'void Effect_DrawAll(s32 arg0) {\n    WORLD_SOURCE(arg0 < 0 ? WORLD_SOURCE_REFLECTED : WORLD_SOURCE_EFFECTS);')]
          if census else []),
        ('    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_ACTOR);',
         '    WORLD_SOURCE(cullDirection < 0 ? WORLD_SOURCE_REFLECTED : WORLD_SOURCE_ACTOR);\n'
         '    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_ACTOR);')])
    edit('src/psp/renderer_bridge.c', [
        ('#include <stdio.h>', '#include <stdio.h>\n' +
         ('#define NATIVE_AQUAS_DRAW_PROFILE\n' if draw_profile else '') +
         ('#define NATIVE_CORNERIA_CAPTURE\n' if capture else '') + profile_define + f'#include "{exp}/manual.inc.c"'),
        ('    sRendererInitAttempted = 1;', '    sRendererInitAttempted = 1;\n    World_ResetLogs();'),
        ('        PspGfxDevice_BeginFrame();',
         '        if (PspGfxBackend_IsGu()) World_ResidencyBegin(task ? (const Gfx*)task->task.t.data_ptr : NULL);\n'
         '        World_BeginPresentation();\n'
         '#ifdef NATIVE_CORNERIA_CAPTURE\n        HudCapture_Begin(task);\n'
         '        int aqCapture = gAquasMode && gHudCaptureEnabled;\n'
         '        if (aqCapture) AquasCapture_Begin();\n#endif\n'
         '#ifdef NATIVE_WORLD_CENSUS\n        World_CensusFrameStart(PspMenu_Visible());\n'
         '        u32 censusStarted = sceKernelGetSystemTimeLow();\n#endif\n'
         '#ifdef NATIVE_CORNERIA_CAPTURE\n        u32 captureStart = sceKernelGetSystemTimeLow();\n#endif\n'
         '        PspGfxDevice_BeginFrame();'),
        ('        PspGfxDevice_Submit();',
         '#ifdef NATIVE_WORLD_CENSUS\n        u32 censusFrontend = sceKernelGetSystemTimeLow() - censusStarted;\n#endif\n'
         '#ifdef NATIVE_CORNERIA_CAPTURE\n        u32 captureFrontend = sceKernelGetSystemTimeLow() - captureStart;\n#endif\n'
         '        PspGfxDevice_Submit();\n'
         '#ifdef NATIVE_CORNERIA_CAPTURE\n'
         '        u32 aqSubmitEnd = aqCapture ? sceKernelGetSystemTimeLow() : 0;\n#endif'),
        ('        presented = PspGfxDevice_Present();',
         '#ifdef NATIVE_CORNERIA_CAPTURE\n'
         '        Corneria_CaptureImage();\n'
         '        u32 aqSwapStart = aqCapture ? sceKernelGetSystemTimeLow() : 0;\n#endif\n'
         '        presented = PspGfxDevice_Present();\n'
         '#ifdef NATIVE_WORLD_CENSUS\n        World_CensusFrameEnd(censusFrontend, presented);\n#endif\n'
         '#ifdef NATIVE_CORNERIA_CAPTURE\n'
         '        if (presented && gAquasMode) {\n'
         '            u32 at = sceKernelGetSystemTimeLow();\n'
         '            AquasCapture_Row(at, captureFrontend, aqSubmitEnd - captureStart - captureFrontend,\n'
         '                             aqSwapStart - aqSubmitEnd, at - aqSwapStart);\n'
         '        } else if (presented) Corneria_CaptureRow(captureFrontend);\n#endif\n'
         '        World_FlushFallbacks();'),
        ('    PspOverlay_End();\n    return 1;',
         '    if (perf && gWorldStats.region) World_DrawOrderedOverlay();\n'
         '#ifdef NATIVE_WORLD_CENSUS\n    if (menu) World_CensusMenu();\n#endif\n'
         '    PspOverlay_End();\n    return 1;'),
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
    ('#define WORLD_CLIP_BENCH\n' + aquas_header if manual and capture else '') + profile_define + f'#include "{exp}/render.inc.c"\n'
    + (f'#include "{exp}/compat-profile.inc.c"\n' if profile else '')
    + (f'#include "{exp}/census-hooks.inc.c"\n' if census else '')
    + (f'#include "{exp}/schedule-render.inc.c"\n#include "{exp}/ground-render.inc.c"\n' if manual else '')
    + ('#include "experiments/ge-optimisation/render.inc.c"\n' if ge_trial or ge_preview else '')
    + 'static int psp_gfx_dl_run_internal(PspGfxDlContext* ctx, const Gfx* dl, u32 depth) {'),
    *([('static int psp_gfx_dl_prepare_texture(PspGfxDlContext* ctx, int premultiply);',
        'static const void* World_TextureBank(const void* image, unsigned width, unsigned height);\n'
        'static int psp_gfx_dl_prepare_texture(PspGfxDlContext* ctx, int premultiply);'),
       ('        request.format = PSP_GFX_TEXTURE_RGBA16;\n        cache = PSP_HW_TEXTURE_CACHE_RGBA16;',
        '        request.format = PSP_GFX_TEXTURE_RGBA16;\n'
        '        request.pixels = World_TextureBank(ctx->textureImage, ctx->textureWidth, ctx->textureHeight);\n'
        '        cache = PSP_HW_TEXTURE_CACHE_RGBA16;')] if manual else []),
    *([('        if (World_TryRegionMarker(ctx, cmd)) continue;',
         '        if (World_TryRegionMarker(ctx, cmd)) continue;\n'
         '        if (cmd->words.w0 == WORLD_MISSION_COMMAND) continue;\n'
         '        if (cmd->words.w0 == WORLD_SOURCE_COMMAND) {\n'
         '#ifdef NATIVE_WORLD_CENSUS\n            sCensusSource = cmd->words.w1;\n#endif\n'
         '            continue;\n'
         '        }\n'
         '#ifdef NATIVE_WORLD_CENSUS\n'
         '        if (cmd->words.w0 == WORLD_CENSUS_COMMAND) { World_CensusMark(cmd); continue; }\n'
         '#endif\n'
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
         '#ifdef NATIVE_WORLD_CENSUS\n'
         '            if (ground != pc) World_CensusPoint(ctx, (const Gfx*)pc->words.w1, WC_GROUND_NATIVE);\n'
         '#endif\n'
         '            pc = ground;\n'
         '            continue;\n'
         '        }')] if manual else []),
    *([('            ctx->stats.nestedDlFollowed++;',
        '            unsigned groundTime = child == aCoGroundAllRangeDL ? sceKernelGetSystemTimeLow() : 0;\n'
        '            ctx->stats.nestedDlFollowed++;'),
       ('            if (noPush) {\n                return 1;',
        '            if (groundTime) gWorldStats.clipFallbackUs += sceKernelGetSystemTimeLow() - groundTime;\n'
        '            if (noPush) {\n                return 1;'),
       ('    psp_gfx_dl_flush_all(ctx, PSP_PROFILE_FLUSH_END_OF_TASK);',
        '    psp_gfx_dl_flush_all(ctx, PSP_PROFILE_FLUSH_END_OF_TASK);\n'
        '    gWorldStats.compatibilityVertices = ctx->stats.drawVertexCount;\n'
        '    if (gHudCaptureEnabled) gHudCapture.commands = ctx->stats.commandCount;')] if manual and capture else []),
    *([('            ctx->stats.nestedDlFollowed++;',
        '            WorldProfileCall call = World_ProfileBegin(ctx, depth);\n'
        '            unsigned profileCommands = ctx->stats.commandCount;\n'
        '            ctx->stats.nestedDlFollowed++;'),
       ('            if (noPush) {\n                return 1;',
        '            World_ProfileEnd(&call, child, depth, ctx->stats.commandCount - profileCommands);\n'
        '            if (noPush) {\n                return 1;')] if profile else []),
    *([('#include "gfx_psp_aquas_particles.inc.c"',
        'static void World_CensusAquasParticles(unsigned count);\n'
        '#define PSP_AQUAS_PARTICLE_CENSUS World_CensusAquasParticles\n'
        '#include "gfx_psp_aquas_particles.inc.c"\n'
        '#undef PSP_AQUAS_PARTICLE_CENSUS'),
       ('    psp_gfx_dl_run_internal(ctx, dl, 0);',
        '    sCensusMode = 0;\n    sCensusSource = WORLD_SOURCE_OTHER;\n    psp_gfx_dl_run_internal(ctx, dl, 0);'),
       ('            ctx->stats.nestedDlFollowed++;',
        '            WorldCensusScope censusCall;\n'
        '            int censusCallActive = sCensusMode;\n'
        '            if (censusCallActive) World_CensusOpen(&censusCall, ctx, child, depth, World_CensusCallKind(child));\n'
        '            ctx->stats.nestedDlFollowed++;'),
       ('            if (noPush) {\n                return 1;',
        '            if (censusCallActive) World_CensusClose(&censusCall, depth, 1);\n'
        '            if (noPush) {\n                return 1;'),
       ('                ctx->stats.nestedDlRejected++;',
        '                World_CensusPoint(ctx, (const Gfx*)(uintptr_t)cmd->words.w1, WC_INVALID);\n'
        '                ctx->stats.nestedDlRejected++;'),
       ('        while ((opcode == PSP_GFX_OP_F3D_TRI1) || (opcode == PSP_GFX_OP_F3D_TRI2)) {',
        '        WorldCensusScope censusTriangles;\n        unsigned censusTriangleCount = 0;\n'
        '        if (sCensusMode && !depth && ((opcode == PSP_GFX_OP_F3D_TRI1) || (opcode == PSP_GFX_OP_F3D_TRI2)))\n'
        '            World_CensusOpen(&censusTriangles, ctx, (const Gfx*)WC_TRIANGLES, depth, WC_INLINE);\n'
        '        while ((opcode == PSP_GFX_OP_F3D_TRI1) || (opcode == PSP_GFX_OP_F3D_TRI2)) {\n'
        '            if (sCensusMode && !depth) censusTriangleCount++;'),
       ('        if (World_TryRegionMarker(ctx, cmd)) continue;',
        '        if (censusTriangleCount) World_CensusClose(&censusTriangles, depth, censusTriangleCount);\n'
        '        if (World_TryRegionMarker(ctx, cmd)) continue;'),
       ('            psp_gfx_dl_handle_texture_rectangle(ctx, cmd, half1, half2, opcode == G_TEXRECTFLIP);',
        '            WorldCensusScope censusRect;\n'
        '            if (sCensusMode && !depth) World_CensusOpen(&censusRect, ctx, (const Gfx*)WC_RECTANGLE, depth, WC_INLINE);\n'
        '            psp_gfx_dl_handle_texture_rectangle(ctx, cmd, half1, half2, opcode == G_TEXRECTFLIP);\n'
        '            if (sCensusMode && !depth) World_CensusClose(&censusRect, depth, 1);'),
       ('                    pc = cmd + rows;',
        '                    if (sCensusMode) {\n'
        '                        WorldCensusKey key = World_CensusKeyFor(ctx, (const Gfx*)WC_RECTANGLE, WC_NATIVE_2D);\n'
        '                        World_CensusRecord(&key, rows / PSP_IA_ROW_LIST, 0, 0);\n'
        '                    }\n'
        '                    pc = cmd + rows;'),
       ('            psp_gfx_dl_handle_fill_rectangle(ctx, cmd);',
        '            WorldCensusScope censusFill;\n'
        '            if (sCensusMode && !depth) World_CensusOpen(&censusFill, ctx, (const Gfx*)WC_FILL, depth, WC_INLINE);\n'
        '            psp_gfx_dl_handle_fill_rectangle(ctx, cmd);\n'
        '            if (sCensusMode && !depth) World_CensusClose(&censusFill, depth, 1);')] if census else []),
    ('        // Consume adjacent triangles', """        if (cmd->words.w0 == WORLD_COMMAND) {
""" + ("""            unsigned pool = cmd->words.w1 & 255;
            if (World_CanRenderBolse(pool)) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                World_Render(ctx, pool);
                psp_gfx_dl_run_internal(ctx, gWorldBolseTail[pool], depth + 1);
                pc += cmd->words.w1 >> 8;
            }
""" if manual else """            psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
            World_Render(ctx, cmd->words.w1);
""") + """            continue;
        }
        // Consume adjacent triangles""")])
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
if manual:
    edit('src/psp/gfx/gfx_psp_gu_device.c', [
        ('#include <n64psp/display.h>',
         ('#define WORLD_HUD_CAPTURE\n' if capture else '') + '#include <n64psp/display.h>')])
if manual:
    edit('src/psp/audio_me.c', [
        ('#include <pspkernel.h>', '#include <pspkernel.h>\n' + aquas_header),
        ('    while (psp_audio_me_is_running()) {',
         '    u32 aqWaitStart = gAquasMode && psp_audio_me_is_running() ? sceKernelGetSystemTimeLow() : 0;\n'
         '    while (psp_audio_me_is_running()) {'),
        ('    PspAudioProfile_RecordCompletion(sceKernelGetSystemTimeLow() - sPendingStart);',
         '    if (aqWaitStart) {\n'
         '        gAquasMEWaitCount++;\n'
         '        gAquasMEWaitUs += sceKernelGetSystemTimeLow() - aqWaitStart;\n'
         '    }\n'
         '    PspAudioProfile_RecordCompletion(sceKernelGetSystemTimeLow() - sPendingStart);'),
    ] if capture else [])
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

if pacing:
    for source in ('src/psp/platform.c', 'src/psp/frame_interpolation.c', 'src/psp/audio_output.c'):
        edit(source, [])
