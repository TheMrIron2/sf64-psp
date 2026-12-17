"""Add frame-boundary probes to the isolated GU Fast build."""

TRACE = '#include "experiments/frame-pacing/trace.h"\n'

HOOKS = {
    'src/engine/fox_game.c': [
        ('#include "global.h"', '#include "global.h"\n' + TRACE),
        ('    Game_SetGameState();\n\n    if (gGameStandby)',
         '''    int fixtureLevel = gSysFrameCount == 180 && gGameState != GSTATE_PLAY ? Pace_BootLevel() : -1;
    if (fixtureLevel >= 0) {
        extern void Map_LevelStart_AudioSpecSetup(LevelId level);

        Map_LevelStart_AudioSpecSetup(fixtureLevel);
        gNextGameState = GSTATE_PLAY;
        gNextLevel = fixtureLevel;
        Rand_SetSeed(1234, 5678, 9012);
#ifdef WORLD_GE_WIDE
        if (Pace_ActorOptions() & PACE_SEED_CLOCK_RNG) {
            extern s32 sRandSeed1, sRandSeed2, sRandSeed3;

            sRandSeed1 = 1234;
            sRandSeed2 = 5678;
            sRandSeed3 = 9012;
        }
#endif
    }
    Game_SetGameState();
    if (gGameState == GSTATE_PLAY && gPlayState == PLAY_UPDATE && gPlayer &&
        gPlayer[0].state == PLAYERSTATE_ACTIVE && Pace_RefillShields()) {
        gPlayer[0].shields = 255;
    }

    if (gGameStandby)'''),
    ],
    'src/sys/sys_main.c': [
        ('#include "global.h"', '#include "global.h"\n' + TRACE),
        ('    MQ_WAIT_FOR_MESG(&gControllerMesgQueue, NULL);\n    PspInput_FilterGameInput(sNextController);',
         '''    PACE_EVENT(PACE_CONTROLLER_BEGIN, 0, 0, 0, 0, 0);
    MQ_WAIT_FOR_MESG(&gControllerMesgQueue, NULL);
    PACE_EVENT(PACE_CONTROLLER_END, 0, 0, 0, 0, 0);
    PspInput_FilterGameInput(sNextController);'''),
        ('    MQ_WAIT_FOR_MESG(&gGfxTaskMesgQueue, NULL);\n    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_GFX_TASK_BACKPRESSURE);',
         '''    PACE_EVENT(PACE_TASK_WAIT_BEGIN, reason, 0, 0, 0, 0);
    MQ_WAIT_FOR_MESG(&gGfxTaskMesgQueue, NULL);
    PACE_EVENT(PACE_TASK_WAIT_END, reason, 0, 0, 0, 0);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_GFX_TASK_BACKPRESSURE);'''),
        ('    Audio_Update();\n    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_AUDIO_UPDATE);',
         '''    PACE_EVENT(PACE_AUDIO_UPDATE_BEGIN, 0, 0, 0, 0, 0);
    Audio_Update();
    PACE_EVENT(PACE_AUDIO_UPDATE_END, 0, 0, 0, 0, 0);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_AUDIO_UPDATE);'''),
        ('        task = AudioThread_CreateTask();\n#ifdef TARGET_PSP',
         '''#ifdef TARGET_PSP
        PACE_EVENT(PACE_AUDIO_TASK_BEGIN, 0, 0, 0, 0, 0);
#endif
        task = AudioThread_CreateTask();
#ifdef TARGET_PSP
        PACE_EVENT(PACE_AUDIO_TASK_END, task != NULL, 0, 0, 0, 0);'''),
        ('        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_VBLANK_WAIT);\n        if (PspProfiler_ExitRequested())',
         '''        u32 paceWakeAt = gPaceActive ? sceKernelGetSystemTimeLow() : 0;
        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_VBLANK_WAIT);
#ifdef WORLD_GE_WIDE
        if (Pace_TitaniaCaptureEnding()) Graphics_WaitForTask(&taskInFlight, GFX_WAIT_PRESENTATION);
#endif
        Pace_Boundary();
        if (PspProfiler_ExitRequested())'''),
        ('        schedule = PspFrameScheduler_Advance(&scheduler, currentVi);',
         '''        if (paceWakeAt && gPaceActive) {
            Pace_Record(paceWakeAt, PACE_WAKE, currentVi, scheduler.nextPresentationVi,
                        scheduler.nextSimulationVi, scheduler.presentationVIs, scheduler.simulationVIs);
        }
        schedule = PspFrameScheduler_Advance(&scheduler, currentVi);'''),
        ('                pendingTask = Graphics_BuildSimulationTask(simulationDeadlineVi, nextPool, taskInFlight);',
         '''                PACE_EVENT(PACE_SIM_BEGIN, simulationDeadlineVi, gSysFrameCount + 1,
                           gGameFrameCount, nextPool, 0);
                pendingTask = Graphics_BuildSimulationTask(simulationDeadlineVi, nextPool, taskInFlight);
                PACE_EVENT(PACE_SIM_END, simulationDeadlineVi, gSysFrameCount, gGameFrameCount, nextPool, 0);'''),
        ('            if (Graphics_SubmitTask(task) == 0) {',
         '''            PACE_EVENT(PACE_DISPATCH, paceWakeAt, (uintptr_t) task, renderOnly, gGameFrameCount, currentVi);
            if (Graphics_SubmitTask(task) == 0) {'''),
        ('        PspRenderer_RecordSimulationTicks(simulationTicks);',
         '''        PACE_EVENT(PACE_WAKE_END, simulationTicks, schedule.missedSimulationDeadlines,
                   schedule.missedPresentationDeadlines, submitFailed, schedule.presentationDue);
        PspRenderer_RecordSimulationTicks(simulationTicks);'''),
    ],
    'src/psp/platform.c': [
        ('#include "src/psp/platform.h"', '#include "src/psp/platform.h"\n' + TRACE),
        ('        PspPlatform_PostViEvent();', '        Pace_ObserveVblank(sViCount + 1);\n        PspPlatform_PostViEvent();'),
        ('    presented = PspRenderer_RenderGfxTask(task, sGfxTaskCount);',
         '''    PACE_EVENT(PACE_RENDER_BEGIN, sGfxTaskCount, (unsigned) task, 0, 0, 0);
    presented = PspRenderer_RenderGfxTask(task, sGfxTaskCount);
    PACE_EVENT(PACE_RENDER_END, sGfxTaskCount, presented, 0, 0, 0);'''),
    ],
    'src/psp/renderer_bridge.c': [
        ('        PspCensus_Begin();', '''        if (!Pace_AcquireDrawBuffer()) {
            PspFrameInterpolation_FinishPresentation(task);
            sTaskInputsLocked = 0;
            return 0;
        }
        PspCensus_Begin();'''),
        ('#include <stdio.h>', '#include <stdio.h>\n#include "experiments/frame-pacing/trace.inc.c"'),
        ('        PspGfxDevice_Submit();',
         '        PACE_EVENT(PACE_FRONTEND_END, taskIndex, 0, 0, 0, 0);\n        PspGfxDevice_Submit();'),
    ],
    'src/psp/frame_interpolation.c': [
        ('#include "src/psp/frame_interpolation.h"', '#include "src/psp/frame_interpolation.h"\n' + TRACE),
        ('    if ((task == NULL) || (task != presentation->task)) {',
         '''    if (gPaceActive && task != NULL && task == presentation->task) {
        const PspFrameInterpolationPool* current = &sPools[presentation->pool];
        u32 targetVi = presentation->requested ?
            sPacePresentationVi - (current->simulationVIs - 1) : current->simulationVi;
        u32 previousVi = presentation->interpolated ? sPools[presentation->previousPool].simulationVi : 0;
        u32 flags = presentation->interpolated | (presentation->fallback << 1) | (presentation->exact << 2) |
                    (presentation->repeatFallback << 3) | (presentation->topologyMismatch << 4);
        PACE_EVENT(PACE_INTERPOLATION, targetVi, current->simulationVi, previousVi,
                   (u32) (presentation->alpha * 65536.0f), flags);
    }

    if ((task == NULL) || (task != presentation->task)) {'''),
        ('SPTask* PspFrameInterpolation_PreparePresentation(SPTask* task, u32 presentationVi, u8 presentationVIs) {',
         '''static u32 sPacePresentationVi;

SPTask* PspFrameInterpolation_PreparePresentation(SPTask* task, u32 presentationVi, u8 presentationVIs) {
    if (gPaceActive) sPacePresentationVi = presentationVi;'''),
    ],
    'src/psp/gfx/gfx_psp_gu_device.c': [
        ('int PspGfxGuDevice_BeginFrame(void) {',
         '#include "experiments/frame-pacing/vsync.inc.c"\n\nint PspGfxGuDevice_BeginFrame(void) {'),
        ('    if (!sReady || sFrameActive) {',
         '    if (!sReady || sFrameActive || !Pace_AcquireDrawBuffer()) {'),
        ('    psp_gfx_gu_device_reset_state();\n}\n\nvoid* PspGfxGuDevice_GetOverlayFrameBuffer',
         '    sPacePendingBuffer = NULL;\n    psp_gfx_gu_device_reset_state();\n}\n\nvoid* PspGfxGuDevice_GetOverlayFrameBuffer'),
        ('#include <n64psp/display.h>', '#include <n64psp/display.h>\n' + TRACE),
        ('''    syncResult = sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_FINISH_SYNC);''',
         '''    PACE_EVENT(PACE_GE_WAIT_BEGIN, listResult, 0, 0, 0, 0);
    syncResult = sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
    PACE_EVENT(PACE_GE_WAIT_END, syncResult, 0, 0, 0, 0);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_FINISH_SYNC);'''),
        ('    sDrawBufferOffset = (unsigned int) sceGuSwapBuffers();',
         '''    if (gPaceVsync) {
        guSwapBuffersBehaviour(PSP_DISPLAY_SETBUF_NEXTFRAME);
        sPacePendingBuffer = (void*) ((uintptr_t) sceGeEdramGetAddr() + sDrawBufferOffset);
    }
    Pace_Swap(PACE_SWAP_BEGIN, sDrawBufferOffset);
    if (gPaceVsync) sPaceRequestVi = sceDisplayGetVcount();
    sDrawBufferOffset = (unsigned int) sceGuSwapBuffers();
    Pace_Swap(PACE_SWAP_END, sDrawBufferOffset);'''),
    ],
    'src/psp/audio_me.c': [
        ('#include <pspkernel.h>', '#include <pspkernel.h>\n' + TRACE),
        ('    while (psp_audio_me_is_running()) {',
         '''    PACE_EVENT(PACE_ME_WAIT_BEGIN, reason, psp_audio_me_is_running(), sPendingStart, 0, 0);
    while (psp_audio_me_is_running()) {'''),
        ('    sPending = 0;\n#if PSP_AUDIO_PROFILE',
         '''    sPending = 0;
    PACE_EVENT(PACE_ME_WAIT_END, reason, sLastError, 0, 0, 0);
#if PSP_AUDIO_PROFILE'''),
    ],
    'src/psp/audio_output.c': [
        ('#include <pspkernel.h>', '#include <pspkernel.h>\n' + TRACE),
        ('''    sceKernelWaitSema(sSpace, 1, NULL);
    sceKernelWaitSema(sMutex, 1, NULL);
    if ((sReservedBlock != NULL)''',
         '''    PACE_EVENT(PACE_AUDIO_SPACE_BEGIN, frames, 0, 0, 0, 0);
    sceKernelWaitSema(sSpace, 1, NULL);
    sceKernelWaitSema(sMutex, 1, NULL);
    PACE_EVENT(PACE_AUDIO_SPACE_END, frames, sQueuedBlocks, 0, 0, 0);
    if ((sReservedBlock != NULL)'''),
    ],
}
