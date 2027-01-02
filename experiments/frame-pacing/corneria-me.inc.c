#include "src/psp/audio_mode.h"

#define C_ME_MAX_FRAMES 12288
#define C_ME_MAX_JOBS 6400
#define C_ME_FIRST 520
#define C_ME_TICK_LIMIT 6200
#define C_ME_ARENA_TICKS 300

typedef struct {
    u32 tick, mode, started, duration, presented;
} CMeFrame;

typedef struct {
    u32 tick, commands, cycles, groups, latency, result;
} CMeJob;

typedef struct {
    u32 version, frames, jobs, dropped, firstTick, lastTick;
    u32 audioStart, audioEnd, meStart, meEnd, meError, cpu, bus;
    u32 submitted, starved, errors;
} CMeHeader;

static CMeFrame* sCMeFrames;
static CMeJob* sCMeJobs;
extern u32 sCMeProbe[8];
extern void* malloc(unsigned int);
static int sCMeDone;
static CMeHeader sCMeHeader;
static volatile int sCMeActive;
static s32 sCMeArenaStart;
static u32 sCMeInitial[3];

s32 CMe_Tick(void);
u32 CMe_LevelMode(void);
void CMe_OutputCounts(u32* counts);
int scePowerGetCpuClockFrequencyInt(void);
int scePowerGetBusClockFrequencyInt(void);

void CMe_Prepare(void) {
    sCMeFrames = malloc(sizeof(CMeFrame) * C_ME_MAX_FRAMES);
    sCMeJobs = malloc(sizeof(CMeJob) * C_ME_MAX_JOBS);
    if (!sCMeFrames || !sCMeJobs) sCMeDone = 1;
}

static void CMe_Save(void) {
    u32 counts[3];
    int fd;
    u32 framesSize = sCMeHeader.frames * sizeof(CMeFrame);
    u32 jobsSize = sCMeHeader.jobs * sizeof(CMeJob);

    sCMeHeader.audioEnd = PspAudioMode_GetActive();
    sCMeHeader.meEnd = PspAudioMe_IsActive();
    sCMeHeader.meError = PspAudioMe_GetLastError();
    sCMeHeader.cpu = scePowerGetCpuClockFrequencyInt();
    sCMeHeader.bus = scePowerGetBusClockFrequencyInt();
    CMe_OutputCounts(counts);
    sCMeHeader.submitted = counts[0] - sCMeInitial[0];
    sCMeHeader.starved = counts[1] - sCMeInitial[1];
    sCMeHeader.errors = counts[2] - sCMeInitial[2];

    fd = sceIoOpen("host0:/cm-profile.bin", PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) return;
    if (sceIoWrite(fd, &sCMeHeader, sizeof(sCMeHeader)) != sizeof(sCMeHeader) ||
        sceIoWrite(fd, sCMeFrames, framesSize) != framesSize ||
        sceIoWrite(fd, sCMeJobs, jobsSize) != jobsSize) {
        sceIoClose(fd);
        return;
    }
    if (sceIoClose(fd) < 0) return;

    fd = sceIoOpen("host0:/cm-probe.bin", PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, sCMeProbe, sizeof(u32) * 8);
        sceIoClose(fd);
    }
    fd = sceIoOpen("host0:/cm-profile.done", PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, "ok\n", 3);
        sceIoClose(fd);
    }
}

static u32 CMe_BeginFrame(s32 tick, u32 mode) {
    if (sCMeDone) return 0;
    if (sCMeActive && !sCMeArenaStart && mode) sCMeArenaStart = tick;
    if (sCMeActive && (tick < (s32) sCMeHeader.firstTick || tick >= C_ME_TICK_LIMIT ||
                      (sCMeArenaStart && tick >= sCMeArenaStart + C_ME_ARENA_TICKS))) {
        int intr = sceKernelCpuSuspendIntr();
        sCMeActive = 0;
        sCMeDone = 1;
        sCMeHeader.lastTick = tick;
        sceKernelCpuResumeIntr(intr);
        CMe_Save();
        return 0;
    }
    if (!sCMeActive && tick >= C_ME_FIRST && tick < C_ME_TICK_LIMIT) {
        sCMeHeader.version = 1;
        sCMeHeader.firstTick = tick;
        sCMeHeader.audioStart = PspAudioMode_GetActive();
        sCMeHeader.meStart = PspAudioMe_IsActive();
        CMe_OutputCounts(sCMeInitial);
        sCMeActive = 1;
    }
    return sCMeActive ? sceKernelGetSystemTimeLow() : 0;
}

static void CMe_EndFrame(u32 tick, u32 mode, u32 start, int presented) {
    u32 elapsed;

    if (!start) return;
    elapsed = sceKernelGetSystemTimeLow() - start;
    if (sCMeHeader.frames == C_ME_MAX_FRAMES) {
        sCMeHeader.dropped++;
        return;
    }
    sCMeFrames[sCMeHeader.frames++] = (CMeFrame){ tick, mode, start, elapsed, presented };
}

void CMe_RecordJob(u32 commands, u32 cycles, u32 groups, u32 latency, s32 result) {
    int intr;

    if (!sCMeActive) return;
    intr = sceKernelCpuSuspendIntr();
    if (sCMeActive) {
        if (sCMeHeader.jobs < C_ME_MAX_JOBS) {
            sCMeJobs[sCMeHeader.jobs++] = (CMeJob){ CMe_Tick(), commands, cycles, groups, latency, result };
        } else {
            sCMeHeader.dropped++;
        }
    }
    sceKernelCpuResumeIntr(intr);
}
