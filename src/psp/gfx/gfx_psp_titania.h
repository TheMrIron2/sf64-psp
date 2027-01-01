#ifndef PSP_GFX_TITANIA_H
#define PSP_GFX_TITANIA_H

#include "PR/ultratypes.h"
#include "sf64thread.h"

enum {
    PSP_TITANIA_BEGIN = 0x00544901,
    PSP_TITANIA_END = 0x00544902,
    PSP_EFFECT_BATCH_BASE = 0x00546000,
    PSP_EFFECT_BATCH_MASK = 0xFFFFF000,
    PSP_TITANIA_DUST = 0x00546000,
    PSP_TITANIA_DUST_MASK = 0xFFFFF800,
    PSP_EFFECT_TRACKS = 0x00546800,
    PSP_EFFECT_FIRESMOKE = 0x00546900,
    PSP_EFFECT_SMOKE14 = 0x00546A00,
    PSP_EFFECT_CLOUDS = 0x00546B00,
    PSP_EFFECT_SMOKE14_BLK = 0x00546C00,
    PSP_EFFECT_SMOKE10 = 0x00546D00,
    PSP_EFFECT_SUB_MASK = 0xFFFFFF00,
    PSP_TITANIA_DUST_FRAMES = 6,
    PSP_TITANIA_ROWS = 27,
    PSP_TITANIA_DRAW_ROWS = 26,
    PSP_TITANIA_COLUMNS = 16,
    PSP_TITANIA_CELLS = 15,
    PSP_TITANIA_GROUPS = 5,
    PSP_TITANIA_CORE_VERTICES = 32,
    PSP_TITANIA_VERTICES = 36,
};

static const u8 sTitaniaCellEdges[] = {0, 1, 5, 10, 14, 15};

typedef struct {
    float center[3], extent[3];
    unsigned zeroNormal;
} PspTitaniaBounds;

typedef struct {
    float u, v;
    u32 color;
    s8 nx, ny, nz, pad;
    float x, y, z;
} PspTitaniaVertex;

typedef struct {
    PspTitaniaBounds fullRow, body, groups[PSP_TITANIA_GROUPS], wings[2];
    float offsetZ;
    unsigned version;
    unsigned wide;
} PspTitaniaRow;

typedef struct {
    PspTitaniaVertex vertices[PSP_TITANIA_ROWS * PSP_TITANIA_VERTICES] __attribute__((aligned(16)));
    PspTitaniaRow rows[PSP_TITANIA_ROWS];
    float baseRowZ;
    unsigned first, wide;
} PspTitaniaPool;

extern PspTitaniaPool gPspTitaniaPools[GFX_TASK_POOL_COUNT];
extern Gfx* sEffectTiDustFrames[PSP_TITANIA_DUST_FRAMES];
int PspTitaniaTerrain_Enabled(void);
void PspGfxGu_InitFireSmokeAtlas(void);
int PspTitaniaDust_Enabled(void);

#endif
