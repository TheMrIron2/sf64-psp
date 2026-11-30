#include <pspdisplay.h>
#include <psppower.h>
#include "src/psp/audio_me.h"
#include "src/psp/audio_mode.h"

extern int Bench_SimulationFrame(void);

typedef struct {
    unsigned tick, interval, frontend, pack, runs, clips, state, light, space, slots, compatibility;
    unsigned ground, groundFallback, groundStrips, indices, culled, expanded, coverage;
    u16 native[WORLD_SOURCE_COUNT], candidates[WORLD_SOURCE_COUNT], missing[WORLD_SOURCE_COUNT];
} CorneriaSample;

static CorneriaSample sSamples[3600];
static const unsigned sImageTicks[] = {2320, 2780, 2850, 2925};
static u16 sImages[ARRAY_COUNT(sImageTicks)][272][480];
static unsigned sImageCaptured[ARRAY_COUNT(sImageTicks)];
static unsigned sSampleCount, sLastPresentation;
static int sCaptureArmed;

int Bench_Scene(void) { return 'c'; }

void Bench_Arm(void) {
    FILE* file = fopen("host0:/corneria-mode.txt", "r");
    int mode = file ? fgetc(file) : '1';
    gCorneriaTrial = mode == '0' ? WORLD_CORNERIA_STOCK : WORLD_CORNERIA_TRIAL;
    gWorldExpanded = mode != 'b';
    if (file) fclose(file);
    scePowerSetClockFrequency(333, 333, 166);
    PspFrameScheduler_SetPresentationHz(60);
    PspAudioMode_Request(PSP_AUDIO_ASYNC);
    sCaptureArmed = 1;
}

static void Corneria_CaptureImage(void) {
    int stride, format, y;
    unsigned i, tick = gWorldStats.tick;
    const u16* buffer;
    if (!sCaptureArmed || !gWorldStats.schedule) return;
    for (i = 0; i < ARRAY_COUNT(sImageTicks); i++) {
        if (tick < sImageTicks[i] || tick > sImageTicks[i] + 2 || sImageCaptured[i]) continue;
        buffer = PspGfxDevice_GetOverlayFrameBuffer(&stride, &format);
        if (!buffer || stride < 480 || format != PSP_DISPLAY_PIXEL_FORMAT_565) return;
        buffer = (const u16*)((uintptr_t)buffer | 0x40000000);
        for (y = 0; y < 272; y++) __builtin_memcpy(sImages[i][y], buffer + y * stride, 960);
        sImageCaptured[i] = tick;
    }
}

static void Corneria_SaveCapture(void) {
    unsigned i, j;
    FILE* file = fopen("host0:/corneria-run.csv", "w");
    if (!file) return;
    fputs("tick,interval,frontend,pack,runs,clip,state,light,space,slots,compatibility,ground,ground_fallback,ground_strips,indices,culled,expanded,coverage", file);
    const char* names[] = {"other", "player", "actor", "scenery", "reflected", "ground_source",
                           "boss", "effects", "shots", "sprites", "items", "hud", "backdrop", "player_details"};
    for (j = 0; j < WORLD_SOURCE_COUNT; j++)
        fprintf(file, ",native_%s,candidate_%s,missing_%s", names[j], names[j], names[j]);
    fputc('\n', file);
    for (i = 0; i < sSampleCount; i++) {
        const CorneriaSample* r = &sSamples[i];
        fprintf(file, "%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u", r->tick, r->interval,
            r->frontend, r->pack, r->runs, r->clips, r->state, r->light, r->space, r->slots, r->compatibility,
            r->ground, r->groundFallback, r->groundStrips, r->indices, r->culled, r->expanded, r->coverage);
        for (j = 0; j < WORLD_SOURCE_COUNT; j++) fprintf(file, ",%u,%u,%u", r->native[j], r->candidates[j], r->missing[j]);
        fputc('\n', file);
    }
    fclose(file);
    for (i = 0; i < ARRAY_COUNT(sImageTicks); i++) {
        char path[80];
        if (!sImageCaptured[i]) continue;
        snprintf(path, sizeof(path), "host0:/corneria-view-%u.rgb565", sImageCaptured[i]);
        file = fopen(path, "wb");
        if (file) {
            fwrite(sImages[i], 1, sizeof(sImages[i]), file);
            fclose(file);
        }
    }
#ifdef NATIVE_CORNERIA_PROFILE
    extern void World_SaveCompatibilityProfile(void);
    World_SaveCompatibilityProfile();
#endif
    file = fopen("host0:/corneria-done.txt", "w");
    if (file) {
        fprintf(file, "%u\n", sSampleCount);
        fclose(file);
    }
}

static void Corneria_CaptureRow(unsigned frontend) {
    WorldStats* stats = &gWorldStats;
    unsigned now = sceKernelGetSystemTimeLow(), i;
    CorneriaSample* sample;
    if (!sCaptureArmed) return;
    if (!stats->schedule || (int)stats->tick < 2000 || Bench_SimulationFrame() < 0 ||
        scePowerGetCpuClockFrequencyInt() != 333 || PspAudioMode_GetActive() != PSP_AUDIO_ASYNC ||
        !PspAudioMe_IsActive()) {
        sLastPresentation = 0;
        return;
    }
    if (sLastPresentation) {
        sample = &sSamples[sSampleCount++];
        *sample = (CorneriaSample) {
            stats->tick, now - sLastPresentation, frontend, stats->packUs, stats->runs,
            stats->rejectedClip, stats->rejectedState, stats->rejectedLight, stats->rejectedSpace, stats->restoredSlots,
            stats->compatibilityLeaves, stats->groundNative, stats->groundFallback, stats->groundSoftware, stats->indices, stats->culled, stats->expandedMeshes, stats->coverageMeshes,
        };
        for (i = 0; i < WORLD_SOURCE_COUNT; i++) {
            sample->native[i] = stats->nativeBySource[i];
            sample->candidates[i] = stats->schedule->candidates[i];
            sample->missing[i] = stats->schedule->missing[i];
        }
    }
    sLastPresentation = now;
    if (stats->tick >= 3000 || sSampleCount == ARRAY_COUNT(sSamples)) {
        sCaptureArmed = 0;
        Corneria_SaveCapture();
    }
}
