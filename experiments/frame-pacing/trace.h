#ifndef PSP_PACING_TRACE_H
#define PSP_PACING_TRACE_H

unsigned int sceKernelGetSystemTimeLow(void);

enum {
    PACE_VBLANK = 1,
    PACE_WAKE,
    PACE_SIM_BEGIN,
    PACE_SIM_END,
    PACE_CONTROLLER_BEGIN,
    PACE_CONTROLLER_END,
    PACE_TASK_WAIT_BEGIN,
    PACE_TASK_WAIT_END,
    PACE_INTERPOLATION,
    PACE_DISPATCH,
    PACE_RENDER_BEGIN,
    PACE_FRONTEND_END,
    PACE_GE_WAIT_BEGIN,
    PACE_GE_WAIT_END,
    PACE_SWAP_BEGIN,
    PACE_SWAP_END,
    PACE_RENDER_END,
    PACE_WAKE_END,
    PACE_AUDIO_UPDATE_BEGIN,
    PACE_AUDIO_UPDATE_END,
    PACE_AUDIO_TASK_BEGIN,
    PACE_AUDIO_TASK_END,
    PACE_ME_WAIT_BEGIN,
    PACE_ME_WAIT_END,
    PACE_AUDIO_SPACE_BEGIN,
    PACE_AUDIO_SPACE_END,
    PACE_ACQUIRE_BEGIN,
    PACE_ACQUIRE_END,
    PACE_GE_PUBLISH = 39,
    PACE_GE_PRODUCER,
    PACE_GE_TERRAIN,
    PACE_GE_ADMIT,
    PACE_GE_INPUTS,
    PACE_GE_SIGNATURE,
    PACE_GE_SCENE,
};

extern volatile int gPaceActive;
extern volatile int gPaceVsync;
int Pace_AcquireDrawBuffer(void);

#define PACE_EVENT(event, a, b, c, d, e) \
    do { \
        if (gPaceActive) Pace_Record(sceKernelGetSystemTimeLow(), event, a, b, c, d, e); \
    } while (0)

void Pace_Record(unsigned at, unsigned event, unsigned a, unsigned b, unsigned c, unsigned d, unsigned e);
void Pace_ObserveVblank(unsigned nextLocalVi);
void Pace_Swap(unsigned event, unsigned drawOffset);
int Pace_BootLevel(void);
void Pace_Boundary(void);
int Pace_RefillShields(void);
void Pace_GeDispatch(unsigned tick, unsigned replay, unsigned signature);
int Pace_GeSteering(void);
extern volatile unsigned gPaceTitaniaRuns;

#endif
