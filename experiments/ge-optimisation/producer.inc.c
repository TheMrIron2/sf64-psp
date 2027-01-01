#include "experiments/ge-optimisation/trial.h"

void PspGfxBackendGu_SealMeshData(const void* data, u32 bytes);

GeTerrainPool gGeTerrainPools[GFX_TASK_POOL_COUNT];
static unsigned sGeTerrainVersions[GE_TERRAIN_ROWS];
static unsigned sGeTerrainSerial;

static void GeTerrain_Dirty(unsigned row) {
    sGeTerrainVersions[row] = ++sGeTerrainSerial;
}

static void GeTerrain_Bounds(GeTerrainBounds* bounds, const Vtx* src, unsigned count) {
    int lo[3], hi[3];

    for (unsigned axis = 0; axis < 3; axis++) lo[axis] = hi[axis] = src->v.ob[axis];
    bounds->hasZeroNormal = 0;
    for (unsigned i = 0; i < count; i++) {
        const Vtx* v = src + i;

        bounds->hasZeroNormal |= !(v->n.n[0] | v->n.n[1] | v->n.n[2]);
        for (unsigned axis = 0; axis < 3; axis++) {
            int value = v->v.ob[axis];

            if (value < lo[axis]) lo[axis] = value;
            if (value > hi[axis]) hi[axis] = value;
        }
    }
    for (unsigned axis = 0; axis < 3; axis++) {
        bounds->center[axis] = (lo[axis] + hi[axis]) * 0.5f;
        bounds->extent[axis] = (hi[axis] - lo[axis]) * 0.5f;
    }
}

static GeTerrainPool* GeTerrain_Publish(unsigned first) {
    // The scheduler protects this task pool through the GE fence
    GeTerrainPool* pool = &gGeTerrainPools[gGfxPool - gGfxPools];
#ifndef WORLD_GE_PREVIEW
    unsigned rebuilt = 0;
    unsigned start = gPaceActive ? sceKernelGetSystemTimeLow() : 0;
#endif

    pool->first = first;
    pool->wide = sGroundWidescreen;
    for (unsigned row = 0; row < GE_TERRAIN_ROWS; row++) {
        GeTerrainRow* dest = &pool->rows[row];
        const Vtx* src = &D_i5_801BE748[row][0][0];

        if (dest->version == sGeTerrainVersions[row]) continue;
        for (unsigned col = 0; col < GE_TERRAIN_COLS; col++) {
            for (unsigned edge = 0; edge < 2; edge++) {
                const Vtx* v = src + col * 2 + edge;

                // Reverse each pair to preserve the terrain diagonal in strips
                dest->vertex[col * 2 + (edge ^ 1)] = (GeTerrainVertex) {
                    v->v.tc[0], v->v.tc[1], 0xffffffff,
                    v->n.n[0], v->n.n[1], v->n.n[2], 0,
                    v->v.ob[0], v->v.ob[1], v->v.ob[2],
                };
            }
        }
        if (gGeTerrainMode != 4) {
            GeTerrain_Bounds(&dest->bounds[0], src, GE_TERRAIN_COLS * 2);
            for (unsigned group = 0; group < GE_TERRAIN_GROUPS; group++) {
                GeTerrain_Bounds(&dest->bounds[group + 1], src + group * GE_TERRAIN_GROUP_CELLS * 2,
                                 (GE_TERRAIN_GROUP_CELLS + 1) * 2);
            }
        }
        GeTerrain_Bounds(&dest->bounds[GE_TERRAIN_BODY], src + 2, (GE_TERRAIN_COLS - 2) * 2);
        for (unsigned group = 0; group < GE_TERRAIN_WING_GROUPS; group++) {
            unsigned first = sGeTerrainWingEdges[group], end = sGeTerrainWingEdges[group + 1];

            GeTerrain_Bounds(&dest->bounds[GE_TERRAIN_WINGS + group], src + first * 2, (end - first + 1) * 2);
        }
        dest->version = sGeTerrainVersions[row];
        PspGfxBackendGu_SealMeshData(dest->vertex, sizeof(dest->vertex));
#ifndef WORLD_GE_PREVIEW
        rebuilt++;
#endif
    }
#ifndef WORLD_GE_PREVIEW
    if (start) PACE_EVENT(PACE_GE_PUBLISH, sceKernelGetSystemTimeLow() - start, rebuilt,
                          rebuilt * sizeof(pool->rows[0].vertex), 0, 0);
#endif
    return pool;
}
