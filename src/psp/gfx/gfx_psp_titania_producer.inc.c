#include "src/psp/gfx/gfx_psp_titania.h"
#ifdef WORLD_GE_WIDE
#include "experiments/frame-pacing/trace.h"
#endif

void PspGfxBackendGu_SealMeshData(const void* data, u32 bytes);

PspTitaniaPool gPspTitaniaPools[GFX_TASK_POOL_COUNT];
static unsigned sTitaniaVersions[PSP_TITANIA_ROWS];
static unsigned sTitaniaSerial;

static void Ground_BoundNativeStrip(PspTitaniaBounds* bounds, const PspTitaniaVertex* vertices, unsigned count) {
    float lo[3] = { vertices->x, vertices->y, vertices->z };
    float hi[3] = { vertices->x, vertices->y, vertices->z };
    unsigned i, axis;

    bounds->zeroNormal = 0;
    for (i = 0; i < count; i++) {
        const PspTitaniaVertex* v = vertices + i;
        float position[3] = {v->x, v->y, v->z};

        bounds->zeroNormal |= !(v->nx | v->ny | v->nz);
        for (axis = 0; axis < 3; axis++) {
            if (position[axis] < lo[axis]) lo[axis] = position[axis];
            if (position[axis] > hi[axis]) hi[axis] = position[axis];
        }
    }
    for (axis = 0; axis < 3; axis++) {
        bounds->center[axis] = (lo[axis] + hi[axis]) * 0.5f;
        bounds->extent[axis] = (hi[axis] - lo[axis]) * 0.5f;
    }
}

static void Ground_PackNativePair(PspTitaniaVertex* out, const Vtx* in) {
    unsigned i;

    // Reverse each pair to preserve the terrain diagonal in strips
    for (i = 0; i < 2; i++) {
        const Vtx* v = in + i;

        out[i ^ 1] = (PspTitaniaVertex) {
            v->v.tc[0], v->v.tc[1], 0xffffffff,
            v->n.n[0], v->n.n[1], v->n.n[2], 0,
            v->v.ob[0], v->v.ob[1], v->v.ob[2],
        };
    }
}

static PspTitaniaPool* Ground_PublishNativeTerrain(unsigned first) {
    // The scheduler protects this task pool through the GE fence
    PspTitaniaPool* pool = &gPspTitaniaPools[gGfxPool - gGfxPools];
    unsigned row;
#ifdef WORLD_GE_WIDE
    unsigned copied = 0;
    unsigned start = gPaceActive ? sceKernelGetSystemTimeLow() : 0;
#endif

    pool->first = first;
    pool->wide = sGroundWidescreen;
    for (row = 0; row < PSP_TITANIA_ROWS; row++) {
        PspTitaniaRow* dest = &pool->rows[row];
        PspTitaniaVertex* core = dest->vertices + 2;
        unsigned col, group;

        if (dest->version == sTitaniaVersions[row]) continue;
        for (col = 0; col < PSP_TITANIA_COLUMNS; col++) {
            Ground_PackNativePair(core + col * 2, D_i5_801BE748[row][col]);
        }
        Ground_BoundNativeStrip(&dest->body, core + 2, PSP_TITANIA_CORE_VERTICES - 4);
        for (group = 0; group < PSP_TITANIA_GROUPS; group++) {
            unsigned startCol = sTitaniaCellEdges[group], endCol = sTitaniaCellEdges[group + 1];

            Ground_BoundNativeStrip(&dest->groups[group], core + startCol * 2, (endCol - startCol + 1) * 2);
        }
        if (pool->wide) {
            Ground_PackNativePair(dest->vertices, sGroundSideEdges[row]);
            Ground_PackNativePair(dest->vertices + PSP_TITANIA_VERTICES - 2, sGroundSideEdges[row] + 2);
            Ground_BoundNativeStrip(&dest->wings[0], dest->vertices, 4);
            Ground_BoundNativeStrip(&dest->wings[1], dest->vertices + PSP_TITANIA_VERTICES - 4, 4);
        }
        dest->version = sTitaniaVersions[row];
        PspGfxBackendGu_SealMeshData(dest->vertices, sizeof(dest->vertices));
#ifdef WORLD_GE_WIDE
        copied++;
#endif
    }
#ifdef WORLD_GE_WIDE
    if (start) PACE_EVENT(PACE_GE_PUBLISH, sceKernelGetSystemTimeLow() - start, copied,
                          copied * sizeof(pool->rows[0].vertices), 0, 0);
#endif
    return pool;
}
