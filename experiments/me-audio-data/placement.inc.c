enum { AUDIO_TRIAL_GUARD = 0x614ab591, AUDIO_TRIAL_REVERB_RANGES = 4 };

typedef struct {
    u32 before[16];
    u32 payload[AUDIO_TRIAL_ARENA_BYTES / sizeof(u32)];
    u32 after[16];
    AudioTrialMap map;
} AudioTrialArena;

typedef struct {
    AudioTrialSpan rings[AUDIO_TRIAL_REVERB_RANGES];
    u32 ringCount;
    u32 address;
    u32 checked;
    u32 pcmBytes;
    u32 pcmSamples;
    u32 pcmFills;
    u32 pcmTicks;
    u32 reverbBytes;
    u32 reverbImports;
    u32 reverbExports;
    u32 reverbStale;
    u32 errors;
    u32 auditedReads;
    u32 auditedWrites;
} AudioTrialShared;

static AudioTrialShared sAudioTrialShared __attribute__((aligned(64), section(".uncached")));
#define DATA (*(volatile AudioTrialShared*)((uintptr_t)&sAudioTrialShared | PSP_AUDIO_ME_UNCACHED))

static unsigned sAudioTrialCpuRingCount;
static AudioTrialSpan sAudioTrialCpuRings[AUDIO_TRIAL_REVERB_RANGES];

static const u32 sPcmPlan[] = {
#include "pcm-plan.inc"
    ~0u,
};

static int audio_data_equal(const void* a, const void* b, u32 bytes) {
    const TrialWord* left = a;
    const TrialWord* right = b;
    for (u32 i = 0; i < bytes / sizeof(*left); i++) {
        if (left[i] != right[i]) return 0;
    }
    return 1;
}

static __attribute__((noinline, noclone)) void audio_data_copy(void* a, const void* b, u32 bytes) {
    TrialWord* dst = a;
    const TrialWord* src = b;
#pragma GCC unroll 8
    for (u32 i = 0; i < bytes / sizeof(*dst); i++) dst[i] = src[i];
}

static int audio_data_guards(const AudioTrialArena* arena) {
    return arena->before[15] == AUDIO_TRIAL_GUARD && arena->after[0] == ~((u32)AUDIO_TRIAL_GUARD);
}

static int audio_data_check_arena(AudioTrialArena* arena) {
    u32 address = (u32)(uintptr_t)arena;
    if (address < 0x803d8000 || address + sizeof(*arena) > 0x80400000) return 0;
    u32 words = sizeof(arena->payload) / sizeof(*arena->payload);
    volatile u32* data = arena->payload;
    arena->before[15] = AUDIO_TRIAL_GUARD;
    arena->after[0] = ~((u32)AUDIO_TRIAL_GUARD);
    for (u32 i = 0; i < words; i++) data[i] = i ^ AUDIO_TRIAL_GUARD;

    meLibDcacheWritebackInvalidateRange(address, 128 + sizeof(arena->payload));
    mixer_resident_sync();
    volatile u32* uncached = (volatile u32*)((u32)(uintptr_t)data | UNCACHED_KERNEL_MASK);
    for (u32 i = 0; i < words; i++) {
        if (uncached[i] != (i ^ AUDIO_TRIAL_GUARD)) return 0;
        uncached[i] = ~(i ^ AUDIO_TRIAL_GUARD);
    }
    mixer_resident_sync();
    meLibDcacheInvalidateRange((u32)(uintptr_t)data, sizeof(arena->payload));
    for (u32 i = 0; i < words; i++) {
        if (data[i] != ~(i ^ AUDIO_TRIAL_GUARD)) return 0;
    }
    if (!audio_data_guards(arena)) return 0;
    arena->map.count = 0;
    DATA.address = address;
    DATA.checked = 1;
    return 1;
}

static int audio_data_add(AudioTrialArena* arena, AudioTrialSpan span) {
    AudioTrialMap* map = &arena->map;
    if (!span.address || !span.bytes || (span.address & 3) || (span.bytes & 3) ||
        span.bytes > AUDIO_TRIAL_ARENA_BYTES - map->size || map->count >= AUDIO_TRIAL_MAX_SPANS ||
        (map->count && span.address < map->spans[map->count-1].ddr + map->spans[map->count-1].length)) return 0;
    u32 local = (u32)(uintptr_t)arena->payload + map->size;
    const void* src = (const void*)span.address;
    if (map->writable) psp_audio_me_invalidate_range_me(src, span.bytes);
    audio_data_copy((void*)local, src, span.bytes);
    if (!audio_data_equal((const void*)local, src, span.bytes)) return 0;
    u32 slot = map->count++;
    map->spans[slot].ddr = span.address;
    map->spans[slot].length = span.bytes;
    map->spans[slot].local = local;
    map->size += (span.bytes + 63) & ~63u;
    return 1;
}

static int audio_data_fill_pcm(AudioTrialArena* arena) {
    AudioTrialMap* map = &arena->map;
    u32 start = mixer_trial_ticks();
    map->size = 0;
    map->writable = 0;
    AudioTrial_PcmBounds(&map->poolBase, &map->poolEnd);
    if (!map->poolBase || map->poolEnd - map->poolBase > (AUDIO_TRIAL_MAX_PAGES << AUDIO_TRIAL_PAGE_SHIFT)) return 0;
    for (u32 i = 0; i < AUDIO_TRIAL_MAX_PAGES; i++) map->page[i] = 0;
    for (u32 i = 0; sPcmPlan[i] != ~0u; i++) {
        AudioTrialSpan span;
        if (!AudioTrial_PcmEntry(sPcmPlan[i], &span) || span.address < map->poolBase ||
            span.address >= map->poolEnd || span.bytes > map->poolEnd - span.address ||
            !audio_data_add(arena, span)) return 0;
        u32 first = (span.address - map->poolBase) >> AUDIO_TRIAL_PAGE_SHIFT;
        u32 last = (span.address - map->poolBase + span.bytes - 1) >> AUDIO_TRIAL_PAGE_SHIFT;
        for (u32 page = first; page <= last; page++) {
            if (!map->page[page]) map->page[page] = map->count;
        }
    }
    if (!map->count || !audio_data_guards(arena)) return 0;
    DATA.pcmTicks = mixer_trial_ticks() - start;
    DATA.pcmBytes = map->size;
    DATA.pcmSamples = map->count;
    DATA.pcmFills++;
    return 1;
}

static int audio_data_fill_reverb(AudioTrialArena* arena) {
    AudioTrialMap* map = &arena->map;
    u32 count = DATA.ringCount;
    if (count != AUDIO_TRIAL_REVERB_RANGES) return 0;
    map->size = 0;
    map->writable = 1;
    map->poolBase = DATA.rings[0].address;
    for (u32 i = 0; i < count; i++) {
        AudioTrialSpan span = DATA.rings[i];
        if (!audio_data_add(arena, span)) return 0;
        map->poolEnd = span.address + span.bytes;
    }
    if (!audio_data_guards(arena)) return 0;
    DATA.reverbBytes = map->size;
    DATA.reverbImports++;
    DATA.reverbStale = 1;
    mixer_resident_sync();
    return 1;
}

static const AudioTrialMap* audio_data_acquire(AudioTrialArena* arena, u32 options) {
    if (!arena || !(options & (AUDIO_TRIAL_PCM | AUDIO_TRIAL_REVERB))) return NULL;
    if (!arena->map.count) {
        if (options & AUDIO_TRIAL_PCM) {
            if (!audio_data_fill_pcm(arena)) DATA.errors++;
        } else if (DATA.ringCount && !audio_data_fill_reverb(arena)) {
            DATA.errors++;
        }
    }
    if (DATA.errors || !arena->map.count) return NULL;
    return &arena->map;
}

static int audio_data_export(AudioTrialArena* arena) {
    if (!DATA.reverbStale) return 1;
    if (!arena || !audio_data_guards(arena) || !arena->map.writable) return 0;
    AudioTrialMap* map = &arena->map;
    for (u32 i = 0; i < map->count; i++) {
        void* ddr = (void*)map->spans[i].ddr;
        audio_data_copy(ddr, (const void*)map->spans[i].local, map->spans[i].length);
        psp_audio_me_writeback_range_me(ddr, map->spans[i].length);
    }
    mixer_resident_sync();
    DATA.reverbExports++;
    DATA.reverbStale = 0;
    map->count = 0;
    return 1;
}

static void audio_data_prepare_cpu(u32 options) {
    if (!(options & AUDIO_TRIAL_REVERB) || sAudioTrialCpuRingCount) return;
    AudioTrial_ReverbRanges(&sAudioTrialCpuRingCount, sAudioTrialCpuRings);
    for (u32 i = 0; i < sAudioTrialCpuRingCount; i++) {
        const AudioTrialSpan* span = &sAudioTrialCpuRings[i];
        psp_audio_me_writeback_range_cpu((const void*)span->address, span->bytes);
        DATA.rings[i] = *span;
    }
    mixer_resident_sync();
    DATA.ringCount = sAudioTrialCpuRingCount;
    mixer_resident_sync();
}

static void audio_data_release_cpu(void) {
    for (u32 i = 0; i < sAudioTrialCpuRingCount; i++) {
        const AudioTrialSpan* span = &sAudioTrialCpuRings[i];
        psp_audio_me_invalidate_range_cpu((const void*)span->address, span->bytes);
    }
    sAudioTrialCpuRingCount = 0;
    DATA.ringCount = 0;
    mixer_resident_sync();
}

int AudioTrial_BeforeHeapReset(void) {
    return !sAudioTrialCpuRingCount || PspAudioMe_SetAsync(0);
}

void AudioTrial_SaveData(void) {
    FILE* file = fopen("host0:/audio-data.done", "w");
    if (file) {
        fprintf(file, "arena=%08x\nchecked=%u\npcm_bytes=%u\npcm_samples=%u\npcm_fills=%u\npcm_ticks=%u\n"
                      "reverb_bytes=%u\nreverb_imports=%u\nreverb_exports=%u\nreverb_stale=%u\n"
                      "audited_reads=%u\naudited_writes=%u\nerrors=%u\ncomplete=1\n",
                DATA.address, DATA.checked, DATA.pcmBytes, DATA.pcmSamples, DATA.pcmFills, DATA.pcmTicks,
                DATA.reverbBytes, DATA.reverbImports, DATA.reverbExports, DATA.reverbStale,
                DATA.auditedReads, DATA.auditedWrites, DATA.errors);
        fclose(file);
    }
}
