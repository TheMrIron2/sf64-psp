#ifndef BOLSE_WORLD_H
#define BOLSE_WORLD_H
unsigned int sceKernelGetSystemTimeLow(void);
#define WORLD_COMMAND 0x00424f53U
#define WORLD_REGION_COMMAND 0x00574f52U
#define WORLD_REGION_END 0xffffffffU
#define WORLD_SCENERY_COMMAND 0x0053434eU
#define WORLD_SCENERY_INFO 0xffffU
#define WORLD_GROUND_COMMAND 0x00475244U
extern int gWorldMode;
enum { WORLD_CORNERIA_STOCK, WORLD_CORNERIA_TRIAL, WORLD_CORNERIA_LOG, WORLD_CORNERIA_RETAINED,
       WORLD_CORNERIA_MODE_COUNT };
extern volatile int gCorneriaTrial;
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
int World_SceneryModel(const Gfx* child);
typedef struct {
    const Gfx* marker;
    const Mtx* matrix;
    u16 model;
} WorldSceneryInstance;
typedef struct {
    WorldSceneryInstance instances[192];
    unsigned count, packUs, pool, enabled, tick;
} WorldSceneryPacket;
extern WorldSceneryPacket gWorldSceneryPackets[GFX_TASK_POOL_COUNT];
typedef struct {
    unsigned prep, pack, draws, indices, materials, passes, missed, objects, interp, worldUs;
    unsigned region, corneriaTrial, nativeLeaves, streamedLeaves, compatibilityLeaves, restoredSlots;
    unsigned sceneryRuns, sceneryObjects, sceneryClip, sceneryPackUs, sceneryTick, sceneryCandidates, scenerySeen;
} WorldStats;
extern WorldStats gWorldStats;
void World_ResetStats(void);
int World_Enabled(void);
int World_RegionEnabled(void);
void World_Build(Gfx* start, Gfx** end, u32 startTime);
#endif
