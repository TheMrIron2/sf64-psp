#ifndef PSP_AUDIO_DATA_TRIAL_H
#define PSP_AUDIO_DATA_TRIAL_H

enum {
    AUDIO_TRIAL_CENSUS = 1u << 17,
    AUDIO_TRIAL_PCM = 1u << 18,
    AUDIO_TRIAL_REVERB = 1u << 19,
    AUDIO_TRIAL_LOOKUP = 1u << 20,
    AUDIO_TRIAL_IMMUTABLE = 1u << 21,
    AUDIO_TRIAL_ARENA_BYTES = 128 * 1024,
    AUDIO_TRIAL_MAX_SPANS = 32,
    AUDIO_TRIAL_MAX_PAGES = 1536,
    AUDIO_TRIAL_PAGE_SHIFT = 12,
};

typedef struct {
    unsigned address;
    unsigned bytes;
    unsigned offset;
} AudioTrialSpan;

typedef struct {
    unsigned poolBase;
    unsigned poolEnd;
    unsigned size;
    unsigned count;
    unsigned writable;
    struct {
        unsigned ddr;
        unsigned length;
        unsigned local;
    } spans[AUDIO_TRIAL_MAX_SPANS];
    unsigned char page[AUDIO_TRIAL_MAX_PAGES];
} AudioTrialMap;

int AudioTrial_PcmEntry(unsigned offset, AudioTrialSpan* span);
void AudioTrial_PcmBounds(unsigned* base, unsigned* end);
void AudioTrial_CountPcm(const void* commands, int count);
void AudioTrial_SaveCensus(void);
int AudioTrial_BeforeHeapReset(void);
void AudioTrial_ReverbRanges(unsigned* count, AudioTrialSpan* spans);
void AudioTrial_SaveData(void);

static inline void* AudioTrial_Resolve(const AudioTrialMap* map, unsigned address, unsigned bytes, int write) {
    unsigned first = 0;
    if (!map || !bytes || address < map->poolBase || address >= map->poolEnd) return (void*)address;
    if (!map->writable) {
        if (write) return (void*)address;
        first = map->page[(address - map->poolBase) >> AUDIO_TRIAL_PAGE_SHIFT];
        if (!first) return (void*)address;
        first--;
    }
    for (unsigned i = first; i < map->count && map->spans[i].ddr <= address; i++) {
        unsigned offset = address - map->spans[i].ddr;
        unsigned length = map->spans[i].length;
        if (offset < length && bytes <= length - offset) return (void*)(map->spans[i].local + offset);
    }
    return (void*)address;
}

static inline int AudioTrial_ReverbOverlap(const AudioTrialMap* map, unsigned address, unsigned bytes) {
    if (!map || !map->writable || !bytes || address >= map->poolEnd || address + bytes <= map->poolBase) return 0;
    for (unsigned i = 0; i < map->count; i++) {
        unsigned begin = map->spans[i].ddr;
        if (address < begin + map->spans[i].length && begin < address + bytes) return 1;
    }
    return 0;
}

static inline int AudioTrial_ImmutableSpan(unsigned base, unsigned end, unsigned address, unsigned bytes) {
    return address >= base && address < end && bytes <= end - address;
}

#endif
