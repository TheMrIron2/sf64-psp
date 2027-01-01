#include "experiments/frame-pacing/trace.h"
#include "src/psp/command_source.h"

extern int gGeTerrainMode;

static struct {
    unsigned at, clipped, shared, submitted;
    unsigned native, culled, fallback, draws, inputs, rejected, reason;
} sTitaniaSample;

#define TITANIA_COUNT(field, count) (sTitaniaSample.field += (count))

static void Pace_TitaniaBegin(PspGfxDlContext* ctx) {
    if (!gPaceActive) return;
    __builtin_memset(&sTitaniaSample, 0, sizeof(sTitaniaSample));
    sTitaniaSample.at = sceKernelGetSystemTimeLow();
    sTitaniaSample.clipped = ctx->stats.clippedTriangleCount;
    sTitaniaSample.shared = ctx->stats.sharedClipTriangleCount;
    sTitaniaSample.submitted = ctx->stats.drawVertexCount;
    sPspTitaniaLoads = 0;
    sPspTitaniaCounting = 1;
}

static void Pace_TitaniaEnd(PspGfxDlContext* ctx) {
    if (!sPspTitaniaCounting) return;
    sPspTitaniaCounting = 0;
    PACE_EVENT(PACE_GE_TERRAIN, sceKernelGetSystemTimeLow() - sTitaniaSample.at, sPspTitaniaLoads,
               ctx->stats.clippedTriangleCount - sTitaniaSample.clipped,
               ctx->stats.sharedClipTriangleCount - sTitaniaSample.shared,
               ctx->stats.drawVertexCount - sTitaniaSample.submitted);
    PACE_EVENT(PACE_GE_ADMIT, sTitaniaSample.native, sTitaniaSample.culled, sTitaniaSample.fallback,
               sTitaniaSample.draws, sTitaniaSample.rejected);
    PACE_EVENT(PACE_GE_INPUTS, sTitaniaSample.inputs, sTitaniaSample.reason, 0, 0, 0);
}

static unsigned sTitaniaSourceUs[PSP_COMMAND_SOURCE_COUNT];
static unsigned sTitaniaSource, sTitaniaSourceStart;

static void Pace_TitaniaSource(unsigned id) {
    unsigned now = sceKernelGetSystemTimeLow();

    sTitaniaSourceUs[sTitaniaSource] += now - sTitaniaSourceStart;
    sTitaniaSourceStart = now;
    sTitaniaSource = id < PSP_COMMAND_SOURCE_COUNT ? id : PSP_COMMAND_SOURCE_UNATTRIBUTED;
}

static void Pace_TitaniaSourcesEnd(void) {
    unsigned* u = sTitaniaSourceUs;

    Pace_TitaniaSource(PSP_COMMAND_SOURCE_UNATTRIBUTED);
    PACE_EVENT(PACE_GE_SCENE, u[PSP_COMMAND_SOURCE_GROUND],
               u[PSP_COMMAND_SOURCE_SCENERY] + u[PSP_COMMAND_SOURCE_SPRITE] + u[PSP_COMMAND_SOURCE_ACTOR] +
                    u[PSP_COMMAND_SOURCE_ITEM] + u[PSP_COMMAND_SOURCE_BOSS],
               u[PSP_COMMAND_SOURCE_PLAYER] + u[PSP_COMMAND_SOURCE_PLAYER_DETAILS] +
                    u[PSP_COMMAND_SOURCE_PLAYER_REFLECTION],
               u[PSP_COMMAND_SOURCE_EFFECTS] + u[PSP_COMMAND_SOURCE_EFFECTS_REFLECTION] + u[PSP_COMMAND_SOURCE_SHOTS],
               u[PSP_COMMAND_SOURCE_BACKDROP] + u[PSP_COMMAND_SOURCE_STARFIELD] + u[PSP_COMMAND_SOURCE_HUD]);
    if (Pace_TitaniaFixture() || (Pace_ActorOptions() & PACE_TIMING_ONLY)) {
        PACE_EVENT(PACE_TITANIA_OBJECT_SOURCES, u[PSP_COMMAND_SOURCE_SCENERY], u[PSP_COMMAND_SOURCE_ACTOR],
                   u[PSP_COMMAND_SOURCE_BOSS], u[PSP_COMMAND_SOURCE_SPRITE], u[PSP_COMMAND_SOURCE_ITEM]);
    }
}
