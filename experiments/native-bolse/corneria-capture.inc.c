#include <pspdisplay.h>
#include <psppower.h>
#include "src/psp/audio_me.h"
#include "src/psp/audio_mode.h"

#include "experiments/native-bolse/hud-capture.h"

extern int Bench_SimulationFrame(void);
extern Gfx gRcpSetupDLs[][9];

HudCapture gHudCapture;
int gHudCaptureEnabled, gHudDetailed, gHudNative = 1;
unsigned gHudCaptureTick;
static int sCaptureHud, sHudProfile, sHudAspect, sMeteo, sMeteoViewport;
static void Bench_SaveImages(void);
#include "experiments/native-bolse/aquas-capture.inc.c"

static void HudCapture_Begin(const SPTask* task) {
    unsigned pool = task ? Graphics_GetTaskPool(task) : GFX_TASK_POOL_COUNT;
    gHudCaptureTick = pool < GFX_TASK_POOL_COUNT ? gWorldSchedules[pool].tick : 0;
    gHudCaptureEnabled = sCaptureHud && gHudCaptureTick >= 1600 && gHudCaptureTick <= 1850;
    if (sMeteo && gHudCaptureTick >= 2288 && gHudCaptureTick <= 2600) gHudCaptureEnabled = 1;
    if (gAquasMode && gHudCaptureTick >= AQ_FIRST && gHudCaptureTick <= AQ_LAST) gHudCaptureEnabled = 1;
    if (sMeteoViewport && gHudCaptureTick >= 2300) {
        int aspect = gHudCaptureTick >= 2390 ? 2 : 1;
        if (aspect != sHudAspect) {
            sHudAspect = aspect;
            PspSettings_SetDisplayMode(aspect == 1 ? N64PSP_DISPLAY_PSP_320X240 : N64PSP_DISPLAY_PSP_362X272);
        }
    }
    gHudDetailed = gHudCaptureEnabled && sHudProfile &&
                   (gHudCaptureTick == 1661 || gHudCaptureTick % 7 == 0);
    gHudCapture = (HudCapture){0};
    if (sCaptureHud && gHudCaptureEnabled && !sHudProfile) {
        int aspect = gHudCaptureTick >= 1790 ? 2 : gHudCaptureTick >= 1700;
        if (aspect != sHudAspect) {
            sHudAspect = aspect;
            PspSettings_SetDisplayMode(aspect == 1 ? N64PSP_DISPLAY_PSP_320X240 : N64PSP_DISPLAY_PSP_362X272);
        }
    }
}

typedef struct {
    unsigned tick, interval, frontend, pack, runs, clips, state, light, space, slots, compatibility;
    unsigned ground, groundFallback, groundStrips, indices, culled, expanded, coverage;
    unsigned clipPlanUs, clipFallbackUs, rescued, clippedVertices, allRangeGround;
    unsigned clipW, clipNear, clipFar, clipSide, compatibilityVertices, geDraws;
    HudCapture hud;
    unsigned signature, displayMode;
    u16 native[WORLD_SOURCE_COUNT], candidates[WORLD_SOURCE_COUNT], missing[WORLD_SOURCE_COUNT];
} CorneriaSample;

static CorneriaSample sSamples[3600];
static unsigned sImageTicks[] = {2320, 2780, 2850, 2925};
static u16 sImages[ARRAY_COUNT(sImageTicks)][272][480];
static unsigned sImageCaptured[ARRAY_COUNT(sImageTicks)];
static unsigned sSampleCount, sLastPresentation;
static int sCaptureArmed, sCaptureArena;
int Bench_Arena(void) { return sCaptureArena; }

static int Bench_ReadMode(void);
static int Bench_IsAquas(int mode) {
    return mode == 'x' || mode == 'y' || mode == 'z' || mode == 'w' || mode == 't' ||
           mode == 'a' || mode == 'p' || mode == 'q' || mode == 'r' || mode == 's';
}
int Bench_Scene(void) {
    int mode = Bench_ReadMode();
    return Bench_IsAquas(mode) ? 'a' : (mode == 'm' || mode == 'n' || mode == 'd') ? 'm' : 'c';
}

static int Bench_ReadMode(void) {
    FILE* file = fopen("host0:/corneria-mode.txt", "r");
    int mode = file ? fgetc(file) : '1';
    if (file) fclose(file);
    return mode;
}

static int Bench_IsHudMode(int mode) {
    return mode == 'h' || mode == 'j' || mode == 'u' || mode == 'v';
}

int Bench_BootLevel(void) {
    int mode = Bench_ReadMode();
    if (Bench_IsAquas(mode)) return LEVEL_AQUAS;
    if (mode == 'm' || mode == 'n' || mode == 'd') return LEVEL_METEO;
    return Bench_IsHudMode(mode) ? LEVEL_CORNERIA : -1;
}

void Bench_Arm(void) {
    int mode = Bench_ReadMode();
    gAquasMode = Bench_IsAquas(mode) ? mode : 0;
    sMeteo = mode == 'm' || mode == 'n' || mode == 'd';
    sMeteoViewport = mode == 'd';
    if (sMeteo) {
        sImageTicks[0] = 2310;
        sImageTicks[1] = 2360;
        sImageTicks[2] = 2440;
        sImageTicks[3] = 2490;
    }
    gCorneriaTrial = mode == '0' || mode == 'm' || mode == 'x' ? WORLD_CORNERIA_STOCK : WORLD_CORNERIA_TRIAL;
    gWorldExpanded = mode != 'b';
    gWorldPreparedState = mode != 'x' && mode != 'y' && mode != 'z';
    gWorldClipEnabled = mode != 'k';
    sCaptureArena = mode == 'k' || mode == 'g';
    sCaptureHud = Bench_IsHudMode(mode);
    sHudProfile = mode == 'u' || mode == 'v';
    gHudNative = mode != 'h' && mode != 'u';
    if (sCaptureHud) {
        sImageTicks[0] = 1661;
        sImageTicks[1] = 1680;
        sImageTicks[2] = 1720;
        sImageTicks[3] = 1840;
    }
    if (sCaptureArena) {
        sImageTicks[0] = 1720;
        sImageTicks[1] = 1790;
        sImageTicks[2] = 1860;
        sImageTicks[3] = 1908;
    }
    scePowerSetClockFrequency(333, 333, 166);
    PspFrameScheduler_SetPresentationHz(60);
    PspAudioMode_Request(PSP_AUDIO_ASYNC);
    sCaptureArmed = 1;
    if (gAquasMode) {
        sCaptureArmed = mode == 'z' || mode == 't' || mode == 'a' || mode == 'p' || mode == 'q' || mode == 'r' || mode == 's';
        sImageTicks[0] = 3760;
        sImageTicks[1] = 3780;
        sImageTicks[2] = 3820;
        sImageTicks[3] = 3851;
    }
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

static void Bench_SaveImages(void) {
    for (unsigned i = 0; i < ARRAY_COUNT(sImageTicks); i++) {
        char path[80];
        if (!sImageCaptured[i]) continue;
        snprintf(path, sizeof(path), "host0:/corneria-view-%u.rgb565", sImageCaptured[i]);
        FILE* file = fopen(path, "wb");
        if (file) {
            fwrite(sImages[i], 1, sizeof(sImages[i]), file);
            fclose(file);
        }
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
    fputs(",clip_plan_us,clip_compat_us,rescued,clipped_vertices,allrange_ground,clip_w,clip_near,clip_far,clip_side,compat_vertices,ge_draws", file);
    fputs(",rectangles,sprites,glyphs,commands,draws,rect_us,emit_us,state_us,lookup_us,convert_us,flush_us,atlas_us,"
          "prepares,converts,largest_upload_us,largest_upload,ge_primitives,strip_rows,signature,display_mode\n", file);
    for (i = 0; i < sSampleCount; i++) {
        const CorneriaSample* r = &sSamples[i];
        fprintf(file, "%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u", r->tick, r->interval,
            r->frontend, r->pack, r->runs, r->clips, r->state, r->light, r->space, r->slots, r->compatibility,
            r->ground, r->groundFallback, r->groundStrips, r->indices, r->culled, r->expanded, r->coverage);
        for (j = 0; j < WORLD_SOURCE_COUNT; j++) fprintf(file, ",%u,%u,%u", r->native[j], r->candidates[j], r->missing[j]);
        fprintf(file, ",%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u", r->clipPlanUs, r->clipFallbackUs, r->rescued,
                r->clippedVertices, r->allRangeGround, r->clipW, r->clipNear, r->clipFar, r->clipSide,
                r->compatibilityVertices, r->geDraws);
        const HudCapture* h = &r->hud;
        fprintf(file, ",%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%x,%u,%u,%u,%u\n",
                h->rectangles, h->sprites, h->glyphs, h->commands, h->draws, h->rectUs, h->emitUs, h->stateUs,
                h->lookupUs, h->convertUs, h->flushUs, h->atlasUs, h->prepares, h->converts, h->largestUploadUs,
                h->largestUpload ? h->largestUpload - (unsigned)(uintptr_t)gRcpSetupDLs : 0, h->gePrimitives, h->stripRows, r->signature, r->displayMode);
    }
    fclose(file);
    Bench_SaveImages();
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
    if (!stats->schedule || (int)stats->tick < (sMeteo ? 2288 : sCaptureHud ? 1600 : sCaptureArena ? 1695 : 2000) ||
        (!sCaptureHud && !sCaptureArena && Bench_SimulationFrame() < 0) ||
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
            stats->clipPlanUs, stats->clipFallbackUs, stats->rescued, stats->clippedVertices, stats->allRangeGround,
            stats->clipW, stats->clipNear, stats->clipFar, stats->clipSide, stats->compatibilityVertices, stats->draws,
            gHudCapture, stats->schedule->signature, PspDisplay_GetConfig()->mode,
        };
        for (i = 0; i < WORLD_SOURCE_COUNT; i++) {
            sample->native[i] = stats->nativeBySource[i];
            sample->candidates[i] = stats->schedule->candidates[i];
            sample->missing[i] = stats->schedule->missing[i];
        }
    }
    sLastPresentation = now;
    if (stats->tick >= (sMeteo ? 2594 : sCaptureHud ? 1848 : sCaptureArena ? 1915 : 3000) || sSampleCount == ARRAY_COUNT(sSamples)) {
        sCaptureArmed = 0;
        Corneria_SaveCapture();
    }
}
