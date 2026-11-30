#include "experiments/native-bolse/world.h"

extern Gfx gRcpSetupDLs[][9];
extern void World_Fallback(int level, const char* reason, const char* name, const Gfx* target,
                           u32 w0, u32 w1, int setup);

static int World_TryRegionMarker(PspGfxDlContext* ctx, const Gfx* cmd) {
    if (cmd->words.w0 != WORLD_REGION_COMMAND) return 0;
    ctx->worldRegion = cmd->words.w1 != WORLD_REGION_END && PspSettings_UseFastGraphics();
    if (ctx->worldRegion) {
        ctx->worldLevel = cmd->words.w1;
        ctx->worldSetup = -1;
        gWorldStats.region = 1;
        gWorldStats.level = ctx->worldLevel;
    }
    return 1;
}

static void World_TrackCall(PspGfxDlContext* ctx, const Gfx* cmd, const Gfx* child) {
    uintptr_t offset = (uintptr_t) child - (uintptr_t) gRcpSetupDLs;
    if (offset < PSP_RETAINED_SETUP_ROWS * sizeof(gRcpSetupDLs[0]) && offset % sizeof(gRcpSetupDLs[0]) == 0)
        ctx->worldSetup = offset / sizeof(gRcpSetupDLs[0]);
    ctx->worldCall = cmd;
}

static int World_RejectLeaf(PspGfxDlContext* ctx, const Gfx* child, const char* name, const char* reason) {
    if (ctx->worldRegion && name && gWorldStats.corneriaTrial == WORLD_CORNERIA_LOG) {
        const Gfx* call = ctx->worldCall;
        World_Fallback(ctx->worldLevel, reason, name, child, call->words.w0, call->words.w1, ctx->worldSetup);
    }
    return 0;
}

static void World_CompatibilityLeaf(PspGfxDlContext* ctx, const Gfx* dl, const Gfx* cmd, const char* reason) {
    u32 count;
    u32 slot;
    gWorldStats.compatibilityLeaves++;
    if (gWorldStats.corneriaTrial != WORLD_CORNERIA_LOG) return;
    slot = PspGfxRetainedSource_Find(dl, &count);
    if (slot < PSP_RETAINED_CACHE_SLOTS && sRetainedExperimentNames[slot]) return;
    World_Fallback(ctx->worldLevel, reason, NULL, dl, cmd->words.w0, cmd->words.w1, ctx->worldSetup);
}
