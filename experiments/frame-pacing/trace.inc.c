#include <pspdisplay.h>
#include <pspge.h>
#include <psppower.h>

#include "sf64level.h"

extern GameState gGameState;
extern LevelId gCurrentLevel;
extern s32 gGameFrameCount;

#include "experiments/frame-pacing/trace.h"
#include "src/psp/audio_me.h"
#include "src/psp/audio_mode.h"

typedef struct {
    u32 at, event, a, b, c, d, e;
} PaceEvent;

#define PACE_CAPACITY 24576

static PaceEvent sPaceEvents[PACE_CAPACITY];
static unsigned sPaceCount;
static unsigned sPaceDropped;
static s32 sPaceFirst, sPaceLast;
static int sPaceLevel = -1;
static int sPaceMode;
static int sPaceAudioAtStart, sPaceMeAtStart;
static int sPaceSaved;
volatile int gPaceActive;
volatile int gPaceVsync;

void Pace_Record(unsigned at, unsigned event, unsigned a, unsigned b, unsigned c, unsigned d, unsigned e) {
    int intr = sceKernelCpuSuspendIntr();
    if (gPaceActive) {
        if (sPaceCount < PACE_CAPACITY) {
            sPaceEvents[sPaceCount++] = (PaceEvent) { at, event, a, b, c, d, e };
        } else {
            sPaceDropped++;
        }
    }
    sceKernelCpuResumeIntr(intr);
}

void Pace_ObserveVblank(unsigned nextLocalVi) {
    if (gPaceActive) {
        u32 at = sceKernelGetSystemTimeLow();
        u32 vcount = sceDisplayGetVcount();
        u32 hcount = sceDisplayGetCurrentHcount();
        int inVblank = sceDisplayIsVblank();
        void* buffer = NULL;
        int stride, format;
        int result = sceDisplayGetFrameBuf(&buffer, &stride, &format, PSP_DISPLAY_SETBUF_IMMEDIATE);
        Pace_Record(at, PACE_VBLANK, nextLocalVi, vcount, hcount | (inVblank ? 0x80000000U : 0),
                    (uintptr_t) buffer,
                    result < 0 ? (u32) result : sceDisplayGetVcount());
    }
}

void Pace_Swap(unsigned event, unsigned drawOffset) {
    if (gPaceActive) {
        u32 at = sceKernelGetSystemTimeLow();
        u32 vcount = sceDisplayGetVcount();
        u32 hcount = sceDisplayGetCurrentHcount();
        Pace_Record(at, event, (uintptr_t) sceGeEdramGetAddr() + drawOffset, vcount, hcount, 0, 0);
    }
}

int Pace_BootLevel(void) {
    FILE* file = fopen("host0:/frame-pacing-mode.txt", "r");
    if (file == NULL) return -1;
    char mode;
    unsigned options = 0;
    if (fscanf(file, "%c%u", &mode, &options) < 1) {
        fclose(file);
        return -1;
    }
    sPaceMode = mode;
    fclose(file);

    switch (sPaceMode) {
        case 'M':
        case 'O':
        case 'H':
            sPaceLevel = LEVEL_METEO;
            sPaceFirst = 2288;
            sPaceLast = 2594;
            break;
        case 'A':
            sPaceLevel = LEVEL_AQUAS;
            sPaceFirst = 3740;
            sPaceLast = 3891;
            break;
        case 'B':
            sPaceLevel = LEVEL_BOLSE;
            sPaceFirst = 600;
            sPaceLast = 900;
            break;
        default:
            return -1;
    }
    scePowerSetClockFrequency(333, 333, 166);
    PspSettings_SetDisplayMode(N64PSP_DISPLAY_PSP_362X272);
    PspFrameScheduler_SetPresentationHz((options & 2) || sPaceMode == 'H' ? 30 : 60);
    gPaceVsync = options & 1;
    PspAudioMode_Request(sPaceMode == 'O' ? PSP_AUDIO_OFF : PSP_AUDIO_ASYNC);
    return sPaceLevel;
}

int Pace_RefillShields(void) {
    return sPaceLevel >= 0 && gCurrentLevel == sPaceLevel;
}

static void Pace_Save(void) {
    FILE* file = fopen("host0:/frame-pacing.bin", "wb");
    size_t written;
    int closed;

    if (file == NULL) return;
    written = fwrite(sPaceEvents, sizeof(PaceEvent), sPaceCount, file);
    closed = fclose(file);
    if (written != sPaceCount || closed != 0) return;

    file = fopen("host0:/frame-pacing.done", "w");
    if (file == NULL) return;
    fprintf(file, "version=1\nmode=%c\nlevel=%d\nfirst_tick=%u\nend_tick=%u\nrows=%u\ndropped=%u\n"
                  "audio_start=%d\naudio_end=%d\nme_start=%d\nme_end=%d\ncpu_mhz=%d\n"
                  "presentation_vis=%u\nsimulation_vis=%u\nswap_sync=%d\n",
            sPaceMode, sPaceLevel, (unsigned) sPaceFirst, (unsigned) gGameFrameCount, sPaceCount, sPaceDropped,
            sPaceAudioAtStart, PspAudioMode_GetActive(), sPaceMeAtStart, PspAudioMe_IsActive(),
            scePowerGetCpuClockFrequencyInt(), PspFrameScheduler_GetPresentationVIs(), gVIsPerFrame, gPaceVsync);
    fclose(file);
}

void Pace_Boundary(void) {
    if (sPaceSaved || sPaceLevel < 0) return;
    if (gPaceActive) {
        if (gGameState == GSTATE_PLAY && gCurrentLevel == sPaceLevel && gGameFrameCount < sPaceLast) return;
        gPaceActive = 0;
        sPaceSaved = 1;
        Pace_Save();
        return;
    }
    if (gGameState == GSTATE_PLAY && gCurrentLevel == sPaceLevel && gGameFrameCount >= sPaceFirst &&
        PspGfxBackend_IsGu() && PspSettings_GetActiveGraphicsQuality() == PSP_GRAPHICS_FAST) {
        sPaceAudioAtStart = PspAudioMode_GetActive();
        sPaceMeAtStart = PspAudioMe_IsActive();
        gPaceActive = 1;
    }
}
