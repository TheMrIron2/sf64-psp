#include "global.h"
#include "assets/ast_map.h"
#include "fox_map_planets.h"

// a sphere whose texture wraps around twice so half a turn always faces the camera
#define COLUMN(x, z, s, y, r, t) VTX((x) * (r), y, (z) * (r), s, t, 255, 255, 255, 255)

#define FRONT(y, r, t) \
    COLUMN(-1.0f, 0.0f, 0, y, r, t), COLUMN(-0.95106f, 0.30902f, 304, y, r, t), \
        COLUMN(-0.80902f, 0.58779f, 608, y, r, t), COLUMN(-0.58779f, 0.80902f, 912, y, r, t), \
        COLUMN(-0.30902f, 0.95106f, 1216, y, r, t), COLUMN(0.0f, 1.0f, 1520, y, r, t), \
        COLUMN(0.30902f, 0.95106f, 1824, y, r, t), COLUMN(0.58779f, 0.80902f, 2128, y, r, t), \
        COLUMN(0.80902f, 0.58779f, 2432, y, r, t), COLUMN(0.95106f, 0.30902f, 2736, y, r, t), \
        COLUMN(1.0f, 0.0f, 3040, y, r, t)

#define BAND(y0, r0, t0, y1, r1, t1) \
    FRONT(y0, r0, t0), FRONT(y1, r1, t1), FRONT(y0, -(r0), t0), FRONT(y1, -(r1), t1)

Vtx gMapPlanetSphereVtx[] = {
    BAND(3000, 0.0f, 0, 2853, 927.0f, 75),
    BAND(2853, 927.0f, 75, 2427, 1763.0f, 293),
    BAND(2427, 1763.0f, 293, 1763, 2427.0f, 633),
    BAND(1763, 2427.0f, 633, 927, 2853.0f, 1061),
    BAND(927, 2853.0f, 1061, 0, 3000.0f, 1536),
    BAND(0, 3000.0f, 1536, -927, 2853.0f, 2011),
    BAND(-927, 2853.0f, 2011, -1763, 2427.0f, 2439),
    BAND(-1763, 2427.0f, 2439, -2427, 1763.0f, 2779),
    BAND(-2427, 1763.0f, 2779, -2853, 927.0f, 2997),
    BAND(-2853, 927.0f, 2997, -3000, 0.0f, 3072),
};

#define QUAD(i) gsSP2Triangles(i, (i) + 11, (i) + 12, 0, i, (i) + 12, (i) + 1, 0)
#define STRIP(first) \
    gsSPVertex(&gMapPlanetSphereVtx[first], 22, 0), QUAD(0), QUAD(1), QUAD(2), QUAD(3), QUAD(4), QUAD(5), QUAD(6), \
        QUAD(7), QUAD(8), QUAD(9)
#define SPHERE \
    STRIP(0), STRIP(22), STRIP(44), STRIP(66), STRIP(88), STRIP(110), STRIP(132), STRIP(154), STRIP(176), STRIP(198), \
        STRIP(220), STRIP(242), STRIP(264), STRIP(286), STRIP(308), STRIP(330), STRIP(352), STRIP(374), STRIP(396), \
        STRIP(418)

// small planets on the map need far fewer triangles
#define ROW(y, r, t) \
    COLUMN(-1.0f, 0.0f, 0, y, r, t), COLUMN(-0.86603f, 0.5f, 507, y, r, t), COLUMN(-0.5f, 0.86603f, 1013, y, r, t), \
        COLUMN(0.0f, 1.0f, 1520, y, r, t), COLUMN(0.5f, 0.86603f, 2027, y, r, t), \
        COLUMN(0.86603f, 0.5f, 2533, y, r, t), COLUMN(1.0f, 0.0f, 3040, y, r, t)

#define SMALL_BAND(y0, r0, t0, y1, r1, t1) ROW(y0, r0, t0), ROW(y1, r1, t1), ROW(y0, -(r0), t0), ROW(y1, -(r1), t1)

Vtx gMapPlanetSmallVtx[] = {
    SMALL_BAND(3000, 0.0f, 0, 2598, 1500.0f, 206),      SMALL_BAND(2598, 1500.0f, 206, 1500, 2598.0f, 768),
    SMALL_BAND(1500, 2598.0f, 768, 0, 3000.0f, 1536),   SMALL_BAND(0, 3000.0f, 1536, -1500, 2598.0f, 2304),
    SMALL_BAND(-1500, 2598.0f, 2304, -2598, 1500.0f, 2866), SMALL_BAND(-2598, 1500.0f, 2866, -3000, 0.0f, 3072),
};

#define SMALL_QUAD(i) gsSP2Triangles(i, (i) + 7, (i) + 8, 0, i, (i) + 8, (i) + 1, 0)
#define SMALL_STRIP(first) \
    gsSPVertex(&gMapPlanetSmallVtx[first], 14, 0), SMALL_QUAD(0), SMALL_QUAD(1), SMALL_QUAD(2), SMALL_QUAD(3), \
        SMALL_QUAD(4), SMALL_QUAD(5)
#define SMALL_SPHERE \
    SMALL_STRIP(0), SMALL_STRIP(14), SMALL_STRIP(28), SMALL_STRIP(42), SMALL_STRIP(56), SMALL_STRIP(70), \
        SMALL_STRIP(84), SMALL_STRIP(98), SMALL_STRIP(112), SMALL_STRIP(126), SMALL_STRIP(140), SMALL_STRIP(154)

#define PLANET_DL(texture, tlut, sphere) \
    { \
        gsDPLoadTLUT_pal256(tlut), \
            gsDPLoadTextureBlock(texture, G_IM_FMT_CI, G_IM_SIZ_8b, 96, 96, 0, G_TX_NOMIRROR | G_TX_CLAMP, \
                                 G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD), \
            gsDPSetTextureLUT(G_TT_RGBA16), sphere, gsDPPipeSync(), gsDPSetTextureLUT(G_TT_NONE), \
            gsSPEndDisplayList(), \
    }

Gfx gMapKatinaSphereDL[] = PLANET_DL(aMapKatinaTex, aMapKatinaTLUT, SPHERE);
Gfx gMapMacbethSphereDL[] = PLANET_DL(aMapMacbethTex, aMapMacbethTLUT, SPHERE);
Gfx gMapZonessSphereDL[] = PLANET_DL(aMapZonessTex, aMapZonessTLUT, SPHERE);
Gfx gMapCorneriaSphereDL[] = PLANET_DL(aMapCorneriaTex, aMapCorneriaTLUT, SPHERE);
Gfx gMapTitaniaSphereDL[] = PLANET_DL(aMapTitaniaTex, aMapTitaniaTLUT, SPHERE);
Gfx gMapAquasSphereDL[] = PLANET_DL(aMapAquasTex, aMapAquasTLUT, SPHERE);
Gfx gMapFortunaSphereDL[] = PLANET_DL(aMapFortunaTex, aMapFortunaTLUT, SPHERE);
Gfx gMapVenomSphereDL[] = PLANET_DL(aMapVenomTex, aMapVenomTLUT, SPHERE);

Gfx gMapKatinaSmallDL[] = PLANET_DL(aMapKatinaTex, aMapKatinaTLUT, SMALL_SPHERE);
Gfx gMapMacbethSmallDL[] = PLANET_DL(aMapMacbethTex, aMapMacbethTLUT, SMALL_SPHERE);
Gfx gMapZonessSmallDL[] = PLANET_DL(aMapZonessTex, aMapZonessTLUT, SMALL_SPHERE);
Gfx gMapCorneriaSmallDL[] = PLANET_DL(aMapCorneriaTex, aMapCorneriaTLUT, SMALL_SPHERE);
Gfx gMapTitaniaSmallDL[] = PLANET_DL(aMapTitaniaTex, aMapTitaniaTLUT, SMALL_SPHERE);
Gfx gMapAquasSmallDL[] = PLANET_DL(aMapAquasTex, aMapAquasTLUT, SMALL_SPHERE);
Gfx gMapFortunaSmallDL[] = PLANET_DL(aMapFortunaTex, aMapFortunaTLUT, SMALL_SPHERE);
Gfx gMapVenomSmallDL[] = PLANET_DL(aMapVenomTex, aMapVenomTLUT, SMALL_SPHERE);

Gfx gMapCloudSphereDL[] = {
    gsDPLoadTextureBlock(aMapVenomCloudTex, G_IM_FMT_IA, G_IM_SIZ_8b, 96, 96, 0, G_TX_NOMIRROR | G_TX_CLAMP,
                         G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD),
    SPHERE,
    gsSPEndDisplayList(),
};

Gfx gMapCloudSmallDL[] = {
    gsDPLoadTextureBlock(aMapVenomCloudTex, G_IM_FMT_IA, G_IM_SIZ_8b, 96, 96, 0, G_TX_NOMIRROR | G_TX_CLAMP,
                         G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD),
    SMALL_SPHERE,
    gsSPEndDisplayList(),
};
