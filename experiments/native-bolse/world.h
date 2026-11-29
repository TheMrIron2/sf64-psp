#ifndef BOLSE_WORLD_H
#define BOLSE_WORLD_H
unsigned int sceKernelGetSystemTimeLow(void);
#define WORLD_COMMAND 0x00424f53U
extern int gWorldMode;
typedef struct {
    const Mtx* matrix;
    const Light* light;
    u32 prim, env, geometry, textureScale;
    u16 model;
    u8 setup, ground;
} WorldInstance;
typedef struct {
    WorldInstance instances[384];
    s16 arc[34][3];
    int count, tick, hasFog;
    u32 fog, shieldPhase;
    u32 prep, pack, gameDraw, signature;
} WorldPacket;
extern WorldPacket gWorldPackets[GFX_TASK_POOL_COUNT];
int World_Model(const Gfx* child);
typedef struct {
    unsigned prep, pack, draws, indices, materials, passes, missed, objects, interp, worldUs;
} WorldStats;
extern WorldStats gWorldStats;
void World_ResetStats(void);
int World_Enabled(void);
void World_Build(Gfx* start, Gfx** end, u32 startTime);
#endif
