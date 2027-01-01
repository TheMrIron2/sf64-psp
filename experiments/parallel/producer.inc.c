#include "batch.h"
#include "src/psp/audio_mode.h"
int sceKernelDcacheInvalidateRange(const void* ptr, unsigned bytes);
int sceKernelDcacheWritebackRange(const void* ptr, unsigned bytes);

int Parallel_Credit(void);
int Parallel_Inline(unsigned* mismatch);
static unsigned outstanding, pendingMap, useBatch, batchMode, sequence, priorEpoch, priorGen, priorBank;
static unsigned compareBatch, observed, differences, mapStart, selected;

static void snapshot(Snapshot* dest, const PspFrameInterpolationPool* src, int pool) {
    for (unsigned i = 0; i < src->worldEnd; ++i) {
        Key* k = &dest->keys[i];
        k->identity = (uintptr_t)src->identity[i];
        k->site = (uintptr_t)src->drawSite[i];
        k->period = src->wrapPeriod[i];
        k->view = src->view[i];
        k->flags = src->flags[i];
        k->axis = src->wrapAxis[i];
        k->world = src->world[i];
    }
    __builtin_memcpy(dest->matrices, gGfxPools[pool].mtx, src->worldEnd * sizeof(Transform));
}

static int completed(void) {
    if (!outstanding) return 1;
    if (LINK.done != outstanding) return 0;
    BARRIER();
    PACE_EVENT(JOB_TIMING, outstanding, LINK.started, LINK.ended, LINK.longest, LINK.cache);
    outstanding = 0;
    return 1;
}

static int launch(const PspFrameInterpolationPool* current, const PspFrameInterpolationPool* previous,
                  int pool, float alpha, unsigned* copy, unsigned* publish) {
    Job* j = &parallelJob;
    unsigned mismatch, status;
    if (!completed()) return FULL;
    if (current->worldEnd > LIMIT || previous->worldEnd > LIMIT) return TOO_BIG;
    if (batchMode == MEDIA_JOB) {
        if (PspAudioMode_GetActive() != PSP_AUDIO_ASYNC) return UNAVAILABLE;
        status = Parallel_Credit();
        if (status) return status;
    }
    unsigned bank = 1 - priorBank;
    unsigned replace = previous->epoch != priorEpoch || previous->generation != priorGen;
    if (replace) snapshot(&j->data[priorBank], previous, current->previousPool);
    snapshot(&j->data[bank], current, pool);
    j->plan.bank = bank;
    j->plan.now = current->worldEnd;
    j->plan.before = previous->worldEnd;
    j->plan.alpha = alpha;
    __builtin_memcpy(j->plan.invalid, current->invalidatedPrevious, sizeof(j->plan.invalid));
    priorEpoch = current->epoch;
    priorGen = current->generation;
    priorBank = bank;
    *copy = sceKernelGetSystemTimeLow() - mapStart;
    if (batchMode == INLINE_JOB) {
        status = Parallel_Inline(&mismatch);
        if (!status) {
            sPresentation.topologyMismatch = mismatch;
            useBatch = 1;
        }
        return status;
    }
    sceKernelDcacheWritebackRange(&j->plan, sizeof(Plan));
    for (unsigned i = 0; i < 2; ++i) {
        if (i != bank && !replace) continue;
        unsigned n = i == bank ? j->plan.now : j->plan.before;
        sceKernelDcacheWritebackRange(j->data[i].keys, n * sizeof(Key));
        sceKernelDcacheWritebackRange(j->data[i].matrices, n * sizeof(Transform));
    }
    *publish = sceKernelGetSystemTimeLow() - mapStart - *copy;
    status = Parallel_Credit();
    if (status) return status;
    outstanding = pendingMap = sequence;
    LINK.credit = (Pace_ActorOptions() & PACE_CLOCK_222) ? 442000 : 662000;
    LINK.cancel = 0;
    BARRIER();
    LINK.publish = sequence;
    BARRIER();
    return JOB_OK;
}

static void check_map(void) {
    if (!compareBatch || !useBatch) return;
    unsigned mismatch = sPresentation.topologyMismatch;
    psp_frame_interpolation_match_matrices(&sPools[sPresentation.pool], &sPools[sPresentation.previousPool]);
    differences += mismatch != sPresentation.topologyMismatch;
    for (unsigned i = 0; i < parallelJob.plan.now; ++i) {
        differences += sPreviousMatrix[i] != parallelJob.output.old[i];
    }
}

static void dispatch_map(const PspFrameInterpolationPool* current, const PspFrameInterpolationPool* previous,
                         int pool, float alpha) {
    unsigned copy = 0, publish = 0;
    useBatch = pendingMap = differences = observed = 0;
    unsigned mode = gPaceActive ? (Pace_ActorOptions() >> 16) & 3 : 0;
    batchMode = mode == VERIFY_JOB ? MEDIA_JOB : mode;
    compareBatch = mode == VERIFY_JOB;
    if (++sequence == 0) ++sequence;
    mapStart = sceKernelGetSystemTimeLow();
    selected = batchMode ? launch(current, previous, pool, alpha, &copy, &publish) : 0;
    if (!batchMode || selected) psp_frame_interpolation_match_matrices(current, previous);
    PACE_EVENT(JOB_PUBLISH, sequence, current->worldEnd, copy, publish,
               sceKernelGetSystemTimeLow() - mapStart);
}

static __attribute__((noinline)) void consume_map(void) {
    unsigned at = sceKernelGetSystemTimeLow();
    unsigned lag = at - mapStart;
    pendingMap = 0;
    if (completed()) {
        selected = LINK.status;
        if (!selected) {
            Result* r = &parallelJob.output;
            unsigned n = parallelJob.plan.now;
            sceKernelDcacheInvalidateRange(r->old, (n * sizeof(short) + 63) & ~63u);
            sceKernelDcacheInvalidateRange(r->matrices, n * sizeof(Transform));
            sPresentation.topologyMismatch = LINK.mismatch;
            useBatch = 1;
            check_map();
        }
    } else {
        LINK.cancel = sequence;
        BARRIER();
        selected = NOT_READY;
    }
    if (!useBatch) {
        psp_frame_interpolation_match_matrices(&sPools[sPresentation.pool], &sPools[sPresentation.previousPool]);
    }
    PACE_EVENT(JOB_CONSUME, sequence, lag, selected, sceKernelGetSystemTimeLow() - at, useBatch);
}

static void finish_map(void) {
    if (!sPresentation.interpolated) return;
    if (pendingMap) consume_map();
    completed();
    PACE_EVENT(JOB_RESULT, sequence, selected, useBatch, observed, differences);
}
