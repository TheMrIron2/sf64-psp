#define TRIAL_CONTROL PSP_AUDIO_ME_SHARED[10]
#define TRIAL_COPY PSP_AUDIO_ME_SHARED[11]
#define TRIAL_MIX PSP_AUDIO_ME_SHARED[12]
#define TRIAL_SERVICE PSP_AUDIO_ME_SHARED[13]
#define TRIAL_ADDRESS PSP_AUDIO_ME_SHARED[14]
#define TRIAL_SP PSP_AUDIO_ME_SHARED[15]

typedef struct {
    u32 before[16];
    PspAudioMixerState state;
    u32 after[16];
} MixerTrialLocal;

static u32 sTrialHashes[16] __attribute__((aligned(64), section(".uncached")));
#define TRIAL_HASHES ((volatile u32*)((uintptr_t)sTrialHashes | PSP_AUDIO_ME_UNCACHED))

static inline u32 mixer_trial_ticks(void) {
    u32 ticks;
    __asm__ volatile ("mfc0 %0, $9" : "=r"(ticks) :: "memory");
    return ticks;
}

static inline u32 mixer_trial_sp(void) {
    u32 sp;
    __asm__ volatile ("move %0, $sp" : "=r"(sp));
    return sp;
}

typedef u32 TrialWord __attribute__((may_alias));

static __attribute__((noinline, noclone)) void mixer_trial_copy(PspAudioMixerState* dst,
                                                               const PspAudioMixerState* src) {
    TrialWord* out = (TrialWord*)dst;
    const TrialWord* in = (const TrialWord*)src;

#pragma GCC unroll 8
    for (u32 i = 0; i < sizeof(*dst) / sizeof(*out); i++) {
        out[i] = in[i];
    }
}

static u32 mixer_trial_hash_word(u32 hash, u32 word) {
    return (hash ^ word) * 16777619u;
}

static u32 mixer_trial_hash_bytes(u32 hash, const void* address, u32 size) {
    const u8* data = address;
    for (u32 i = 0; i < size; i++) hash = mixer_trial_hash_word(hash, data[i]);
    return hash;
}

static u32 mixer_trial_hash_inputs(const Acmd* list, s32 count) {
    u32 hash = 2166136261u;
    for (s32 i = 0; i < count; i++) {
        u32 w0 = list[i].words.w0;
        u32 w1 = list[i].words.w1;
        u32 bytes;
        hash = mixer_trial_hash_word(hash, w0);
        switch (w0 >> 24) {
            case A_ADPCM:
            case A_RESAMPLE:
            case A_S8DEC:
            case A_SETLOOP:
                bytes = sizeof(ADPCM_STATE);
                break;
            case A_FILTER:
                bytes = ((w0 >> 16) & 0xFF) > A_INIT ? 8 * sizeof(s16) : sizeof(ADPCM_STATE);
                break;
            case A_LOADADPCM:
                bytes = w0 & 0xFFFFFF;
                break;
            case A_LOADBUFF:
                bytes = psp_audio_me_command_dma_size(w0);
                break;
            case A_SAVEBUFF:
                continue;
            default:
                hash = mixer_trial_hash_word(hash, w1);
                continue;
        }
        hash = mixer_trial_hash_bytes(hash, (const void*)(uintptr_t)w1, bytes);
    }
    return hash;
}

static void mixer_trial_hash_outputs(const Acmd* list, s32 count, const PspAudioMixerState* state) {
    u32 history = 2166136261u;
    u32 pcm = 0;
    for (s32 i = 0; i < count; i++) {
        u32 w0 = list[i].words.w0;
        const void* address = (const void*)(uintptr_t)list[i].words.w1;
        switch (w0 >> 24) {
            case A_ADPCM:
            case A_RESAMPLE:
            case A_S8DEC:
                history = mixer_trial_hash_bytes(history, address, sizeof(ADPCM_STATE));
                break;
            case A_FILTER:
                if (((w0 >> 16) & 0xFF) <= A_INIT) {
                    history = mixer_trial_hash_bytes(history, address, sizeof(ADPCM_STATE));
                }
                break;
            case A_SAVEBUFF:
                if (i == count - 1) {
                    pcm = mixer_trial_hash_bytes(2166136261u, address, psp_audio_me_command_dma_size(w0));
                } else {
                    history = mixer_trial_hash_bytes(history, address, psp_audio_me_command_dma_size(w0));
                }
                break;
        }
    }
    TRIAL_HASHES[2] = mixer_trial_hash_bytes(2166136261u, state, sizeof(*state));
    TRIAL_HASHES[3] = history;
    TRIAL_HASHES[4] = pcm;
}

static __attribute__((noinline, noclone)) s32 mixer_trial_execute(
    MixerTrialLocal* local, const Acmd* commands, s32 count, PspAudioEnvelope* envelope, u32 options) {
    PspAudioMixerState* shared = PspAudioMixer_GetStateAddress();
    PspAudioMixerState* state = shared;
    u32 copy = 0;
    s32 result;
    u32 started;

    if (options & MIXER_TRIAL_AUDIT) {
        TRIAL_HASHES[0] = mixer_trial_hash_inputs(commands, count);
        TRIAL_HASHES[1] = mixer_trial_hash_bytes(2166136261u, shared, sizeof(*shared));
    }
    if (local) {
        state = &local->state;
        started = mixer_trial_ticks();
        mixer_trial_copy(state, shared);
        copy = mixer_trial_ticks() - started;
    }
    started = mixer_trial_ticks();
    result = PspAudioMixer_ExecuteAt(state, commands, count, envelope);
    TRIAL_MIX = mixer_trial_ticks() - started;
    if (result == 0 && !PspAudioMixer_ValidateAt(state)) result = -3;
    if (local && result == 0) {
        if (local->before[15] != 0x6ab63e95 || local->after[0] != 0x9549c16a) {
            result = -3;
        } else {
            started = mixer_trial_ticks();
            mixer_trial_copy(shared, state);
            copy += mixer_trial_ticks() - started;
        }
    }
    if ((options & MIXER_TRIAL_AUDIT) && result == 0) {
        mixer_trial_hash_outputs(commands, count, shared);
    }
    TRIAL_COPY = copy;
    TRIAL_ADDRESS = local ? (u32)(uintptr_t)state : 0;
    TRIAL_SP = mixer_trial_sp();
    return result;
}
