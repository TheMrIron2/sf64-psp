#include "experiments/native-bolse/mission-census.h"

static int World_OrderedSetup(PspGfxDlContext* ctx, int coverage, int automatic);
static unsigned sCensusSource;
static int sCensusMode;
static u32 sCensusChildTime[PSP_GFX_DL_MAX_DEPTH + 1];

typedef struct {
    WorldCensusKey key;
    u32 start;
} WorldCensusScope;

static void World_CensusMark(const Gfx* cmd) {
    unsigned pool = cmd->words.w1;
    if (pool >= GFX_TASK_POOL_COUNT) return;
    const WorldSchedule* schedule = &gWorldSchedules[pool];
    sCensusMode = World_CensusBegin(schedule->level, schedule->tick, schedule->phase, schedule->boss);
}

static WorldCensusKey World_CensusKeyFor(PspGfxDlContext* ctx, const Gfx* asset, unsigned outcome) {
    u32 material = ctx->combineMode | ((u32)ctx->textureEnabled << 4) |
                   ((u32)ctx->combineUsesTextureAlpha << 5) | (ctx->textureFormat << 6) | (ctx->textureSize << 9) |
                   ((u32)(World_OrderedSetup(ctx, 0, 1) >= 0) << 16) |
                   ((u32)(World_OrderedSetup(ctx, 1, 1) >= 0) << 17);
    return (WorldCensusKey) { (u32)(uintptr_t)asset, sCensusSource, outcome, ctx->geometryMode,
                              ctx->otherModeH, ctx->otherModeL, material };
}

static void World_CensusPoint(PspGfxDlContext* ctx, const Gfx* asset, unsigned outcome) {
    if (!sCensusMode) return;
    WorldCensusKey key = World_CensusKeyFor(ctx, asset, outcome);
    World_CensusRecord(&key, 1, 0, 0);
}

static void World_CensusBolse(const WorldInstance* instance, const Gfx* asset) {
    if (!sCensusMode) return;
    WorldCensusKey key = {
        (u32)(uintptr_t)asset, instance->source, WC_NATIVE, instance->geometry, 0, 0, 0
    };
    World_CensusRecord(&key, 1, 0, 0);
}

static void World_CensusAquasParticles(unsigned count) {
    if (!sCensusMode) return;
    const WorldCensusKey key = { WC_PARTICLE_PACKET, WORLD_SOURCE_EFFECTS, WC_NATIVE_PARTICLES, 0, 0, 0, 0 };
    World_CensusRecord(&key, count, 0, 0);
}

static void World_CensusOpen(WorldCensusScope* scope, PspGfxDlContext* ctx, const Gfx* asset,
                             unsigned depth, unsigned outcome) {
    scope->key = World_CensusKeyFor(ctx, asset, outcome);
    sCensusChildTime[depth] = 0;
    scope->start = sCensusMode == 2 ? sceKernelGetSystemTimeLow() : 0;
}

static void World_CensusClose(const WorldCensusScope* scope, unsigned depth, unsigned visits) {
    u32 elapsed = sCensusMode == 2 ? sceKernelGetSystemTimeLow() - scope->start : 0;
    u32 children = sCensusChildTime[depth];
    if (depth) sCensusChildTime[depth - 1] += elapsed;
    World_CensusRecord(&scope->key, visits, sCensusMode == 2, elapsed > children ? elapsed - children : 0);
}

static unsigned World_CensusCallKind(const Gfx* child) {
    uintptr_t offset = (uintptr_t)child - (uintptr_t)gRcpSetupDLs;
    if (offset < PSP_RETAINED_SETUP_ROWS * sizeof(gRcpSetupDLs[0]) && offset % sizeof(gRcpSetupDLs[0]) == 0)
        return WC_SETUP;
    return World_OrderedModel(child) >= 0 ? WC_BOUNDARY : WC_UNBAKED;
}
