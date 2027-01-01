#include <pspkernel.h>
#include <malloc.h>
#include "src/psp/audio_pcm.h"
#include "src/psp/audio_mixer.h"

extern const unsigned char audio_table_ROM_START[];
extern const unsigned char audio_bank_ROM_START[];

typedef struct {
    unsigned offset;
    unsigned end;
    unsigned book;
    unsigned short bookBytes;
    unsigned short tiers;
} PcmEntry;

static const PcmEntry entries[] = {
#include "audio_pcm.inc"
    { 0 }
};
static const short* samples[sizeof(entries) / sizeof(*entries)];
static unsigned count;

static unsigned pcm_bytes(const PcmEntry* entry) {
    return ((entry->end + 15) / 16 + 1) * 32;
}

void PspAudioPcm_Init(void) {
    static const unsigned budgets[] = { 128, 256, 512, 1024, 2048, 4096, 6144 };
    unsigned used, i, tier;
    unsigned char* pool;
    int bit;

    if (count || !entries[0].end) return;
    for (bit = sizeof(budgets) / sizeof(*budgets) - 1; bit >= 0; --bit) {
        unsigned reserve = budgets[bit] > 1024 ? 12288 : 4096;
        void* probe;
        tier = 1u << bit;
        used = 0;
        for (i = 0; entries[i].end; ++i) {
            if (entries[i].tiers & tier) used += pcm_bytes(&entries[i]);
        }
        if (!used || used > budgets[bit] * 1024) continue;
        pool = memalign(64, (used + 63) & ~63u);
        if (!pool) continue;
#if PSP_AUDIO_ME_MIST
        // keep pcm in memory accessible to the firmware media engine
        if ((unsigned) pool + used > 0x0a000000u) {
            free(pool);
            continue;
        }
#endif
        // Test contiguous headroom with the real allocation still held
        probe = malloc(reserve * 1024);
        if (probe) {
            free(probe);
            break;
        }
        free(pool);
    }
    if (bit < 0) return;

    used = 0;
    for (i = 0; entries[i].end; ++i) {
        const PcmEntry* e = &entries[i];
        short* dst = (short*)(pool + used);
        if (!(e->tiers & tier)) continue;
        samples[i] = dst;
        PspAudioMixer_Predecode(dst, audio_table_ROM_START + e->offset, (e->end + 15) / 16,
                                 (const short*)(audio_bank_ROM_START + e->book), e->bookBytes);
        used += pcm_bytes(e);
    }
    // Publish once before boot and keep the pool immutable for the worker lifetime
    sceKernelDcacheWritebackRange(pool, (used + 63) & ~63u);
    count = i;
}

const short* PspAudioPcm_Find(unsigned offset, unsigned end) {
    unsigned first = 0, last = count;

    while (first < last) {
        unsigned i = (first + last) / 2;
        if (entries[i].offset < offset) {
            first = i + 1;
        } else if (entries[i].offset > offset) {
            last = i;
        } else {
            return entries[i].end == end ? samples[i] : NULL;
        }
    }
    return NULL;
}
