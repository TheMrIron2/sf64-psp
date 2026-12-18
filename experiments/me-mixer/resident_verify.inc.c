static __attribute__((noinline, noclone)) s32 mixer_resident_verify(
    MixerTrialLocal* arena, const Acmd* commands, s32 count, PspAudioEnvelope* envelope) {
    u32 bytes;
    u32 groups;
    u32 voices;
    u32 differences;

    for (u32 i = 0; i < 5; i++) TRIAL_HASHES[i] = 0;
    if (!arena || !envelope || envelope->failure || envelope->count) return -3;
    bytes = mixer_trial_snapshot(commands, count, sTrialOriginal, 0);
    if (!bytes) return -3;
    TRIAL_HASHES[0] = bytes;
    mixer_trial_copy(&sTrialExpectedState, &arena->state);

    if (mixer_trial_execute(&sTrialExpectedState, NULL, commands, count, envelope, 0) ||
        envelope->failure || envelope->count) return -3;
    groups = envelope->groups;
    voices = envelope->voices;
    TRIAL_HASHES[2] = groups;
    TRIAL_HASHES[3] = voices;
    if (mixer_trial_snapshot(commands, count, sTrialExpected, 0) != bytes) return -3;

    mixer_trial_snapshot(commands, count, sTrialOriginal, 1);
    envelope->groups = 0;
    envelope->voices = 0;
    if (mixer_trial_execute(NULL, arena, commands, count, envelope, MIXER_TRIAL_RESIDENT) ||
        envelope->failure || envelope->count) return -3;
    differences = mixer_trial_verify_outputs(commands, count);
    differences += !mixer_trial_equal(&arena->state, &sTrialExpectedState, sizeof(arena->state));
    differences += envelope->groups != groups || envelope->voices != voices;
    TRIAL_HASHES[1] = differences;
    TRIAL_HASHES[4] = 1;
    return differences ? -3 : 0;
}
