#ifdef NATIVE_WORLD_CENSUS
#include "experiments/native-bolse/mission-census.h"

static void World_CensusTag(void) {
    unsigned pool = gGfxPool - gGfxPools;
    WorldSchedule* schedule = &gWorldSchedules[pool];
    int playerState = gPlayer[0].state;
    unsigned phase = WC_RAILS;
    unsigned boss = gBosses[0].obj.status != OBJ_FREE ? gBosses[0].obj.id : 0;

    if (playerState == PLAYERSTATE_LEVEL_INTRO) phase = WC_INTRO;
    else if (playerState == PLAYERSTATE_LEVEL_COMPLETE || playerState == PLAYERSTATE_NEXT) phase = WC_CLEAR;
    else if (gLevelMode == LEVELMODE_ALL_RANGE) phase = boss ? WC_BOSS : WC_ARENA;

    schedule->tick = gGameFrameCount;
    schedule->phase = phase;
    schedule->boss = boss;
    gMasterDisp->words.w0 = WORLD_CENSUS_COMMAND;
    (gMasterDisp++)->words.w1 = pool;
}
#endif

typedef struct {
    const u16* pixels;
    unsigned width, height;
} WorldScrollTexture;
#include "build/experiments/native-bolse/manual-gen/texture-scroll.inc.c"

static WorldScrollPhase sWorldScrollPhase[WORLD_SCROLL_SLOTS];
_Static_assert(ARRAY_COUNT(sWorldScrollTextures) <= WORLD_SCROLL_SLOTS + 1, "world scroll table capacity");

void World_NoteTextureScroll(const u16* pixels, int width, int height, unsigned mode) {
    unsigned i;
    for (i = 0; sWorldScrollTextures[i].pixels; i++) {
        const WorldScrollTexture* texture = &sWorldScrollTextures[i];
        if (texture->pixels != pixels || texture->width != width || texture->height != height) continue;
        WorldScrollPhase* phase = &sWorldScrollPhase[i];
        if (mode < 2) phase->t = (phase->t + (mode == 0 ? 1 : height - 1)) & (height - 1);
        else phase->s = (phase->s + (mode == 3 ? 1 : width - 1)) & (width - 1);
        break;
    }
}

WorldSchedule gWorldSchedules[GFX_TASK_POOL_COUNT];

static int World_SetupId(u32 address) {
    u32 offset = address - (u32)gRcpSetupDLs;
    return offset < sizeof(gRcpSetupDLs) && offset % sizeof(gRcpSetupDLs[0]) == 0 ?
        offset / sizeof(gRcpSetupDLs[0]) : -1;
}

static int World_IsRunState(const Gfx* cmd) {
    switch (cmd->words.w0 >> 24) {
        case PSP_RENDERER_DL_OP_MTXF:
            return ((cmd->words.w0 >> 16) & 255) == G_MTX_LOAD;
        case (u8)G_TEXTURE:
        case (u8)G_SETGEOMETRYMODE:
        case (u8)G_CLEARGEOMETRYMODE:
        case (u8)G_SETPRIMCOLOR:
        case (u8)G_SETENVCOLOR:
        case (u8)G_SETFOGCOLOR:
        case (u8)G_SETOTHERMODE_H:
            return 1;
        case (u8)G_MOVEWORD:
            return (cmd->words.w0 & 255) == G_MW_FOG || (cmd->words.w0 & 255) == G_MW_NUMLIGHT;
        case (u8)G_MOVEMEM:
            return ((cmd->words.w0 >> 16) & 255) >= G_MV_L0 && ((cmd->words.w0 >> 16) & 255) <= G_MV_L7;
        default:
            return 0;
    }
}

static void World_CloseRun(WorldSchedule* schedule, WorldRun* run, const Gfx* end) {
    const Gfx* next;
    unsigned i;
    u32 overwritten = 0;

    if (!run) return;
    next = schedule->draws[run->first + run->count - 1].call + 1;
    for (i = 0; i < 24 && next < end && overwritten != 0xffffffff; i++, next++) {
        u32 writes;
        if (next->words.w0 == WORLD_SOURCE_COMMAND || next->words.w0 == WORLD_GROUND_COMMAND ||
            World_IsRunState(next)) continue;
        if (!World_ContinuationWrites(next, &writes)) break;
        overwritten |= writes;
    }
    for (i = run->first + run->count; i > run->first;) {
        WorldDraw* draw = &schedule->draws[--i];
        u32 writes = World_ModelWrites(draw->model);
        draw->live = writes & ~overwritten;
        overwritten |= writes;
    }
}

void World_BuildCorneria(Gfx* start, Gfx* end) {
    unsigned pool = gGfxPool - gGfxPools;
    WorldSchedule* schedule = &gWorldSchedules[pool];
    unsigned source = WORLD_SOURCE_OTHER, i;
    Gfx *cmd, *startOfRun = NULL;
    WorldRun* run = NULL;
    int enabled = gCorneriaTrial == WORLD_CORNERIA_TRIAL || gCorneriaTrial == WORLD_CORNERIA_LOG;
    u32 begin;

    schedule->tick = gGameFrameCount;
    schedule->count = schedule->runCount = 0;
    schedule->packUs = 0;
    for (i = 0; i < WORLD_SOURCE_COUNT; i++)
        schedule->candidates[i] = schedule->missing[i] = 0;
    start->words.w0 = WORLD_INFO_COMMAND;
    start->words.w1 = pool;
    if (!enabled) return;
    __builtin_memcpy(schedule->scroll, sWorldScrollPhase, sizeof(schedule->scroll));
    begin = sceKernelGetSystemTimeLow();

    for (cmd = start + 1; cmd < end; cmd++) {
        u32 w0 = cmd->words.w0;
        if (w0 == WORLD_SOURCE_COMMAND) {
            source = cmd->words.w1;
            continue;
        }
        if (World_IsRunState(cmd) ||
            ((w0 >> 16) == ((u32)(u8)G_DL << 8) && World_SetupId(cmd->words.w1) >= 0)) {
            if (!startOfRun) startOfRun = cmd;
            continue;
        }
        if ((w0 >> 16) == ((u32)(u8)G_DL << 8)) {
            int model = World_CorneriaModel((const Gfx*)cmd->words.w1);
            if (model >= 0) {
                schedule->candidates[source]++;
                if (schedule->count == ARRAY_COUNT(schedule->draws)) break;
                if (!run) {
                    Gfx* runStart = startOfRun ? startOfRun : cmd;
                    run = &schedule->runs[schedule->runCount++];
                    *run = (WorldRun) {runStart, *runStart, schedule->count, 0};
                }
                schedule->draws[schedule->count++] = (WorldDraw) {cmd, 0, model, source};
                run->count++;
                continue;
            }
            schedule->missing[source]++;
        }
        World_CloseRun(schedule, run, end);
        run = NULL;
        startOfRun = NULL;
    }
    World_CloseRun(schedule, run, end);

    for (i = 0; i < schedule->runCount; i++) {
        Gfx* call = schedule->runs[i].start;
        call->words.w0 = WORLD_RUN_COMMAND;
        call->words.w1 = (pool << 16) | i;
    }
    schedule->packUs = sceKernelGetSystemTimeLow() - begin;
}
