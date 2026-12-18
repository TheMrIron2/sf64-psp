static u32 sResidentStorage[16] __attribute__((aligned(64), section(".uncached")));
#define RESIDENT_SHARED ((volatile u32*)((uintptr_t)sResidentStorage | PSP_AUDIO_ME_UNCACHED))
#define RESIDENT_STALE RESIDENT_SHARED[0]
#define RESIDENT_IMPORTS RESIDENT_SHARED[1]
#define RESIDENT_EXPORTS RESIDENT_SHARED[2]
#define RESIDENT_REQUEST RESIDENT_SHARED[3]
#define RESIDENT_ACK RESIDENT_SHARED[4]
#define RESIDENT_IMPORT_TICKS RESIDENT_SHARED[5]
#define RESIDENT_EXPORT_TICKS RESIDENT_SHARED[6]

static inline void mixer_resident_sync(void) {
    __asm__ volatile ("sync" ::: "memory");
}

void MixerResident_Stats(unsigned* out) {
    for (unsigned i = 0; i < 7; i++) out[i] = RESIDENT_SHARED[i];
}

static int mixer_resident_guards(const MixerTrialLocal* arena) {
    return arena->before[15] == 0x6ab63e95 && arena->after[0] == 0x9549c16a;
}

static u32 mixer_resident_import(MixerTrialLocal* arena) {
    u32 start = mixer_trial_ticks();
    mixer_trial_copy(&arena->state, PspAudioMixer_GetStateAddress());
    u32 elapsed = mixer_trial_ticks() - start;
    RESIDENT_IMPORT_TICKS += elapsed;
    RESIDENT_IMPORTS++;
    RESIDENT_STALE = 1;
    mixer_resident_sync();
    return elapsed;
}

static void mixer_resident_export(MixerTrialLocal* arena) {
    PspAudioMixerState* shared = PspAudioMixer_GetStateAddress();
    u32 ticket = RESIDENT_REQUEST;
    if (!mixer_resident_guards(arena) || !PspAudioMixer_ValidateAt(&arena->state)) {
        sMeResult = -3;
    } else {
        u32 start = mixer_trial_ticks();
        mixer_trial_copy(shared, &arena->state);
        psp_audio_me_writeback_range_me(shared, sizeof(*shared));
        mixer_resident_sync();
        RESIDENT_EXPORT_TICKS += mixer_trial_ticks() - start;
        RESIDENT_EXPORTS++;
        RESIDENT_STALE = 0;
        sMeResult = 0;
    }
    mixer_resident_sync();
    RESIDENT_ACK = ticket;
    mixer_resident_sync();
    sMeState = PSP_AUDIO_ME_IDLE;
    mixer_resident_sync();
}
