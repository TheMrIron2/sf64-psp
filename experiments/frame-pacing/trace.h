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
    PACE_DRAW_GENERATION,
    PACE_TITANIA_PROGRESS,
    PACE_TITANIA_AUDIO,
    PACE_TITANIA_OBJECT_SOURCES,
    PACE_TITANIA_ME_FAULT,
    PACE_TITANIA_PCM,
    PACE_TITANIA_FIGHTER,
    PACE_GE_ACTOR,
    PACE_GE_ACTOR_STATE,
    PACE_GE_ACTOR_PHASES,
    PACE_GE_ACTOR_DRAWS,
    PACE_RETAINED_REPLAY,
    PACE_SPIKE,
};

enum {
    PACE_SEED_CLOCK_RNG = 1u << 15,
    PACE_RETAINED_REPLAY_ENABLE = 1u << 22,
    PACE_RETAINED_REPLAY_IMAGES = 1u << 23,
    PACE_CLOCK_222 = 1u << 24,
    PACE_RETAINED_REPLAY_MIDPOINT = 1u << 25,
    PACE_DIRECT_VI = 1u << 27,
    PACE_COARSE_GE = 1u << 28,
    PACE_IMMEDIATE = 1u << 29,
    PACE_TIMING_ONLY = 1u << 30,
    PACE_CPU_OVERLAY = 1u << 31,
};

extern volatile int gPaceActive;
extern volatile int gPaceVsync;
extern volatile int gPaceDirectVi;
extern unsigned gPaceGeBatch;
void Pace_PostGraphicsVi(void);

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
int Pace_TitaniaFixture(void);
int Pace_TitaniaAudit(void);
int Pace_TitaniaCaptureEnding(void);
int Pace_TitaniaFighterEnabled(void);
unsigned Pace_ActorOptions(void);
unsigned Pace_GeReplay(void);
extern volatile unsigned gPaceTitaniaRuns;

#endif
