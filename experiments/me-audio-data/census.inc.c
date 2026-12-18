#include <stdio.h>
#include "PR/abi.h"
#include "experiments/me-audio-data/trial.h"

static AudioTrialSpan sPcmSpans[sizeof(entries) / sizeof(*entries)];
static unsigned sPcmSpanCount, sPcmBytes, sPcmReads, sPcmJobs, sPcmCrossings;

static struct {
    unsigned reads;
    unsigned bytes;
} sPcmTally[sizeof(entries) / sizeof(*entries)];

static void audio_trial_record_pcm(unsigned i, unsigned bytes) {
    AudioTrialSpan* span = &sPcmSpans[sPcmSpanCount++];
    span->address = (unsigned)samples[i];
    span->bytes = bytes;
    span->offset = entries[i].offset;
    sPcmBytes += bytes;
}

int AudioTrial_PcmEntry(unsigned offset, AudioTrialSpan* span) {
    for (unsigned i = 0; i < sPcmSpanCount; i++) {
        if (sPcmSpans[i].offset == offset) {
            *span = sPcmSpans[i];
            return 1;
        }
    }
    return 0;
}

void AudioTrial_PcmBounds(unsigned* base, unsigned* end) {
    *base = sPcmSpanCount ? sPcmSpans[0].address : 0;
    *end = *base + sPcmBytes;
}

void AudioTrial_CountPcm(const void* commands, int count) {
    const Acmd* list = commands;
    unsigned start, end;
    AudioTrial_PcmBounds(&start, &end);
    sPcmJobs++;
    for (int j = 0; j < count; j++) {
        unsigned w0 = list[j].words.w0;
        unsigned address = list[j].words.w1;
        unsigned bytes = ((w0 >> 16) & 255) << 4;
        if ((w0 >> 24) != A_LOADBUFF || address < start || address >= end || !bytes) continue;
        unsigned lo = 0;
        unsigned hi = sPcmSpanCount;
        while (lo + 1 < hi) {
            unsigned mid = (lo + hi) / 2;
            if (sPcmSpans[mid].address <= address) lo = mid;
            else hi = mid;
        }
        const AudioTrialSpan* span = &sPcmSpans[lo];
        if (bytes > span->bytes - (address - span->address)) {
            sPcmCrossings++;
            continue;
        }
        sPcmReads++;
        sPcmTally[lo].reads++;
        sPcmTally[lo].bytes += bytes;
    }
}

void AudioTrial_SaveCensus(void) {
    FILE* file = fopen("host0:/audio-data-census.csv", "w");
    if (!file) return;
    fprintf(file, "# jobs=%u reads=%u pool_entries=%u pool_bytes=%u crossings=%u\n",
            sPcmJobs, sPcmReads, sPcmSpanCount, sPcmBytes, sPcmCrossings);
    fprintf(file, "offset,allocation,reads,bytes\n");
    for (unsigned i = 0; i < sPcmSpanCount; i++) {
        fprintf(file, "%u,%u,%u,%u\n", sPcmSpans[i].offset, sPcmSpans[i].bytes,
                sPcmTally[i].reads, sPcmTally[i].bytes);
    }
    fprintf(file, "# complete count=%u\n", sPcmSpanCount);
    fclose(file);
}
