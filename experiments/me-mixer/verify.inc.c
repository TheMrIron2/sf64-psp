enum { TRIAL_SNAPSHOT_BYTES = 64 * 1024 };

static u8 sTrialOriginal[TRIAL_SNAPSHOT_BYTES] __attribute__((aligned(64)));
static u8 sTrialExpected[TRIAL_SNAPSHOT_BYTES] __attribute__((aligned(64)));
static PspAudioMixerState sTrialInitialState __attribute__((aligned(64)));
static PspAudioMixerState sTrialExpectedState __attribute__((aligned(64)));

static u32 mixer_trial_output_bytes(Acmd command) {
    u32 w0 = command.words.w0;
    switch (w0 >> 24) {
        case A_ADPCM:
        case A_RESAMPLE:
        case A_S8DEC:
            return sizeof(ADPCM_STATE);
        case A_FILTER:
            return ((w0 >> 16) & 0xFF) <= A_INIT ? sizeof(ADPCM_STATE) : 0;
        case A_SAVEBUFF:
            return psp_audio_me_command_dma_size(w0);
        default:
            return 0;
    }
}

static int mixer_trial_equal(const void* left, const void* right, u32 bytes) {
    const u8* a = left;
    const u8* b = right;
    for (u32 i = 0; i < bytes; i++) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

// Every snapshot is taken before any range is restored
static u32 mixer_trial_snapshot(const Acmd* list, s32 count, u8* save, int restore) {
    u32 used = 0;
    for (s32 i = 0; i < count; i++) {
        u32 bytes = mixer_trial_output_bytes(list[i]);
        if (bytes == 0) continue;
        if (bytes > TRIAL_SNAPSHOT_BYTES - used) return 0;
        void* address = (void*)(uintptr_t) list[i].words.w1;
        if (restore) meCoreMemcpy(address, save + used, bytes);
        else meCoreMemcpy(save + used, address, bytes);
        used += bytes;
    }
    return used;
}

static u32 mixer_trial_verify_outputs(const Acmd* list, s32 count) {
    u32 used = 0;
    u32 errors = 0;
    for (s32 i = 0; i < count; i++) {
        u32 bytes = mixer_trial_output_bytes(list[i]);
        if (bytes == 0) continue;
        const void* address = (const void*)(uintptr_t) list[i].words.w1;
        errors += !mixer_trial_equal(address, sTrialExpected + used, bytes);
        used += bytes;
    }
    return errors;
}

static __attribute__((noinline, noclone)) s32 mixer_trial_verify(
    MixerTrialLocal* arena, const Acmd* commands, s32 count, PspAudioEnvelope* envelope) {
    PspAudioMixerState* state = PspAudioMixer_GetStateAddress();
    u32 bytes;
    u32 groups;
    u32 voices;
    u32 differences;

    TRIAL_HASHES[0] = 0;
    TRIAL_HASHES[1] = 0;
    TRIAL_HASHES[2] = 0;
    TRIAL_HASHES[3] = 0;
    TRIAL_HASHES[4] = 0;
    if (!arena || !envelope || envelope->failure || envelope->count) return -3;
    bytes = mixer_trial_snapshot(commands, count, sTrialOriginal, 0);
    if (!bytes) return -3;
    TRIAL_HASHES[0] = bytes;
    mixer_trial_copy(&sTrialInitialState, state);

    if (mixer_trial_execute(NULL, commands, count, envelope, 0) || envelope->failure || envelope->count) return -3;
    groups = envelope->groups;
    voices = envelope->voices;
    TRIAL_HASHES[2] = groups;
    TRIAL_HASHES[3] = voices;
    if (mixer_trial_snapshot(commands, count, sTrialExpected, 0) != bytes) return -3;
    mixer_trial_copy(&sTrialExpectedState, state);

    mixer_trial_snapshot(commands, count, sTrialOriginal, 1);
    mixer_trial_copy(state, &sTrialInitialState);
    envelope->groups = 0;
    envelope->voices = 0;
    if (mixer_trial_execute(arena, commands, count, envelope, 0) || envelope->failure || envelope->count) return -3;
    differences = mixer_trial_verify_outputs(commands, count);
    differences += !mixer_trial_equal(state, &sTrialExpectedState, sizeof(*state));
    differences += envelope->groups != groups || envelope->voices != voices;
    TRIAL_HASHES[1] = differences;
    TRIAL_HASHES[4] = 1;
    return differences ? -3 : 0;
}
