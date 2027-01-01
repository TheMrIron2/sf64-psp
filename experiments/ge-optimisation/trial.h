#ifndef WORLD_GE_TRIAL_H
#define WORLD_GE_TRIAL_H

#include "experiments/frame-pacing/trace.h"

enum {
    GE_TERRAIN_BEGIN = 0x00544742,
    GE_TERRAIN_END = 0x00544745,
    GE_TERRAIN_ROWS = 27,
    GE_TERRAIN_DRAW_ROWS = 26,
    GE_TERRAIN_COLS = 16,
    GE_TERRAIN_CELLS = 15,
    GE_TERRAIN_GROUPS = 3,
    GE_TERRAIN_GROUP_CELLS = 5,
    GE_TERRAIN_WING_GROUPS = 5,
    GE_TERRAIN_BODY = 1 + GE_TERRAIN_GROUPS,
    GE_TERRAIN_WINGS = GE_TERRAIN_BODY + 1,
};

static const u8 sGeTerrainWingEdges[] = {0, 1, 5, 10, 14, 15};

typedef struct {
    float center[3], extent[3];
    unsigned hasZeroNormal;
} GeTerrainBounds;

typedef struct {
    float u, v;
    u32 color;
    s8 nx, ny, nz, pad;
    float x, y, z;
} GeTerrainVertex;

typedef struct {
    GeTerrainVertex vertex[GE_TERRAIN_COLS * 2];
    GeTerrainBounds bounds[GE_TERRAIN_WINGS + GE_TERRAIN_WING_GROUPS];
    unsigned version;
} GeTerrainRow;

typedef struct {
    GeTerrainRow rows[GE_TERRAIN_ROWS];
    unsigned first, wide;
} GeTerrainPool;

extern GeTerrainPool gGeTerrainPools[];
#ifdef WORLD_GE_PREVIEW
int GeTerrain_Enabled(void);
#define gGeTerrainCapture GeTerrain_Enabled()
#define gGeTerrainMode 4
#else
extern int gGeTerrainCapture, gGeTerrainMode;
#endif

#endif
