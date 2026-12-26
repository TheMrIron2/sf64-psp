#ifndef PSP_ACTOR_PERSISTENT_TRIAL_H
#define PSP_ACTOR_PERSISTENT_TRIAL_H

enum {
    ACTOR_MATERIAL, ACTOR_TEXTURE, ACTOR_DRAIN, ACTOR_RESTORE,
    ACTOR_GU_STATE, ACTOR_GU_DRAW, ACTOR_INSTANCE, ACTOR_PHASE_COUNT
};

unsigned ActorTrial_Clock(void);
void ActorTrial_Time(unsigned phase, unsigned start);

#endif
