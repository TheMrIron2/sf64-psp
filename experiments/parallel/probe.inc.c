#include <pspthreadman.h>

static volatile int sampleList;
static int sampling;
static SceKernelThreadRunStatus runStart;

#ifdef PARALLEL_STALL
int __real_sceGeListUpdateStallAddr(int id, void* addr);

int __wrap_sceGeListUpdateStallAddr(int id, void* addr) {
    // Match the GE address alias without changing where the CPU writes
    if (gPaceActive && (Pace_ActorOptions() & (1u << 21))) {
        addr = (void*)((uintptr_t)addr & 0x1fffffff);
    }
    return __real_sceGeListUpdateStallAddr(id, addr);
}
#endif

static int sample_ge(SceSize size, void* arg) {
    unsigned seed = 123;
    (void)size;
    (void)arg;
    while (gPaceActive) {
        seed = seed * 1664525u + 1013904223u;
#ifdef PARALLEL_STALL
        sceKernelDelayThread(550 + (seed >> 21));
#else
        sceKernelDelayThread(360 + (seed >> 23));
#endif
        if (sampleList && gPaceActive) {
            unsigned before = sceKernelGetSystemTimeLow();
            int state = sceGeListSync(ge_list_executed[0], 1);
            PACE_EVENT(PACE_SPIKE, 121, state, before, 0, 0);
        }
    }
    return 0;
}

static void probe_begin(void) {
    if (!gPaceActive || !(Pace_ActorOptions() & (1u << 20))) return;
    if (!sampling) {
        SceUID tid = sceKernelCreateThread("parallel_ge", sample_ge, 0x36, 4096, PSP_THREAD_ATTR_USER, NULL);
        if (tid < 0 || sceKernelStartThread(tid, 0, NULL) < 0) return;
        sampling = 1;
    }
    runStart.size = sizeof(runStart);
    sceKernelReferThreadRunStatus(0, &runStart);
    PACE_EVENT(PACE_SPIKE, 122, 0, 0, 0, 0);
    sampleList = 1;
}

static void probe_end(void) {
    if (sampleList) {
        SceKernelThreadRunStatus end = { .size = sizeof(end) };
        sampleList = 0;
        int rc = sceKernelReferThreadRunStatus(0, &end);
        PACE_EVENT(PACE_SPIKE, 123, rc ? 0 : end.runClocks.low - runStart.runClocks.low,
                   end.intrPreemptCount - runStart.intrPreemptCount,
                   end.threadPreemptCount - runStart.threadPreemptCount, 0);
    }
}
