#include <pspkernel.h>
#include <malloc.h>
#include <stdio.h>
#include "src/psp/audio_pcm.h"
#include "src/psp/settings_path.h"

typedef struct {
    unsigned offset;
    unsigned end;
    unsigned bytes;
    unsigned hash;
} PcmEntry;

enum { Capacity = 192, KiB = 1024 };
static PcmEntry entries[Capacity];
static const short* samples[Capacity];
static unsigned count;

static unsigned checksum(const unsigned* p, unsigned bytes) {
    unsigned hash = 2166136261u;
    while (bytes) {
        hash = (hash ^ *p++) * 16777619u;
        bytes -= 4;
    }
    return hash;
}

static unsigned select_budget(void) {
    // Leave space for campaign allocations and future graphics work
    static const unsigned budgets[] = { 6144, 1024, 256 };
    unsigned i;
    for (i = 0; i < sizeof(budgets)/sizeof(*budgets); ++i) {
        unsigned reserve = i ? 4096 : 12288;
        void* probe = malloc((budgets[i]+reserve)*KiB);
        if (probe) {
            free(probe);
            return budgets[i]*KiB;
        }
    }
    return 0;
}

void PspAudioPcm_External(const char* executable) {
    char path[256];
    unsigned header[3], budget, used = 0, n = 0, i;
    unsigned char* pool;
    FILE* file;

    if (count || !PspSettingsPath_FromExecutable(path, sizeof(path), executable, "sf64.pcm")) return;
    file = fopen(path, "rb");
    if (!file) return;
    if (fread(header, sizeof(header), 1, file) != 1 || header[0] != 0x314d4350 ||
        !header[1] || header[1] > Capacity ||
        fread(entries, sizeof(*entries), header[1], file) != header[1] ||
        checksum((const unsigned*)entries, header[1]*sizeof(*entries)) != header[2]) goto done;

    budget = select_budget();
    for (; n < header[1]; ++n) {
        const PcmEntry* e = &entries[n];
        if (!e->end || e->end > 0xffffff || e->bytes != ((e->end+15)/16+1)*32) goto done;
        if (e->bytes > budget-used) break;
        used += e->bytes;
    }
    if (!used) goto done;
    pool = memalign(64, (used+63) & ~63u);
    if (!pool) goto done;
    if (fread(pool, 1, used, file) != used) {
        free(pool);
        goto done;
    }
    used = 0;
    for (i = 0; i < n; ++i) {
        samples[i] = (const short*)(pool+used);
        if (checksum((const unsigned*)samples[i], entries[i].bytes) != entries[i].hash) {
            free(pool);
            goto done;
        }
        used += entries[i].bytes;
    }
    // Publish once before boot and keep the pool immutable for the worker lifetime
    sceKernelDcacheWritebackRange(pool, (used+63) & ~63u);
    count = n;
done:
    fclose(file);
}

const short* PspAudioPcm_Find(unsigned offset, unsigned end) {
    unsigned i;
    for (i = 0; i < count; ++i) {
        if (entries[i].offset == offset && entries[i].end == end) return samples[i];
    }
    return NULL;
}
