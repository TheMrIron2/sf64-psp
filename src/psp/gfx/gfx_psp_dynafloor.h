#ifndef PSP_GFX_DYNAFLOOR_H
#define PSP_GFX_DYNAFLOOR_H

#include "PR/gbi.h"
#include "src/psp/gfx/gfx_psp_titania.h"

enum {
    PSP_DYNAFLOOR_BIND = 0x00544903,
    PSP_HUD_SUBLIST_BEGIN = 0x00544904,
    PSP_HUD_SUBLIST_END = 0x00544905,
    PSP_DYNAFLOOR_GRID = 17,
    PSP_DYNAFLOOR_CELLS = 16,
    PSP_DYNAFLOOR_VERTICES = 289,
    PSP_DYNAFLOOR_GROUPS = 4,
    PSP_DYNAFLOOR_GROUP_CELLS = 4,
    PSP_DYNAFLOOR_INDICES = 1536,
};

typedef struct {
    PspTitaniaVertex vertices[PSP_DYNAFLOOR_VERTICES] __attribute__((aligned(16)));
    Vtx sourceVtx[PSP_DYNAFLOOR_VERTICES] __attribute__((aligned(16)));
    PspTitaniaBounds fullTile;
    PspTitaniaBounds rows[PSP_DYNAFLOOR_CELLS];
    PspTitaniaBounds groups[PSP_DYNAFLOOR_CELLS][PSP_DYNAFLOOR_GROUPS];
    const Gfx* sourceDl;
    const void* texture;
} PspDynaFloorPool;

int PspDynaFloor_Enabled(void);

#endif
