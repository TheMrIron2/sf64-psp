enum {
    SKINNED_LIT,
    SKINNED_LIT_OPEN,
    SKINNED_UNLIT,
    SKINNED_PASSES,
};

// bones after the first give their expected place in the first and how far they stray
typedef struct {
    s16 home[3];
    s16 slack;
    u8 spins;
} PspSkinnedBone;

typedef struct {
    Gfx* list;
    s16 offset[3];
    u8 bone;
    u8 pass;
    // clamped textures turn as wheels and mirrored ones scroll as treads
    u8 moving;
} PspSkinnedPart;

typedef struct {
    const PspSkinnedBone* bones;
    const PspSkinnedPart* parts;
    u8 boneCount;
    u8 partCount;
    u8 atlas;
    u8* vertices;
    u16* indices;
    u32 vertexCount;
    u32 passEnd[SKINNED_PASSES];
    // moving textures have a set of triangles for each phase
    u32 movingFirst;
    u32 movingCount;
    float min[3], max[3];
} PspSkinnedModel;

typedef struct {
    u16 size;
    u8 ready;
    volatile u8 failed;
    u16* pixels;
    PspGfxTextureHandle texture;
} PspSkinnedAtlas;

extern Gfx aAqSculpinDebris1DL[];
extern Gfx aAqSculpinDebris2DL[];
extern Gfx aAqSculpinDebris3DL[];
extern Gfx aAqSculpinDebris4DL[];
extern Gfx aAqSculpinDebris5DL[];
extern Gfx aAqSculpinDebris6DL[];
extern Gfx aAqSculpinDebris7DL[];
extern Gfx aAqSculpinDebris8DL[];
extern Gfx ast_aquas_seg6_gfx_B400[];
extern Gfx ast_aquas_seg6_gfx_BE40[];
extern Gfx ast_aquas_seg6_gfx_B370[];
extern Gfx ast_aquas_seg6_gfx_BEF0[];
extern Gfx ast_aquas_seg6_gfx_ECB0[];
extern Gfx ast_aquas_seg6_gfx_EC00[];
extern Gfx ast_aquas_seg6_gfx_EB70[];
extern Gfx ast_aquas_seg6_gfx_E2E0[];
extern Gfx ast_macbeth_seg6_gfx_2E710[];
extern Gfx ast_macbeth_seg6_gfx_2E4C0[];
extern Gfx ast_macbeth_seg6_gfx_2EBF0[];
extern Gfx ast_macbeth_seg6_gfx_2E880[];
extern Gfx ast_macbeth_seg6_gfx_27B10[];
extern Gfx ast_macbeth_seg6_gfx_28460[];
extern Gfx ast_macbeth_seg6_gfx_28680[];
extern Gfx ast_macbeth_seg6_gfx_27750[];
extern Gfx ast_macbeth_seg6_gfx_27450[];
extern Gfx D_MA_60239D0[];
extern Gfx D_MA_6025B50[];
extern Gfx D_MA_6025A70[];
extern Gfx D_MA_6006030[];
extern Gfx aMaBoulderCarFullDL[];
extern Gfx aMaBoulderCarEmptyDL[];
extern u8 D_Tex_800DB4B8[];

static const PspSkinnedBone sSculpinBones[] = {
    { { 0, 0, 0 }, 0, 1 },  { { 0, 0, 0 }, 48, 1 },  { { 0, 0, 0 }, 75, 1 }, { { 0, 0, 0 }, 113, 1 },
    { { 0, 0, 0 }, 113, 1 }, { { 0, 0, 0 }, 75, 1 }, { { 0, 0, 0 }, 48, 1 }, { { 0, 0, 0 }, 0, 1 },
};
static const PspSkinnedPart sSculpinParts[] = {
    { aAqSculpinDebris8DL, { 0, 0, 0 }, 0, SKINNED_LIT, 0 },   { aAqSculpinDebris7DL, { 0, 0, 0 }, 1, SKINNED_LIT, 0 },
    { aAqSculpinDebris6DL, { 0, 0, 0 }, 2, SKINNED_LIT, 0 },   { aAqSculpinDebris5DL, { 0, 0, 0 }, 3, SKINNED_LIT, 0 },
    { aAqSculpinDebris1DL, { 0, 0, 0 }, 4, SKINNED_UNLIT, 0 }, { aAqSculpinDebris2DL, { 0, 0, 0 }, 5, SKINNED_UNLIT, 0 },
    { aAqSculpinDebris3DL, { 0, 0, 0 }, 6, SKINNED_UNLIT, 0 }, { aAqSculpinDebris4DL, { 0, 0, 0 }, 7, SKINNED_UNLIT, 0 },
};

// the chassis and its two bogies
static const PspSkinnedBone sTrainBones[] = {
    { { 0, 0, 0 }, 0, 0 }, { { 0, 40, -420 }, 60, 0 }, { { 0, 40, 420 }, 60, 0 },
};
static const PspSkinnedPart sTrainParts[] = {
    { ast_macbeth_seg6_gfx_2E710, { 0, 0, 0 }, 0, SKINNED_LIT, 0 },
    { ast_macbeth_seg6_gfx_2EBF0, { 0, 80, 675 }, 0, SKINNED_LIT, 0 },
    { ast_macbeth_seg6_gfx_2E4C0, { 0, 0, 0 }, 0, SKINNED_LIT, 0 },
    { D_MA_60239D0, { 0, 0, 0 }, 1, SKINNED_LIT, 1 },
    { D_MA_60239D0, { 0, 0, 0 }, 2, SKINNED_LIT, 1 },
    { ast_macbeth_seg6_gfx_2E880, { 95, 90, 680 }, 0, SKINNED_LIT_OPEN, 0 },
    { ast_macbeth_seg6_gfx_27B10, { -95, 90, 680 }, 0, SKINNED_LIT_OPEN, 0 },
};

static const PspSkinnedBone sBoulderCarBones[] = {
    { { 0, 0, 0 }, 0, 0 }, { { 0, 205, 0 }, 0, 0 },
};
static const PspSkinnedPart sBoulderCarFullParts[] = {
    { ast_macbeth_seg6_gfx_28460, { 0, 100, -520 }, 0, SKINNED_LIT, 0 },
    { ast_macbeth_seg6_gfx_28680, { 0, 100, 520 }, 0, SKINNED_LIT, 0 },
    { aMaBoulderCarFullDL, { 0, 0, 0 }, 1, SKINNED_LIT, 0 },
};
static const PspSkinnedPart sBoulderCarEmptyParts[] = {
    { ast_macbeth_seg6_gfx_28460, { 0, 100, -520 }, 0, SKINNED_LIT, 0 },
    { ast_macbeth_seg6_gfx_28680, { 0, 100, 520 }, 0, SKINNED_LIT, 0 },
    { aMaBoulderCarEmptyDL, { 0, 0, 0 }, 1, SKINNED_LIT, 0 },
};

static const PspSkinnedBone sCannonCarBones[] = {
    { { 0, 0, 0 }, 0, 0 }, { { 0, 500, 0 }, 0, 1 }, { { 0, 500, 0 }, 280, 1 },
};
static const PspSkinnedPart sCannonCarParts[] = {
    { D_MA_6006030, { 0, 0, 0 }, 0, SKINNED_LIT, 0 },
    { ast_macbeth_seg6_gfx_27750, { 0, 0, 0 }, 1, SKINNED_LIT, 0 },
    { ast_macbeth_seg6_gfx_27450, { 0, 0, 0 }, 2, SKINNED_LIT, 0 },
    { D_MA_6025B50, { 0, 0, 0 }, 0, SKINNED_LIT_OPEN, 0 },
    { D_MA_6025A70, { 0, 0, 0 }, 0, SKINNED_LIT_OPEN, 0 },
};

// the body with its tail and two fins
static const PspSkinnedBone sFishBones[] = {
    { { 0, 0, 0 }, 0, 0 }, { { 23, 0, 0 }, 1, 1 }, { { 4, -15, 0 }, 1, 1 }, { { 3, 17, 0 }, 1, 1 },
};
// depth hides the inside of the closed body so every part shares the open pass
static const PspSkinnedPart sFishParts[] = {
    { ast_aquas_seg6_gfx_B400, { 0, 0, 0 }, 0, SKINNED_LIT_OPEN, 0 },
    { ast_aquas_seg6_gfx_BE40, { 0, 0, 0 }, 1, SKINNED_LIT_OPEN, 0 },
    { ast_aquas_seg6_gfx_B370, { 0, 0, 0 }, 2, SKINNED_LIT_OPEN, 0 },
    { ast_aquas_seg6_gfx_BEF0, { 0, 0, 0 }, 3, SKINNED_LIT_OPEN, 0 },
};
static const PspSkinnedPart sFishAltParts[] = {
    { ast_aquas_seg6_gfx_ECB0, { 0, 0, 0 }, 0, SKINNED_LIT_OPEN, 0 },
    { ast_aquas_seg6_gfx_EC00, { 0, 0, 0 }, 1, SKINNED_LIT_OPEN, 0 },
    { ast_aquas_seg6_gfx_EB70, { 0, 0, 0 }, 2, SKINNED_LIT_OPEN, 0 },
    { ast_aquas_seg6_gfx_E2E0, { 0, 0, 0 }, 3, SKINNED_LIT_OPEN, 0 },
};

#define SKINNED_MODEL(bones, parts, atlas) { bones, parts, ARRAY_COUNT(bones), ARRAY_COUNT(parts), atlas }

static PspSkinnedModel sSkinnedModels[PSP_SKINNED_MODELS] = {
    [PSP_SKINNED_SCULPIN] = SKINNED_MODEL(sSculpinBones, sSculpinParts, 0),
    [PSP_SKINNED_TRAIN] = SKINNED_MODEL(sTrainBones, sTrainParts, 1),
    [PSP_SKINNED_BOULDER_CAR_FULL] = SKINNED_MODEL(sBoulderCarBones, sBoulderCarFullParts, 1),
    [PSP_SKINNED_BOULDER_CAR_EMPTY] = SKINNED_MODEL(sBoulderCarBones, sBoulderCarEmptyParts, 1),
    [PSP_SKINNED_CANNON_CAR] = SKINNED_MODEL(sCannonCarBones, sCannonCarParts, 1),
    [PSP_SKINNED_FISH] = SKINNED_MODEL(sFishBones, sFishParts, 2),
    [PSP_SKINNED_FISH_ALT] = SKINNED_MODEL(sFishBones, sFishAltParts, 2),
};
static PspSkinnedAtlas sSkinnedAtlases[] = { { .size = 128 }, { .size = 256 }, { .size = 128 } };
