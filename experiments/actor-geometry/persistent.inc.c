#include "experiments/actor-geometry/persistent.h"

#define ACTOR_DECLARATION(name) extern Gfx name[];
#include "actor-trial-assets.inc"
#undef ACTOR_DECLARATION

static const Gfx* const sActorTrialSources[] = {
#define ACTOR_DECLARATION(name) name,
#include "actor-trial-assets.inc"
#undef ACTOR_DECLARATION
};

typedef struct {
    unsigned calls, native, restored, bounds, spans, materials, textures, total;
    unsigned phase[ACTOR_PHASE_COUNT];
} ActorTrialStats;

static ActorTrialStats sActorTrialStats[ARRAY_COUNT(sActorTrialSources)];
static ActorTrialStats* sActorTrialCurrent;
static unsigned sActorTrialStart;

static int ActorTrial_Track(const Gfx* child) {
    if (!gPaceActive) return 0;
    for (unsigned i = 0; i < ARRAY_COUNT(sActorTrialSources); i++) {
        if (sActorTrialSources[i] != child) continue;
        sActorTrialCurrent = &sActorTrialStats[i];
        sActorTrialStart = sceKernelGetSystemTimeLow();
        return 1;
    }
    return 0;
}

static void ActorTrial_Close(void) {
    sActorTrialCurrent->total += sceKernelGetSystemTimeLow() - sActorTrialStart;
    sActorTrialCurrent->calls++;
    sActorTrialCurrent = NULL;
}

static int ActorTrial_Enabled(const Gfx* child) {
    for (unsigned i = 0; i < ARRAY_COUNT(sActorTrialSources); i++) {
        if (sActorTrialSources[i] == child) return (Pace_ActorOptions() >> (16 + i)) & 1;
    }
    return 1;
}

unsigned ActorTrial_Clock(void) {
    return sActorTrialCurrent && sActorAuditActive ? sceKernelGetSystemTimeLow() : 0;
}

void ActorTrial_Time(unsigned phase, unsigned start) {
    if (start) sActorTrialCurrent->phase[phase] += sceKernelGetSystemTimeLow() - start;
}

static void ActorTrial_Record(void) {
    for (unsigned i = 0; i < ARRAY_COUNT(sActorTrialSources); i++) {
        const ActorTrialStats* row = &sActorTrialStats[i];

        if (!row->calls) continue;
        PACE_EVENT(PACE_GE_ACTOR, i, row->calls, row->native, row->restored, row->total);
        PACE_EVENT(PACE_GE_ACTOR_STATE, i, row->bounds, row->spans, row->materials, row->textures);
        if (!sActorAuditActive) continue;
        PACE_EVENT(PACE_GE_ACTOR_PHASES, i, row->phase[ACTOR_MATERIAL], row->phase[ACTOR_TEXTURE],
                   row->phase[ACTOR_DRAIN], row->phase[ACTOR_RESTORE]);
        PACE_EVENT(PACE_GE_ACTOR_DRAWS, i, row->phase[ACTOR_GU_STATE], row->phase[ACTOR_GU_DRAW],
                   row->phase[ACTOR_INSTANCE], 0);
    }
}
