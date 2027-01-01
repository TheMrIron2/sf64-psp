#ifndef SCENERY360_NEAR_H
#define SCENERY360_NEAR_H

#ifdef TARGET_PSP
typedef struct {
    f32 x;
    f32 z;
} Scenery360Point;

// positions of the active scenery from the start of this tick
extern Scenery360Point gScenery360Points[200];
extern u8 gScenery360Active[200];
extern s32 gScenery360ActiveCount;

void Scenery360_FindActive(void);

// the slack covers scenery that moves during the tick
static inline s32 Scenery360_FindNear(s32 n, f32 x, f32 z, f32 range) {
    range += 64.0f;
    while ((n < gScenery360ActiveCount) &&
           !((fabsf(gScenery360Points[n].x - x) < range) && (fabsf(gScenery360Points[n].z - z) < range))) {
        n++;
    }
    return n;
}

// callers still check the status and the exact distance
#define FOR_SCENERY360_NEAR(n, scenery, x, z, range)                                                      \
    for (n = Scenery360_FindNear(0, x, z, range);                                                         \
         (n < gScenery360ActiveCount) && (scenery = &gScenery360[gScenery360Active[n]], true);            \
         n = Scenery360_FindNear(n + 1, x, z, range))
#else
#define FOR_SCENERY360_NEAR(n, scenery, x, z, range) \
    for (n = 0, scenery = gScenery360; n < 200; n++, scenery++)
#endif

#endif
