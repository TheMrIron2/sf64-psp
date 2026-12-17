#include "src/psp/audio_output.h"

int gGeTerrainCapture, gGeTerrainMode;
static unsigned sGeTick, sGeReplay;
static int sGeSteer;
static unsigned sGeImageTicks[] = {540, 925, 1070
#ifdef WORLD_GE_WIDE
    , 1040, 1060
#endif
};
static u16 sGeImages[2][sizeof(sGeImageTicks) / sizeof(sGeImageTicks[0])][272][480];
static unsigned sGeImageReady[2][sizeof(sGeImageTicks) / sizeof(sGeImageTicks[0])];
static unsigned sGeImageFrameTicks[2][sizeof(sGeImageTicks) / sizeof(sGeImageTicks[0])];

#ifdef WORLD_GE_WIDE
unsigned Pace_GeReplay(void) {
    return sGeReplay;
}

int ActorAudit_Sample(unsigned* replay) {
    *replay = sGeReplay;
    return Pace_TitaniaAudit() && sGeTick % ACTOR_AUDIT_STRIDE == 0;
}
#endif

int Pace_GeSteering(void) {
#ifdef WORLD_GE_WIDE
    if (Pace_TitaniaFixture()) return sGeSteer;
#endif
    return sGeSteer && gPaceActive;
}

void Pace_GeDispatch(unsigned tick, unsigned replay, unsigned signature) {
    sGeTick = tick;
    sGeReplay = replay;
    PACE_EVENT(PACE_GE_SIGNATURE, tick, replay, signature, PspAudioOutput_GetQueuedBytes(), 0);
#ifdef WORLD_GE_WIDE
    if (Pace_TitaniaFixture() && !replay && !(tick & 7)) {
        unsigned audio[6], signal[3];

        Pace_GeOutputStats(audio);
        Pace_GePcmStats(signal);
        PACE_EVENT(PACE_TITANIA_AUDIO, audio[1], audio[3], audio[4], audio[5], PspAudioMe_GetLastError());
        PACE_EVENT(PACE_TITANIA_PCM, signal[0], signal[1], signal[2], 0, 0);
    }
#endif
}

static void Pace_GeImage(void) {
#ifdef WORLD_GE_WIDE
    int replaySeries = sGeReplay && (Pace_ActorOptions() & PACE_RETAINED_REPLAY_IMAGES);

    if (!gPaceActive || (sGeReplay && !sGeSteer && !replaySeries)) return;
    if (replaySeries && (sGeTick < sGeImageTicks[1] - 3 || sGeTick >= sGeImageTicks[1] + 30)) return;
#else
    const int replaySeries = 0;

    if (!gPaceActive || (sGeReplay && !sGeSteer)) return;
#endif

    for (unsigned i = 0; i < sizeof(sGeImageTicks) / sizeof(sGeImageTicks[0]); i++) {
        int stride, format;
        const u16* pixels;

        if (sGeImageReady[sGeReplay][i] ||
            (!replaySeries && (!sGeImageTicks[i] || sGeTick != sGeImageTicks[i]))) continue;
        pixels = PspGfxDevice_GetOverlayFrameBuffer(&stride, &format);
        if (!pixels || stride < 480 || format != PSP_DISPLAY_PIXEL_FORMAT_565) {
            void* framebuffer = NULL;

            if (sceDisplayGetFrameBuf(&framebuffer, &stride, &format, PSP_DISPLAY_SETBUF_IMMEDIATE) < 0 ||
                !framebuffer || stride < 480 || format != PSP_DISPLAY_PIXEL_FORMAT_565) return;
            pixels = framebuffer;
        }
        pixels = (const u16*)((uintptr_t)pixels | 0x40000000);
        for (unsigned y = 0; y < 272; y++) {
            __builtin_memcpy(sGeImages[sGeReplay][i][y], pixels + y * stride, sizeof(sGeImages[0][i][y]));
        }
        sGeImageReady[sGeReplay][i] = 1;
        sGeImageFrameTicks[sGeReplay][i] = sGeTick;
        break;
    }
}

static void Pace_GeSaveImages(void) {
    for (unsigned replay = 0; replay < 2; replay++) {
        for (unsigned i = 0; i < sizeof(sGeImageTicks) / sizeof(sGeImageTicks[0]); i++) {
            char path[40];
            FILE* file;

            if (!sGeImageReady[replay][i]) continue;
            snprintf(path, sizeof(path), "host0:/ge-view-%u%s.rgb565",
                     sGeImageFrameTicks[replay][i], replay ? "-replay" : "");
            file = fopen(path, "wb");
            if (!file) continue;
            fwrite(sGeImages[replay][i], sizeof(sGeImages[0][i]), 1, file);
            fclose(file);
        }
    }
}
