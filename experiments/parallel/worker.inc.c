#include "batch.h"
#include "src/psp/audio_output.h"

#ifndef PARALLEL_WATER
Job parallelJob __attribute__((aligned(64)));
#endif
volatile Channel parallelFlags __attribute__((aligned(64), section(".uncached")));
#ifndef PARALLEL_WATER
static Scratch mediaScratch __attribute__((aligned(64)));
static Scratch inlineScratch __attribute__((aligned(64)));
#endif
static struct {
    unsigned last, longest, seq, begin, budget, pad[11];
} timing __attribute__((aligned(64)));

static inline unsigned media_ticks(void) {
    unsigned t;
    __asm__ volatile("mfc0 %0, $9" : "=r"(t) :: "memory");
    return t;
}

static inline int yield_audio(void) {
    unsigned now = media_ticks();
    if (now - timing.last > timing.longest) timing.longest = now - timing.last;
    timing.last = now;
    return sMeState != PSP_AUDIO_ME_IDLE || LINK.cancel == timing.seq || now - timing.begin > timing.budget;
}

#ifndef PARALLEL_WATER
#include "kernel.h"

int Parallel_Inline(unsigned* mismatch) {
    return prepare(&parallelJob, &inlineScratch, mismatch, 0);
}

#endif

int Parallel_Credit(void) {
    if (!PspAudioMe_IsActive() || !sMixerOnMe) return UNAVAILABLE;
#ifdef PARALLEL_AUDIO_PERIOD
    extern volatile unsigned parallelFrames;
    unsigned frames = parallelFrames;
    if (frames != 1056 && frames != 528) return NO_CREDIT;
    unsigned deadline = frames * 1000 / 32;
    if (sMeState != PSP_AUDIO_ME_IDLE || PspAudioOutput_GetQueuedBytes() < frames * 8 ||
        sceKernelGetSystemTimeLow() - sPendingStart >= deadline - 3000) return NO_CREDIT;
#else
    // Discount the playing block and keep one mixer service in reserve
    if (sMeState != PSP_AUDIO_ME_IDLE || PspAudioOutput_GetQueuedBytes() < 2 * 1056 * 4 ||
        sceKernelGetSystemTimeLow() - sPendingStart >= 30000) return NO_CREDIT;
#endif
    return JOB_OK;
}

#ifdef PARALLEL_WATER
#include "water_worker.inc.c"
#else
static __attribute__((noinline)) void media_batch(unsigned seq) {
    unsigned mismatch = 0, status = AUDIO_DUE, cache = 0;
    Plan* p = &parallelJob.plan;
    Result* out = &parallelJob.output;
    BARRIER();
    timing.begin = timing.last = media_ticks();
    timing.seq = seq;
    timing.budget = LINK.credit;
    timing.longest = 0;
    meLibDcacheInvalidateRange((u32)p, sizeof(*p));
    for (unsigned i = 0; i < 2; ++i) {
        Snapshot* input = &parallelJob.data[i];
        unsigned count = i == p->bank ? p->now : p->before;
        meLibDcacheInvalidateRange((u32)input->keys, count * sizeof(Key));
        if (yield_audio()) goto done;
        meLibDcacheInvalidateRange((u32)input->matrices, count * sizeof(Transform));
        if (yield_audio()) goto done;
    }
    cache = media_ticks() - timing.begin;
    status = prepare(&parallelJob, &mediaScratch, &mismatch, 1);
    if (status == JOB_OK) {
        unsigned begin = media_ticks();
        meLibDcacheWritebackRange((u32)out->old, p->now * sizeof(short));
        meLibDcacheWritebackRange((u32)out->matrices, p->now * sizeof(Transform));
        cache += media_ticks() - begin;
        yield_audio();
    }
done:
    LINK.ended = media_ticks();
    LINK.started = timing.begin;
    LINK.longest = timing.longest;
    LINK.mismatch = mismatch;
    LINK.status = status;
    LINK.cache = cache;
    BARRIER();
    LINK.done = seq;
    BARRIER();
}
#endif
