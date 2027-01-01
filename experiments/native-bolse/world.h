#ifndef BOLSE_WORLD_H
#define BOLSE_WORLD_H
unsigned int sceKernelGetSystemTimeLow(void);
#define WORLD_COMMAND 0x00424f53U
#define WORLD_REGION_COMMAND 0x00574f52U
#define WORLD_REGION_END 0xffffffffU
#define WORLD_RUN_COMMAND 0x0057524eU
#define WORLD_INFO_COMMAND 0x0057494eU
#define WORLD_SOURCE_COMMAND 0x00535243U
#define WORLD_GROUND_COMMAND 0x00475244U
#define WORLD_MISSION_COMMAND 0x004d534eU
#define WORLD_CENSUS_COMMAND 0x0043454eU
enum { WORLD_POLICY_ORDERED = 1, WORLD_POLICY_CENSUS = 2, WORLD_POLICY_BOLSE = 4 };
unsigned World_MissionFlags(int level);
const char* World_MissionLabel(int level);
extern int gWorldMode;
enum { WORLD_CORNERIA_STOCK, WORLD_CORNERIA_TRIAL, WORLD_CORNERIA_LOG, WORLD_CORNERIA_RETAINED,
       WORLD_CORNERIA_MODE_COUNT };
extern volatile int gCorneriaTrial;
extern int gWorldExpanded;
extern int gWorldClipEnabled;
extern int gWorldPreparedState;
typedef struct {
    const Mtx* matrix;
    const Light* light;
    u32 prim, env, geometry, textureScale;
    u16 model;
    u8 setup, ground, source;
} WorldInstance;
typedef struct {
    WorldInstance instances[384];
    s16 arc[34][3];
    int count, tick, hasFog;
    u32 fog, shieldPhase;
    u32 prep, pack, gameDraw, signature;
} WorldPacket;
extern Gfx gWorldBolseTail[GFX_TASK_POOL_COUNT][21];
extern WorldPacket gWorldPackets[GFX_TASK_POOL_COUNT];
int World_BolseModel(const Gfx* child);

enum {
    WORLD_SOURCE_OTHER, WORLD_SOURCE_PLAYER, WORLD_SOURCE_ACTOR, WORLD_SOURCE_SCENERY,
    WORLD_SOURCE_REFLECTED, WORLD_SOURCE_GROUND, WORLD_SOURCE_BOSS, WORLD_SOURCE_EFFECTS,
    WORLD_SOURCE_SHOTS, WORLD_SOURCE_SPRITE, WORLD_SOURCE_ITEM, WORLD_SOURCE_HUD,
    WORLD_SOURCE_BACKDROP, WORLD_SOURCE_PLAYER_DETAILS, WORLD_SOURCE_COUNT
};
typedef struct {
    const Gfx* call;
    u32 live;
    u16 model;
    u8 source;
} WorldDraw;
typedef struct {
    Gfx* start;
    Gfx head;
    u16 first, count;
} WorldRun;
enum { WORLD_SCROLL_SLOTS = 8 };
typedef struct {
    u8 s, t;
} WorldScrollPhase;
void World_NoteTextureScroll(const u16* pixels, int width, int height, unsigned mode);

typedef struct {
    WorldDraw draws[512];
    WorldRun runs[512];
    unsigned count, runCount, packUs, tick, phase, boss, level, signature;
    WorldScrollPhase scroll[WORLD_SCROLL_SLOTS];
    u16 candidates[WORLD_SOURCE_COUNT], missing[WORLD_SOURCE_COUNT];
} WorldSchedule;
extern WorldSchedule gWorldSchedules[GFX_TASK_POOL_COUNT];
int World_OrderedModel(const Gfx* child);
int World_UsesModel(unsigned model, int level);
u32 World_ModelWrites(unsigned model);
int World_ContinuationWrites(const Gfx* cmd, u32* writes);
void World_BuildOrdered(Gfx* start, Gfx* end);
#define WORLD_SOURCE(source) do { \
    if (World_MissionFlags(gCurrentLevel) & (WORLD_POLICY_ORDERED | WORLD_POLICY_CENSUS)) { \
        gMasterDisp->words.w0 = WORLD_SOURCE_COMMAND; \
        (gMasterDisp++)->words.w1 = (source); \
    } \
} while (0)
typedef struct {
    unsigned prep, pack, draws, indices, materials, passes, missed, objects, interp, worldUs;
    unsigned region, level, corneriaTrial, nativeLeaves, streamedLeaves, compatibilityLeaves, restoredSlots;
    unsigned runs, nativeMeshes, rejectedClip, packUs, tick, candidates;
    unsigned rejectedState, rejectedLight, rejectedSpace, culled, groundFallback, groundNative, groundSoftware;
    unsigned expandedMeshes, coverageMeshes;
    unsigned clipPlanUs, clipFallbackUs, rescued, clippedVertices, allRangeGround;
    unsigned clipW, clipNear, clipFar, clipSide, compatibilityVertices;
    unsigned nativeBySource[WORLD_SOURCE_COUNT];
    const WorldSchedule* schedule;
} WorldStats;
extern WorldStats gWorldStats;
void World_ResetStats(void);
int World_Enabled(void);
int World_RegionEnabled(void);
void World_ResidencyBegin(const Gfx* dl);
void World_Build(Gfx* start, Gfx** end, u32 startTime);
#endif
