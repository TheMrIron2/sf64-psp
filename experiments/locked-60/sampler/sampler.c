#include <pspkernel.h>
#include <pspsdk.h>

PSP_MODULE_INFO("Pace60", 0x1006, 1, 0);
PSP_NO_CREATE_MAIN_THREAD();

typedef struct {
    u32 pc, tag;
} Sample;

static Sample* sOut;
static volatile u32 sCount, sLimit;
static const volatile u32* sTag;
static u32 sPeriod;
static SceUID sAlarm = -1;

// the interrupted address survives in epc until the handler returns
static SceUInt take_sample(void* unused) {
    u32 pc;

    __asm__ volatile("mfc0 %0, $14" : "=r"(pc));
    if (sCount >= sLimit) return 0;
    sOut[sCount].pc = pc;
    sOut[sCount].tag = *sTag;
    sCount++;
    return sPeriod;
}

int Sampler_Start(Sample* out, u32 limit, const volatile u32* tag, u32 period) {
    u32 k1 = pspSdkSetK1(0);

    sOut = out;
    sLimit = limit;
    sTag = tag;
    sPeriod = period;
    sCount = 0;
    sAlarm = sceKernelSetAlarm(period, take_sample, NULL);
    pspSdkSetK1(k1);
    return sAlarm;
}

int Sampler_Stop(void) {
    u32 k1 = pspSdkSetK1(0);

    sLimit = 0;
    if (sAlarm >= 0) sceKernelCancelAlarm(sAlarm);
    sAlarm = -1;
    pspSdkSetK1(k1);
    return sCount;
}

int module_start(SceSize args, void* argp) {
    return 0;
}

int module_stop(SceSize args, void* argp) {
    return 0;
}
