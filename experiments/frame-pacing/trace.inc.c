#include <pspdisplay.h>
#include <pspge.h>
#include <psppower.h>
#ifdef WORLD_GE_WIDE
#include <pspctrl.h>
#include "experiments/actor-geometry/audit.h"
#endif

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

#ifdef WORLD_GE_WIDE
#define PACE_CAPACITY 49152
#elif defined(WORLD_GE_TRIAL)
#define PACE_CAPACITY 32768
#else
#define PACE_CAPACITY 24576
#endif

static PaceEvent sPaceEvents[PACE_CAPACITY];
static unsigned sPaceCount;
static unsigned sPaceDropped;
static s32 sPaceFirst, sPaceLast;
static int sPaceLevel = -1;
static int sPaceMode;
static int sPaceAudioAtStart, sPaceMeAtStart;
static int sPaceSaved;
static unsigned sPaceOptions;

unsigned Pace_ActorOptions(void) {
    return sPaceOptions;
}

#ifdef WORLD_GE_WIDE
static unsigned sPaceAudioInitial[6];
static unsigned sPaceWrite;
static int sPaceRolling;
static int sPaceStop;
static s32 sPacePreviousTick;
static volatile int sPaceSlow;
static unsigned sPaceSwaps[30], sPaceSwapCount, sPaceNextSwap;
void Pace_GeOutputStats(unsigned* out);
void Pace_GePcmStats(unsigned* out);
volatile unsigned gPaceTitaniaRuns;
#endif
#ifdef WORLD_GE_TRIAL
#include "experiments/ge-optimisation/capture.inc.c"
#endif
volatile int gPaceActive;
volatile int gPaceVsync = 1;
volatile int gPaceDirectVi;
unsigned gPaceGeBatch = 8;

void Pace_Record(unsigned at, unsigned event, unsigned a, unsigned b, unsigned c, unsigned d, unsigned e) {
    int intr = sceKernelCpuSuspendIntr();
    if (gPaceActive) {
#ifdef WORLD_GE_WIDE
        if (sPaceRolling) {
            sPaceEvents[sPaceWrite++] = (PaceEvent) { at, event, a, b, c, d, e };
            if (sPaceWrite == PACE_CAPACITY) sPaceWrite = 0;
            if (sPaceCount < PACE_CAPACITY) sPaceCount++;
        } else
#endif
        if (sPaceCount < PACE_CAPACITY) {
            sPaceEvents[sPaceCount++] = (PaceEvent) { at, event, a, b, c, d, e };
        } else {
            sPaceDropped++;
        }
    }
    sceKernelCpuResumeIntr(intr);
}

#ifdef WORLD_GE_WIDE
int Pace_TitaniaFixture(void) {
    return sPaceMode == 'D' || sPaceMode == 'J' || sPaceMode == 'K';
}

int Pace_TitaniaAudit(void) {
    return gPaceActive && (Pace_TitaniaFixture() || sPaceMode == 'B' || sPaceMode == 'Z') && (sPaceOptions & 512);
}

int Pace_TitaniaFighterEnabled(void) {
    return sPaceMode == 'D' && (sPaceOptions & 16384);
}

int Pace_TitaniaCaptureEnding(void) {
    SceCtrlData pad;
    const unsigned buttons = PSP_CTRL_SELECT | PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER;

    if (!gPaceActive || !Pace_TitaniaFixture()) return 0;
    sPaceStop = sPaceSlow || gGameFrameCount < sPacePreviousTick ||
        (sPaceRolling && sceCtrlPeekBufferPositive(&pad, 1) > 0 && (pad.Buttons & buttons) == buttons);
    sPacePreviousTick = gGameFrameCount;
    return sPaceStop || gGameState != GSTATE_PLAY || gCurrentLevel != sPaceLevel || gGameFrameCount >= sPaceLast;
}
#endif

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
#ifdef WORLD_GE_WIDE
        if (event == PACE_SWAP_END && sPaceMode == 'D' && (sPaceOptions & 4096)) {
            if (sPaceSwapCount == 30) {
                if (at - sPaceSwaps[sPaceNextSwap] >= 666667U) sPaceSlow = 1;
            } else {
                sPaceSwapCount++;
            }
            sPaceSwaps[sPaceNextSwap++] = at;
            if (sPaceNextSwap == 30) sPaceNextSwap = 0;
        }
#endif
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
    sPaceOptions = options;
#ifdef WORLD_GE_WIDE
    if (Pace_TitaniaFixture()) {
        int first, last;

        if (fscanf(file, "%d%d", &first, &last) != 2 || first < 1 || last <= first ||
            (!(options & 2048) && last - first > 560)) {
            fclose(file);
            return -1;
        }
        sPaceFirst = first;
        sPaceLast = last;
        sPaceRolling = (options & 2048) != 0;
    }
#endif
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
#ifdef WORLD_GE_WIDE
            sGeImageTicks[0] = 870;
            sGeImageTicks[1] = 878;
            sGeImageTicks[2] = 889;
            sGeImageTicks[3] = 895;
            sGeImageTicks[4] = 899;
#endif
            break;
#ifdef WORLD_GE_TRIAL
#ifdef WORLD_GE_WIDE
        case 'D':
        case 'J':
        case 'K':
            sPaceLevel = mode == 'J' ? LEVEL_CORNERIA : mode == 'K' ? LEVEL_MACBETH : LEVEL_TITANIA;
            gGeTerrainCapture = 1;
            gGeTerrainMode = 4;
            sGeSteer = (options & 1024) != 0;
            sGeImageTicks[0] = sPaceFirst + 8;
            sGeImageTicks[1] = (sPaceLast + sPaceFirst) / 2;
            sGeImageTicks[2] = sPaceLast - 10;
            sGeImageTicks[3] = 0;
            sGeImageTicks[4] = 0;
            break;
#endif
        case 'T':
        case 'I':
        case 'S':
        case 'G':
        case 'R':
        case 'X':
        case 'W':
        case 'Y':
            sPaceLevel = LEVEL_TITANIA;
            sPaceFirst = 520;
            sPaceLast = 1080;
            gGeTerrainCapture = 1;
            gGeTerrainMode = sPaceMode == 'I' ? 1 : sPaceMode == 'S' ? 2 :
                             (sPaceMode == 'G' || sPaceMode == 'Y') ? 3 :
                             (sPaceMode == 'R' || sPaceMode == 'W') ? 4 : 0;
            sGeSteer = sPaceMode == 'X' || sPaceMode == 'W' || sPaceMode == 'Y';
#ifdef WORLD_GE_WIDE
            if (options & 256) {
                sPaceFirst = 1080;
                sPaceLast = 1640;
                sGeImageTicks[0] = 1080;
                sGeImageTicks[1] = 1450;
                sGeImageTicks[2] = 1580;
            }
#endif
            break;
        case 'Z':
        case 'C':
            sPaceLevel = sPaceMode == 'Z' ? LEVEL_ZONESS : LEVEL_CORNERIA;
            sPaceFirst = 520;
            sPaceLast = 1080;
            break;
#endif
        default:
            return -1;
    }
    if (options & PACE_CLOCK_222) {
        scePowerSetClockFrequency(222, 222, 111);
    } else {
        scePowerSetClockFrequency(333, 333, 166);
    }
#ifdef WORLD_GE_WIDE
    PspSettings_SetDisplayMode(options & 8 ? N64PSP_DISPLAY_PSP_320X240 :
                               options & 4 ? N64PSP_DISPLAY_PSP_362X272 : N64PSP_DISPLAY_PSP_480X272);
#elif defined(WORLD_GE_TRIAL)
    PspSettings_SetDisplayMode(N64PSP_DISPLAY_PSP_362X272);
#else
    PspSettings_SetDisplayMode(N64PSP_DISPLAY_PSP_480X272);
#endif
    PspFrameScheduler_SetPresentationHz((options & 2) || sPaceMode == 'H' ? 30 : 60);
    gPaceVsync = !(options & PACE_IMMEDIATE);
    gPaceDirectVi = (options & PACE_DIRECT_VI) != 0;
    gPaceGeBatch = (options & PACE_COARSE_GE) ? 128 : 8;
    PspAudioMode_Request(sPaceMode == 'O'
#ifdef WORLD_GE_WIDE
                         || (options & 64)
#endif
                         ? PSP_AUDIO_OFF : PSP_AUDIO_ASYNC);
    return sPaceLevel;
}

int Pace_RefillShields(void) {
#ifdef WORLD_GE_WIDE
    if (Pace_TitaniaFixture()) return (sPaceOptions & 8192) != 0;
#endif
#ifdef WORLD_GE_TRIAL
    if (sPaceLevel == LEVEL_TITANIA || sPaceLevel == LEVEL_ZONESS || sPaceLevel == LEVEL_CORNERIA) return 0;
#endif
    return sPaceLevel >= 0 && gCurrentLevel == sPaceLevel;
}

static void Pace_Save(void) {
    FILE* file = fopen("host0:/frame-pacing.bin", "wb");
    size_t written;
    int closed;

    if (file == NULL) return;
#ifdef WORLD_GE_WIDE
    if (sPaceRolling && sPaceCount == PACE_CAPACITY) {
        written = fwrite(sPaceEvents + sPaceWrite, sizeof(PaceEvent), sPaceCount - sPaceWrite, file);
        written += fwrite(sPaceEvents, sizeof(PaceEvent), sPaceWrite, file);
    } else
#endif
    written = fwrite(sPaceEvents, sizeof(PaceEvent), sPaceCount, file);
    closed = fclose(file);
    if (written != sPaceCount || closed != 0) return;

#ifdef WORLD_GE_TRIAL
    Pace_GeSaveImages();
#endif
#ifdef WORLD_GE_WIDE
    if ((Pace_TitaniaFixture() || sPaceMode == 'B' || sPaceMode == 'Z') && (sPaceOptions & 512)) ActorAudit_Save();
#endif
    file = fopen("host0:/frame-pacing.done", "w");
    if (file == NULL) return;
    fprintf(file, "version=1\nmode=%c\nlevel=%d\nfirst_tick=%u\nend_tick=%u\nrows=%u\ndropped=%u\n"
                  "audio_start=%d\naudio_end=%d\nme_start=%d\nme_end=%d\ncpu_mhz=%d\n"
                  "presentation_vis=%u\nsimulation_vis=%u\nswap_sync=%d\n",
            sPaceMode, sPaceLevel, (unsigned) sPaceFirst, (unsigned) gGameFrameCount, sPaceCount, sPaceDropped,
            sPaceAudioAtStart, PspAudioMode_GetActive(), sPaceMeAtStart, PspAudioMe_IsActive(),
            scePowerGetCpuClockFrequencyInt(), PspFrameScheduler_GetPresentationVIs(), gVIsPerFrame, gPaceVsync);
#ifdef WORLD_GE_TRIAL
    fprintf(file, "bus_mhz=%d\ndevkit=%08x\n", scePowerGetBusClockFrequencyInt(), sceKernelDevkitVersion());
#endif
#ifdef WORLD_GE_WIDE
    {
        unsigned audio[6], signal[3];

        Pace_GeOutputStats(audio);
        Pace_GePcmStats(signal);
        fprintf(file, "display=%d\nquality=%d\nbackend=%s\noptions=%u\naudio_requested=%d\nme_error=%d\n"
                      "submitted=%u\nplayed=%u\npcm_sampled=%u\npcm_nonsilent=%u\nstarvations=%u\naudio_errors=%u\n",
                PspDisplay_GetConfig()->mode, PspSettings_GetActiveGraphicsQuality(), PspGfxBackend_GetName(),
                sPaceOptions, PspAudioMode_GetRequested(), PspAudioMe_GetLastError(),
                audio[0] - sPaceAudioInitial[0], audio[1] - sPaceAudioInitial[1],
                audio[2] - sPaceAudioInitial[2], audio[3] - sPaceAudioInitial[3],
                audio[4] - sPaceAudioInitial[4], audio[5] - sPaceAudioInitial[5]);
        if (Pace_TitaniaFixture()) {
            fprintf(file, "rolling=%d\nslow_trigger=%d\npcm_peak=%u\npcm_span=%u\npcm_signal_blocks=%u\n",
                    sPaceRolling, sPaceSlow, signal[0], signal[1], signal[2]);
        }
    }
#endif
    fclose(file);
}

#ifdef WORLD_GE_WIDE
static void Pace_TitaniaReentry(void) {
    extern u16 gNextGameState, gNextLevel;
    extern u32 gSysFrameCount;
    extern void Map_LevelStart_AudioSpecSetup(LevelId level);
    static unsigned phase, exitFrame, nativeBefore;

    if (!(sPaceOptions & 128) || sPaceLevel != LEVEL_TITANIA || !sPaceSaved) return;
    if (phase == 0 && gGameState == GSTATE_PLAY && gGameFrameCount >= sPaceLast + 20) {
        gNextGameState = GSTATE_MAP;
        exitFrame = gSysFrameCount;
        phase = 1;
    } else if (phase == 1 && gGameState == GSTATE_MAP && gSysFrameCount - exitFrame >= 60) {
        nativeBefore = gPaceTitaniaRuns;
        Map_LevelStart_AudioSpecSetup(LEVEL_TITANIA);
        gNextLevel = LEVEL_TITANIA;
        gNextGameState = GSTATE_PLAY;
        phase = 2;
    } else if (phase == 2 && gGameState == GSTATE_PLAY && gCurrentLevel == LEVEL_TITANIA && gGameFrameCount >= 600) {
        FILE* file = fopen("host0:/ge-reentry.done", "w");

        if (file != NULL) {
            fprintf(file, "exit_frame=%u\nreentry_tick=%d\nnative_runs=%u\naudio_active=%d\nme_active=%d\n",
                    exitFrame, (int)gGameFrameCount, gPaceTitaniaRuns - nativeBefore,
                    PspAudioMode_GetActive(), PspAudioMe_IsActive());
            fclose(file);
        }
        phase = 3;
    }
}
#endif

void Pace_Boundary(void) {
#ifdef WORLD_GE_WIDE
    Pace_TitaniaReentry();
#endif
    if (sPaceSaved || sPaceLevel < 0) return;
    if (gPaceActive) {
#ifdef WORLD_GE_WIDE
        if (!sPaceStop)
#endif
        if (gGameState == GSTATE_PLAY && gCurrentLevel == sPaceLevel && gGameFrameCount < sPaceLast) return;
        gPaceActive = 0;
        sPaceSaved = 1;
        Pace_Save();
        return;
    }
    if (gGameState == GSTATE_PLAY && gCurrentLevel == sPaceLevel && gGameFrameCount >= sPaceFirst
#ifndef WORLD_GE_WIDE
        && PspGfxBackend_IsGu() && PspSettings_GetActiveGraphicsQuality() == PSP_GRAPHICS_FAST
#endif
    ) {
        sPaceAudioAtStart = PspAudioMode_GetActive();
        sPaceMeAtStart = PspAudioMe_IsActive();
#ifdef WORLD_GE_WIDE
        Pace_GeOutputStats(sPaceAudioInitial);
#endif
        gPaceActive = 1;
    }
}
