#ifndef SF64_MISSION_CENSUS_H
#define SF64_MISSION_CENSUS_H

enum {
    WC_NATIVE, WC_CULLED, WC_MATERIAL, WC_VIEW, WC_CLIP, WC_LIGHT, WC_SPACE,
    WC_UNBAKED, WC_BOUNDARY, WC_SETUP, WC_FOLDED_SETUP, WC_INVALID, WC_INLINE,
    WC_GROUND_NATIVE, WC_TEXTURE, WC_RESIDENCY, WC_NATIVE_2D,
    WC_VIEW_REGION, WC_VIEW_PROJECTION, WC_VIEW_RSP, WC_VIEW_CANVAS, WC_VIEW_POLICY,
    WC_NATIVE_PARTICLES
};

enum { WC_TRIANGLES = 1, WC_RECTANGLE, WC_FILL, WC_PARTICLE_PACKET };
enum { WC_INTRO, WC_RAILS, WC_ARENA, WC_BOSS, WC_CLEAR };

typedef struct {
    u32 target, source, outcome, geometry, otherH, otherL, material;
} WorldCensusKey;

void World_CensusInit(const char* executable);
int World_CensusBegin(unsigned level, unsigned tick, unsigned phase, unsigned boss);
void World_CensusRecord(const WorldCensusKey* key, unsigned visits, int sampled, unsigned elapsed);

#endif
