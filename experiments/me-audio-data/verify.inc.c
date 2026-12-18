static AudioTrialMap sTrialShadowMap __attribute__((aligned(64)));
static u32 sTrialRingShadow[32 * 1024 / sizeof(u32)] __attribute__((aligned(64)));

static const AudioTrialMap* audio_data_shadow(const AudioTrialMap* map) {
    if (map->size > sizeof(sTrialRingShadow)) return NULL;
    sTrialShadowMap.poolBase = map->poolBase;
    sTrialShadowMap.poolEnd = map->poolEnd;
    sTrialShadowMap.count = map->count;
    sTrialShadowMap.writable = 1;
    u32 start = map->spans[0].local;
    for (u32 i = 0; i < map->count; i++) {
        u32 offset = map->spans[i].local - start;
        u32 shadow = (u32)(uintptr_t)sTrialRingShadow + offset;
        audio_data_copy((void*)shadow, (const void*)map->spans[i].local, map->spans[i].length);
        sTrialShadowMap.spans[i].ddr = map->spans[i].ddr;
        sTrialShadowMap.spans[i].length = map->spans[i].length;
        sTrialShadowMap.spans[i].local = shadow;
    }
    return &sTrialShadowMap;
}

static __attribute__((noinline, noclone)) s32 audio_data_verify(
    MixerTrialLocal* arena, const Acmd* commands, s32 count, PspAudioEnvelope* envelope,
    const AudioTrialMap* map) {
    const AudioTrialMap* shadow = NULL;
    u32 bytes;
    u32 groups;
    u32 voices;
    u32 differences;

    for (u32 i = 0; i < 5; i++) TRIAL_HASHES[i] = 0;
    if (!arena || !map || !envelope || envelope->failure || envelope->count) return -3;
    bytes = mixer_trial_snapshot(commands, count, sTrialOriginal, 0);
    if (!bytes) return -3;
    TRIAL_HASHES[0] = bytes;
    mixer_trial_copy(&sTrialExpectedState, &arena->state);
    if (map->writable) {
        shadow = audio_data_shadow(map);
        if (!shadow) return -3;
    }

    if (mixer_trial_execute(&sTrialExpectedState, NULL, commands, count, envelope, 0, shadow) ||
        envelope->failure || envelope->count) return -3;
    groups = envelope->groups;
    voices = envelope->voices;
    TRIAL_HASHES[2] = groups;
    TRIAL_HASHES[3] = voices;
    if (mixer_trial_snapshot(commands, count, sTrialExpected, 0) != bytes) return -3;

    mixer_trial_snapshot(commands, count, sTrialOriginal, 1);
    envelope->groups = 0;
    envelope->voices = 0;
    if (mixer_trial_execute(NULL, arena, commands, count, envelope, MIXER_TRIAL_RESIDENT, map) ||
        envelope->failure || envelope->count) return -3;
    differences = mixer_trial_verify_outputs(commands, count);
    differences += !mixer_trial_equal(&arena->state, &sTrialExpectedState, sizeof(arena->state));
    differences += envelope->groups != groups || envelope->voices != voices;
    if (shadow) {
        for (u32 i = 0; i < map->count; i++) {
            differences += !audio_data_equal((const void*)map->spans[i].local,
                                             (const void*)shadow->spans[i].local, map->spans[i].length);
        }
    }
    for (s32 i = 0; i < count; i++) {
        u32 opcode = commands[i].words.w0 >> 24;
        if (opcode != A_LOADBUFF && opcode != A_SAVEBUFF) continue;
        u32 address = commands[i].words.w1;
        u32 size = psp_audio_me_command_dma_size(commands[i].words.w0);
        if (AudioTrial_Resolve(map, address, size, opcode == A_SAVEBUFF) != (void*)address) {
            if (opcode == A_LOADBUFF) DATA.auditedReads++;
            else DATA.auditedWrites++;
        }
    }
    TRIAL_HASHES[1] = differences;
    TRIAL_HASHES[4] = 1;
    return differences ? -3 : 0;
}
