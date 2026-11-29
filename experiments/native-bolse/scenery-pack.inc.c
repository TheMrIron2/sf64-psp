#include "experiments/native-bolse/world.h"
extern int PspSettings_UseFastGraphics(void);

WorldSceneryPacket gWorldSceneryPackets[GFX_TASK_POOL_COUNT];

static WorldSceneryPacket* World_SceneryBegin(int cullDirection) {
    unsigned pool;
    WorldSceneryPacket* packet;
    int mode;
    if (gCurrentLevel != LEVEL_CORNERIA || gLevelMode != LEVELMODE_ON_RAILS || cullDirection <= 0 ||
        gCamCount != 1 || !PspSettings_UseFastGraphics()) return NULL;

    pool = gGfxPool - gGfxPools;
    packet = &gWorldSceneryPackets[pool];
    mode = gCorneriaTrial;
    packet->enabled = mode == WORLD_CORNERIA_TRIAL || mode == WORLD_CORNERIA_LOG;
    packet->count = packet->packUs = 0;
    packet->tick = gGameFrameCount;
    packet->pool = pool;
    gMasterDisp->words.w0 = WORLD_SCENERY_COMMAND;
    (gMasterDisp++)->words.w1 = (pool << 16) | WORLD_SCENERY_INFO;
    return packet->enabled ? packet : NULL;
}

static void World_SceneryAppend(WorldSceneryPacket* packet, Gfx* marker, u32 startUs) {
    const u32 matrixCommand = ((u32) PSP_RENDERER_DL_OP_MTXF << 24) | (G_MTX_LOAD << 16) | sizeof(Mtx);
    int model = -1;
    if (gMasterDisp == marker + 3 && marker[1].words.w0 == matrixCommand &&
        marker[2].words.w0 == ((u32) (u8) G_DL << 24) && packet->count < ARRAY_COUNT(packet->instances)) {
        model = World_SceneryModel((const Gfx*) marker[2].words.w1);
    }
    if (model >= 0) {
        unsigned index = packet->count++;
        packet->instances[index] = (WorldSceneryInstance) {
            marker, (const Mtx*) marker[1].words.w1, model,
        };
        marker->words.w0 = WORLD_SCENERY_COMMAND;
        marker->words.w1 = (packet->pool << 16) | index;
    }
    packet->packUs += sceKernelGetSystemTimeLow() - startUs;
}
