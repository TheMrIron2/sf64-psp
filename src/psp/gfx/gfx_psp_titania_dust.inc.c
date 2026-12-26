#include "gfx_psp_gu_device.h"
#include "gfx_psp_titania.h"

extern u8 aTiEffectTiDustFrame1Tex[], aTiEffectTiDustFrame2Tex[], aTiEffectTiDustFrame3Tex[];
extern u8 aTiEffectTiDustFrame4Tex[], aTiEffectTiDustFrame5Tex[], aTiEffectTiDustFrame6Tex[];
extern u16 aLandmasterTankTracksTex[];
extern Gfx aLandmasterTankTracksDL[];
extern u16 aPlCloudsTex[];
extern Gfx aPlCloudsDL[];
extern u32 aPlFireSmokeFrame1Tex[], aPlFireSmokeFrame2Tex[], aPlFireSmokeFrame3Tex[];
extern u32 aPlFireSmokeFrame4Tex[], aPlFireSmokeFrame5Tex[], aPlFireSmokeFrame6Tex[];
extern u32 aPlFireSmokeFrame7Tex[], aPlFireSmokeFrame8Tex[], aPlFireSmokeFrame9Tex[];
extern u32 aPlFireSmokeFrame10Tex[], aPlFireSmokeFrame11Tex[], aPlFireSmokeFrame12Tex[];
extern u32 aPlFireSmokeFrame13Tex[];
extern u16 aPlFireSmokeFrame14Tex[], aPlFireSmokeFrame15Tex[], aPlFireSmokeFrame16Tex[];
extern u16 aPlFireSmokeFrame17Tex[], aPlFireSmokeFrame18Tex[];
extern Gfx aPlFireSmokeFrame10DL[];
extern Gfx aPlFireSmokeFrame14DL[];
extern Gfx* sPlanetFireSmokeFrameDLs[];
static int psp_gfx_dl_try_rcp_setup(PspGfxDlContext* ctx, const Gfx* child, u32 depth);

enum {
    TITANIA_DUST_SIDE = 32,
    TITANIA_DUST_TILE = TITANIA_DUST_SIDE + 2,
    TITANIA_DUST_WIDTH = 256,
    TITANIA_DUST_HEIGHT = 64,
    EFFECT_BATCH_MAX = 64,
    FIRESMOKE_SIDE = 32,
    FIRESMOKE_TILE = FIRESMOKE_SIDE + 2,
    FIRESMOKE_COLS = 7,
    FIRESMOKE_WIDTH = 256,
    FIRESMOKE_HEIGHT = 128,
    FIRESMOKE_FRAMES = 18,
    FIRESMOKE_PRESETS = 21,
};

static const u8 sEffectFireSmokeFrameMap[FIRESMOKE_PRESETS] = {
    0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17,
};

static const u8 sEffectFireSmokeColors[FIRESMOKE_PRESETS][4] = {
    { 255, 255, 255, 255 }, { 255, 0, 0, 255 },     { 255, 40, 40, 255 },   { 255, 80, 80, 255 },
    { 255, 120, 120, 255 }, { 255, 160, 160, 255 }, { 255, 200, 200, 255 }, { 255, 240, 240, 255 },
    { 255, 255, 255, 255 }, { 255, 255, 255, 255 }, { 255, 255, 255, 255 }, { 255, 255, 255, 255 },
    { 255, 255, 255, 255 }, { 255, 255, 255, 255 }, { 255, 255, 255, 255 }, { 255, 255, 255, 255 },
    { 0, 0, 0, 255 },       { 0, 0, 0, 200 },       { 0, 0, 0, 150 },       { 0, 0, 0, 100 },
    { 0, 0, 0, 50 },
};

static u8 sTitaniaDustAtlas[TITANIA_DUST_WIDTH * TITANIA_DUST_HEIGHT] __attribute__((aligned(16)));
static int sTitaniaDustAtlasReady;
static PspGfxTextureHandle sTitaniaDustHandle;
static u32 sTitaniaDustPrim;
static u32 sTitaniaDustEnv;

static u32 sEffectFireSmokeAtlas[FIRESMOKE_WIDTH * FIRESMOKE_HEIGHT] __attribute__((aligned(64)));
static u16 sEffectFireSmokeAtlas4444[FIRESMOKE_WIDTH * FIRESMOKE_HEIGHT] __attribute__((aligned(64)));
static PspGfxTextureHandle sEffectFireSmokeHandle;
static PspGfxTextureHandle sEffectFireSmokeFastHandle;
static PspGfxTextureHandle sEffectTracksHandle;
static PspGfxTextureHandle sEffectCloudsHandle;

int PspTitaniaDust_Enabled(void) {
    return PspGfxBackend_IsGu();
}

static void psp_titania_dust_init(void) {
    static const u8* const frames[PSP_TITANIA_DUST_FRAMES] = {
        aTiEffectTiDustFrame1Tex, aTiEffectTiDustFrame2Tex, aTiEffectTiDustFrame3Tex,
        aTiEffectTiDustFrame4Tex, aTiEffectTiDustFrame5Tex, aTiEffectTiDustFrame6Tex,
    };
    unsigned frame, y;

    // Pad the frames so bilinear filtering clamps at each original edge
    for (frame = 0; frame < PSP_TITANIA_DUST_FRAMES; frame++) {
        for (y = 0; y < TITANIA_DUST_TILE; y++) {
            unsigned sourceY = y == 0 ? 0 : (y < TITANIA_DUST_TILE - 1 ? y - 1 : TITANIA_DUST_SIDE - 1);
            const u8* source = frames[frame] + sourceY * TITANIA_DUST_SIDE;
            u8* dest = sTitaniaDustAtlas + y * TITANIA_DUST_WIDTH + frame * TITANIA_DUST_TILE;

            dest[0] = source[0];
            __builtin_memcpy(dest + 1, source, TITANIA_DUST_SIDE);
            dest[TITANIA_DUST_TILE - 1] = source[TITANIA_DUST_SIDE - 1];
        }
    }
    sTitaniaDustAtlasReady = 1;
}

void PspGfxGu_InitFireSmokeAtlas(void) {
    static const u32* const rgbaFrames[13] = {
        aPlFireSmokeFrame1Tex,  aPlFireSmokeFrame2Tex,  aPlFireSmokeFrame3Tex,  aPlFireSmokeFrame4Tex,
        aPlFireSmokeFrame5Tex,  aPlFireSmokeFrame6Tex,  aPlFireSmokeFrame7Tex,  aPlFireSmokeFrame8Tex,
        aPlFireSmokeFrame9Tex,  aPlFireSmokeFrame10Tex, aPlFireSmokeFrame11Tex, aPlFireSmokeFrame12Tex,
        aPlFireSmokeFrame13Tex,
    };
    static const u16* const iaFrames[5] = {
        aPlFireSmokeFrame14Tex, aPlFireSmokeFrame15Tex, aPlFireSmokeFrame16Tex,
        aPlFireSmokeFrame17Tex, aPlFireSmokeFrame18Tex,
    };
    unsigned frame, y, x;

    // Build the padded atlas directly in 4 by 8 texel GU blocks
    for (frame = 0; frame < FIRESMOKE_FRAMES; frame++) {
        unsigned left = (frame % FIRESMOKE_COLS) * FIRESMOKE_TILE;
        unsigned top = (frame / FIRESMOKE_COLS) * FIRESMOKE_TILE;

        for (y = 0; y < FIRESMOKE_TILE; y++) {
            unsigned sy = y == 0 ? 0 : (y < FIRESMOKE_TILE - 1 ? y - 1 : FIRESMOKE_SIDE - 1);
            unsigned row = ((top + y) & ~7U) * FIRESMOKE_WIDTH + ((top + y) & 7U) * 4;
            unsigned row16 = ((top + y) & ~7U) * FIRESMOKE_WIDTH + ((top + y) & 7U) * 8;

            for (x = 0; x < FIRESMOKE_TILE; x++) {
                unsigned sx = x == 0 ? 0 : (x < FIRESMOKE_TILE - 1 ? x - 1 : FIRESMOKE_SIDE - 1);
                unsigned src = sy * FIRESMOKE_SIDE + sx;
                unsigned dst = row + ((left + x) & ~3U) * 8 + ((left + x) & 3U);
                unsigned dst16 = row16 + ((left + x) & ~7U) * 8 + ((left + x) & 7U);
                u32 rgba;
                u32 r, g, b, a;

                if (frame < 13) {
                    rgba = rgbaFrames[frame][src];
                } else {
                    u16 ia = iaFrames[frame - 13][src];
                    rgba = (ia >> 8) * 0x01010100U | (ia & 255U);
                }
                a = rgba & 255U;
                r = (psp_gfx_color_transfer_u8((u8) (rgba >> 24)) * a + 127U) / 255U;
                g = (psp_gfx_color_transfer_u8((u8) (rgba >> 16)) * a + 127U) / 255U;
                b = (psp_gfx_color_transfer_u8((u8) (rgba >> 8)) * a + 127U) / 255U;
                sEffectFireSmokeAtlas[dst] = r | (g << 8) | (b << 16) | (a << 24);
                sEffectFireSmokeAtlas4444[dst16] = (u16) (((r * 15U + 127U) / 255U) |
                                                          (((g * 15U + 127U) / 255U) << 4) |
                                                          (((b * 15U + 127U) / 255U) << 8) |
                                                          (((a * 15U + 127U) / 255U) << 12));
            }
        }
    }
    PspGfxBackendGu_SealMeshData(sEffectFireSmokeAtlas, sizeof(sEffectFireSmokeAtlas));
    PspGfxBackendGu_SealMeshData(sEffectFireSmokeAtlas4444, sizeof(sEffectFireSmokeAtlas4444));
    sEffectFireSmokeHandle = PspGfxGuTexture_Resident(sEffectFireSmokeAtlas, FIRESMOKE_WIDTH,
                                                     FIRESMOKE_HEIGHT, GU_PSM_8888);
}

static void psp_titania_dust_fallback(PspGfxDlContext* ctx, const Gfx* record, u32 depth) {
    const unsigned frame = (record->words.w0 >> 8) & 7;
    Gfx commands[7], *out = commands;

    if (frame >= PSP_TITANIA_DUST_FRAMES) return;
    gSPDisplayList(out++, gRcpSetupDLs[SETUPDL_68]);
    gDPSetPrimColor(out++, 0, 0, 31, 10, 0, record->words.w0 & 255);
    gDPSetEnvColor(out++, 141, 73, 5, 0);
    PSP_RENDERER_DL_MTXF(out++, (const Mtx*)record->words.w1, G_MTX_LOAD | G_MTX_MODELVIEW);
    gSPDisplayList(out++, sEffectTiDustFrames[frame]);
    gSPDisplayList(out++, gRcpSetupDLs[SETUPDL_64]);
    gSPEndDisplayList(out++);
    psp_gfx_dl_run_internal(ctx, commands, depth + 1);
}

static void psp_effect_tracks_fallback(PspGfxDlContext* ctx, const Gfx* record, u32 depth) {
    Gfx commands[5], *out = commands;

    PSP_RENDERER_DL_MTXF(out++, (const Mtx*)record->words.w1, G_MTX_LOAD | G_MTX_MODELVIEW);
    gSPSetGeometryMode(out++, G_CULL_BACK);
    gDPSetPrimColor(out++, 0, 0, 255, 255, 255, record->words.w0 & 255);
    gSPDisplayList(out++, aLandmasterTankTracksDL);
    gSPEndDisplayList(out++);
    psp_gfx_dl_run_internal(ctx, commands, depth + 1);
}

static void psp_effect_firesmoke_fallback(PspGfxDlContext* ctx, const Gfx* record, u32 depth) {
    Gfx commands[4], *out = commands;
    u32 op = record->words.w0 & PSP_EFFECT_SUB_MASK;

    if (op == PSP_EFFECT_SMOKE14) {
        gDPSetPrimColor(out++, 0, 0, 255, 255, 255, record->words.w0 & 255);
        PSP_RENDERER_DL_MTXF(out++, (const Mtx*)record->words.w1, G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList(out++, aPlFireSmokeFrame14DL);
    } else if (op == PSP_EFFECT_SMOKE14_BLK) {
        gDPSetPrimColor(out++, 0, 0, 0, 0, 0, record->words.w0 & 255);
        PSP_RENDERER_DL_MTXF(out++, (const Mtx*)record->words.w1, G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList(out++, aPlFireSmokeFrame14DL);
    } else if (op == PSP_EFFECT_SMOKE10) {
        gDPSetPrimColor(out++, 0, 0, 255, 255, 255, record->words.w0 & 255);
        PSP_RENDERER_DL_MTXF(out++, (const Mtx*)record->words.w1, G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList(out++, aPlFireSmokeFrame10DL);
    } else {
        unsigned preset = record->words.w0 & 255;

        if (preset >= FIRESMOKE_PRESETS) return;
        gDPSetPrimColor(out++, 0, 0, sEffectFireSmokeColors[preset][0], sEffectFireSmokeColors[preset][1],
                        sEffectFireSmokeColors[preset][2], sEffectFireSmokeColors[preset][3]);
        PSP_RENDERER_DL_MTXF(out++, (const Mtx*)record->words.w1, G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList(out++, sPlanetFireSmokeFrameDLs[preset]);
    }
    gSPEndDisplayList(out++);
    psp_gfx_dl_run_internal(ctx, commands, depth + 1);
}

static void psp_effect_clouds_fallback(PspGfxDlContext* ctx, const Gfx* record, u32 depth) {
    Gfx commands[4], *out = commands;

    gDPSetPrimColor(out++, 0, 0, 255, 255, 255, record->words.w0 & 255);
    PSP_RENDERER_DL_MTXF(out++, (const Mtx*)record->words.w1, G_MTX_LOAD | G_MTX_MODELVIEW);
    gSPDisplayList(out++, aPlCloudsDL);
    gSPEndDisplayList(out++);
    psp_gfx_dl_run_internal(ctx, commands, depth + 1);
}

static void psp_titania_dust_quad(PspGfxVertex* vertices, const Matrix* matrix, unsigned frame, unsigned alpha) {
    static const u8 corners[6] = { 1, 2, 3, 1, 3, 0 };
    PspGfxVertex quad[4];
    float u = (float)(frame * TITANIA_DUST_TILE + 1);
    const float end = 32.0f * (65535.0f / 65536.0f);
    unsigned i;

    for (i = 0; i < 4; i++) {
        float x = i >= 2 ? 20.0f : -20.0f;
        float y = i == 0 || i == 3 ? 20.0f : -20.0f;

        quad[i].u = (u + (i >= 2 ? end : 0.0f)) / TITANIA_DUST_WIDTH;
        quad[i].v = (1.0f + (y < 0.0f ? end : 0.0f)) / TITANIA_DUST_HEIGHT;
        quad[i].color = 0x00FFFFFFu | (alpha << 24);
        quad[i].x = x * matrix->m[0][0] + y * matrix->m[1][0] + matrix->m[3][0];
        quad[i].y = x * matrix->m[0][1] + y * matrix->m[1][1] + matrix->m[3][1];
        quad[i].z = x * matrix->m[0][2] + y * matrix->m[1][2] + matrix->m[3][2]
                    + PSP_GFX_DL_DEPTH_BIAS_VIEW;
    }
    for (i = 0; i < 6; i++) vertices[i] = quad[corners[i]];
}

static void psp_effect_tracks_tri(PspGfxVertex* vertices, const Matrix* matrix, unsigned alpha) {
    static const float pos[3][2] = { { 60.0f, -40.0f }, { 0.0f, 60.0f }, { -60.0f, -40.0f } };
    static const float uv[3][2] = {
        { 1024.0f * (65535.0f / 65536.0f) / 512.0f, 768.0f * (65535.0f / 65536.0f) / 512.0f },
        { 256.0f * (65535.0f / 65536.0f) / 512.0f, -512.0f * (65535.0f / 65536.0f) / 512.0f },
        { -512.0f * (65535.0f / 65536.0f) / 512.0f, 768.0f * (65535.0f / 65536.0f) / 512.0f },
    };
    u32 color = psp_gfx_dl_pack_rgba_u8(255U, 255U, 255U, alpha, 1);
    unsigned i;

    for (i = 0; i < 3; i++) {
        float x = pos[i][0];
        float y = pos[i][1];

        vertices[i].u = uv[i][0];
        vertices[i].v = uv[i][1];
        vertices[i].color = color;
        vertices[i].x = x * matrix->m[0][0] + y * matrix->m[1][0] + matrix->m[3][0];
        vertices[i].y = x * matrix->m[0][1] + y * matrix->m[1][1] + matrix->m[3][1];
        vertices[i].z = x * matrix->m[0][2] + y * matrix->m[1][2] + matrix->m[3][2]
                        + PSP_GFX_DL_DEPTH_BIAS_VIEW;
    }
}

static void psp_effect_firesmoke_quad(PspGfxVertex* out, const Matrix* matrix, unsigned frame, u32 color) {
    const float end = 32.0f * (65535.0f / 65536.0f);
    const float u0 = (float)((frame % FIRESMOKE_COLS) * FIRESMOKE_TILE + 1) / FIRESMOKE_WIDTH;
    const float v0 = (float)((frame / FIRESMOKE_COLS) * FIRESMOKE_TILE + 1) / FIRESMOKE_HEIGHT;
    const float u1 = u0 + end / FIRESMOKE_WIDTH, v1 = v0 + end / FIRESMOKE_HEIGHT;
    // the corners are the centre plus or minus two edges
    const float ax = 20.0f * matrix->m[0][0], ay = 20.0f * matrix->m[0][1], az = 20.0f * matrix->m[0][2];
    const float bx = 20.0f * matrix->m[1][0], by = 20.0f * matrix->m[1][1], bz = 20.0f * matrix->m[1][2];
    const float cx = matrix->m[3][0], cy = matrix->m[3][1];
    const float cz = matrix->m[3][2] + PSP_GFX_DL_DEPTH_BIAS_VIEW;
    const float lx = cx - ax, ly = cy - ay, lz = cz - az;
    const float rx = cx + ax, ry = cy + ay, rz = cz + az;

    out[0] = (PspGfxVertex) { .u = u0, .v = v1, .color = color, .x = lx - bx, .y = ly - by, .z = lz - bz };
    out[1] = (PspGfxVertex) { .u = u1, .v = v1, .color = color, .x = rx - bx, .y = ry - by, .z = rz - bz };
    out[2] = (PspGfxVertex) { .u = u1, .v = v0, .color = color, .x = rx + bx, .y = ry + by, .z = rz + bz };
    out[3] = (PspGfxVertex) { .u = u0, .v = v1, .color = color, .x = lx - bx, .y = ly - by, .z = lz - bz };
    out[4] = (PspGfxVertex) { .u = u1, .v = v0, .color = color, .x = rx + bx, .y = ry + by, .z = rz + bz };
    out[5] = (PspGfxVertex) { .u = u0, .v = v0, .color = color, .x = lx + bx, .y = ly + by, .z = lz + bz };
}

static void psp_effect_clouds_quad(PspGfxVertex* vertices, const Matrix* matrix, unsigned alpha) {
    static const u8 corners[6] = { 1, 2, 3, 1, 3, 0 };
    static const float pos[4][2] = { { -40.0f, -20.0f }, { -40.0f, 20.0f }, { 40.0f, 20.0f }, { 40.0f, -20.0f } };
    const float end = 65535.0f / 65536.0f;
    u32 color = 0x00FFFFFFu | (alpha << 24);
    PspGfxVertex quad[4];
    unsigned i;

    for (i = 0; i < 4; i++) {
        float x = pos[i][0];
        float z = pos[i][1];

        quad[i].u = (x > 0.0f) ? end : 0.0f;
        quad[i].v = (z > 0.0f) ? end : 0.0f;
        quad[i].color = color;
        quad[i].x = x * matrix->m[0][0] + z * matrix->m[2][0] + matrix->m[3][0];
        quad[i].y = x * matrix->m[0][1] + z * matrix->m[2][1] + matrix->m[3][1];
        quad[i].z = x * matrix->m[0][2] + z * matrix->m[2][2] + matrix->m[3][2]
                    + PSP_GFX_DL_DEPTH_BIAS_VIEW;
    }
    for (i = 0; i < 6; i++) vertices[i] = quad[corners[i]];
}

static int psp_effect_batch_eligible(PspGfxDlContext* ctx, u32 depth) {
#if PSP_RENDERER_DIAGNOSTICS
    if (ctx->traceActive) return 0;
#endif
    return PspGfxBackend_IsGu() && ctx->hasProjection && !ctx->terrainDepthBias &&
           !psp_gfx_dl_has_subviewport(ctx) && ctx->hudCanvasScaleX == 1.0f &&
           depth + 1 < PSP_GFX_DL_MAX_DEPTH;
}

static float psp_effect_guard_side(PspGfxViewportPolicy viewport) {
    float side[2];

    if (PspGfxBackendGu_MeshSideClipSupported(viewport) &&
        PspGfxBackendGu_TerrainGuardLimits(viewport, side)) {
        return side[0] < side[1] ? side[0] : side[1];
    }
    return 1.0f;
}

static const Gfx* __attribute__((noinline)) psp_titania_dust(PspGfxDlContext* ctx, const Gfx* first, u32 depth) {
    static const float bounds[2][3] = { {-20.0f, -20.0f, 0.0f}, {20.0f, 20.0f, 0.0f} };
    const u32 loadMatrix = ((u32)PSP_GFX_OP_PORT_MTXF << 24) | (G_MTX_LOAD << 16) | sizeof(Mtx);
    PspGfxTextureRequest request = {0};
    PspGfxTextureResult texture;
    PspGfxVertexReservation reservation;
    PspGfxDrawState state = {0};
    const Gfx* next = first;
    const Gfx* records[EFFECT_BATCH_MAX];
    unsigned count = 0, accepted = 0;
    float guardSide;

    if (!psp_effect_batch_eligible(ctx, depth)) goto fallback;
    while (count < EFFECT_BATCH_MAX &&
           (next->words.w0 & PSP_TITANIA_DUST_MASK) == PSP_TITANIA_DUST) {
        unsigned frame = (next->words.w0 >> 8) & 7;

        if (frame >= PSP_TITANIA_DUST_FRAMES || !PspAquasParticles_ValidMatrix(next->words.w1)) break;
        records[count++] = next++;
        if (next->words.w0 == loadMatrix &&
            (next[1].words.w0 & PSP_TITANIA_DUST_MASK) == PSP_TITANIA_DUST) next++;
    }
    if (count < 1) goto fallback;

    state.projectionMatrix = &ctx->projection[0][0];
    state.projectionSerial = ctx->projectionSerial;
    state.viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, state.projectionMatrix);
    if (!PspGfxGuDevice_CanAppendOverlay(count * 6 * sizeof(PspGfxVertex) + 4096)) goto fallback;
    guardSide = psp_effect_guard_side(state.viewport);

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    psp_gfx_dl_prepare_batch_matrices(ctx);
    while (accepted < count) {
        const Gfx* record = records[accepted];
        Matrix interpolated __attribute__((aligned(16)));
        const Mtx* source = (const Mtx*)record->words.w1;
        const Matrix* matrix = (const Matrix*)source;

        if (PspFrameInterpolation_ResolveMatrix(source, G_MTX_LOAD | G_MTX_MODELVIEW, &interpolated)) {
            matrix = &interpolated;
        }
        if (!n64psp_aabb_inside_clip_affine_sides(bounds, (const n64psp_mat4f*)matrix, &ctx->alignedMatrices.projection,
                                                  0.0f, 0.001f, 0.0005f, guardSide)) break;
        if (accepted == 0) {
            u32 prim = psp_gfx_dl_pack_rgba_u8(
                psp_gfx_color_transfer_u8(31), psp_gfx_color_transfer_u8(10), psp_gfx_color_transfer_u8(0), 0, 0);
            u32 env = psp_gfx_dl_pack_rgba_u8(
                psp_gfx_color_transfer_u8(141), psp_gfx_color_transfer_u8(73), psp_gfx_color_transfer_u8(5), 0, 0);

            if (!PspGfxGuTexture_IsHandleValid(sTitaniaDustHandle) ||
                prim != sTitaniaDustPrim || env != sTitaniaDustEnv) {
                if (!sTitaniaDustAtlasReady) psp_titania_dust_init();
                request.format = PSP_GFX_TEXTURE_IA8;
                request.pixels = sTitaniaDustAtlas;
                request.width = TITANIA_DUST_WIDTH;
                request.height = TITANIA_DUST_HEIGHT;
                request.envBlend = 1;
                request.primitiveColor = prim;
                request.environmentColor = env;
                if (!PspGfxBackendGu_FindTexture(&request, &texture) &&
                    !PspGfxBackendGu_CreateTexture(&request, &texture)) goto fallback;
                sTitaniaDustHandle = texture.handle;
                sTitaniaDustPrim = prim;
                sTitaniaDustEnv = env;
            }
            if (!PspGfxBackendGu_ReserveVertices(count * 6, &reservation)) goto fallback;
        }
        psp_titania_dust_quad(reservation.vertices + accepted * 6, matrix,
                              (record->words.w0 >> 8) & 7, record->words.w0 & 255);
        accepted++;
    }
    if (accepted) {
        const Gfx* last = records[accepted - 1];

        state.texture = sTitaniaDustHandle;
        state.textureEnv = PSP_GFX_TEX_MODULATE;
        state.wrapS = state.wrapT = PSP_GFX_WRAP_CLAMP;
        state.alphaTest = state.blend = state.depthTest = 1;
        PspGfxBackendGu_DrawReservedTriangles(&reservation, accepted * 6, &state);
        ctx->primitiveR = psp_gfx_color_transfer_u8(31);
        ctx->primitiveG = psp_gfx_color_transfer_u8(10);
        ctx->primitiveB = psp_gfx_color_transfer_u8(0);
        ctx->primitiveA = last->words.w0 & 255;
        ctx->environmentR = psp_gfx_color_transfer_u8(141);
        ctx->environmentG = psp_gfx_color_transfer_u8(73);
        ctx->environmentB = psp_gfx_color_transfer_u8(5);
        ctx->environmentA = 0;
        if (!psp_gfx_dl_try_rcp_setup(ctx, gRcpSetupDLs[SETUPDL_64], depth + 1)) {
            psp_gfx_dl_run_internal(ctx, gRcpSetupDLs[SETUPDL_64], depth + 1);
        }
        psp_gfx_dl_mark_effective_material_dirty(ctx);
        ctx->stats.commandCount += last - first + 1;
        return last + 1;
    }

fallback:
    psp_titania_dust_fallback(ctx, first, depth);
    return first + 1;
}

static const Gfx* __attribute__((noinline)) psp_effect_tracks(PspGfxDlContext* ctx, const Gfx* first, u32 depth) {
    static const float bounds[2][3] = { {-60.0f, -40.0f, 0.0f}, {60.0f, 60.0f, 0.0f} };
    PspGfxTextureRequest request = {0};
    PspGfxTextureResult texture;
    PspGfxVertexReservation reservation;
    PspGfxDrawState state = {0};
    const Gfx* next = first;
    const Gfx* records[EFFECT_BATCH_MAX];
    unsigned count = 0, accepted = 0;
    float guardSide;

    if (!psp_effect_batch_eligible(ctx, depth) ||
        ctx->otherModeL != (G_RM_ZB_CLD_SURF | G_RM_ZB_CLD_SURF2) ||
        ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA) goto fallback;
    while (count < EFFECT_BATCH_MAX &&
           (next->words.w0 & PSP_EFFECT_SUB_MASK) == PSP_EFFECT_TRACKS) {
        if (!PspAquasParticles_ValidMatrix(next->words.w1)) break;
        records[count++] = next++;
    }
    if (count < 1) goto fallback;

    state.projectionMatrix = &ctx->projection[0][0];
    state.projectionSerial = ctx->projectionSerial;
    state.viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, state.projectionMatrix);
    if (!PspGfxGuDevice_CanAppendOverlay(count * 3 * sizeof(PspGfxVertex) + 4096)) goto fallback;
    guardSide = psp_effect_guard_side(state.viewport);

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    psp_gfx_dl_prepare_batch_matrices(ctx);
    while (accepted < count) {
        const Gfx* record = records[accepted];
        Matrix interpolated __attribute__((aligned(16)));
        const Mtx* source = (const Mtx*)record->words.w1;
        const Matrix* matrix = (const Matrix*)source;

        if (PspFrameInterpolation_ResolveMatrix(source, G_MTX_LOAD | G_MTX_MODELVIEW, &interpolated)) {
            matrix = &interpolated;
        }
        if (!n64psp_aabb_inside_clip_affine_sides(bounds, (const n64psp_mat4f*)matrix, &ctx->alignedMatrices.projection,
                                                  0.0f, 0.001f, 0.0005f, guardSide)) break;
        if (accepted == 0) {
            if (!PspGfxGuTexture_IsHandleValid(sEffectTracksHandle)) {
                request.format = PSP_GFX_TEXTURE_RGBA16;
                request.pixels = aLandmasterTankTracksTex;
                request.width = 16;
                request.height = 16;
                request.premultiply = 1;
                if (!PspGfxBackendGu_FindTexture(&request, &texture) &&
                    !PspGfxBackendGu_CreateTexture(&request, &texture)) goto fallback;
                sEffectTracksHandle = texture.handle;
            }
            if (!PspGfxBackendGu_ReserveVertices(count * 3, &reservation)) goto fallback;
        }
        psp_effect_tracks_tri(reservation.vertices + accepted * 3, matrix, record->words.w0 & 255);
        accepted++;
    }
    if (accepted) {
        const Gfx* last = records[accepted - 1];

        state.texture = sEffectTracksHandle;
        state.textureEnv = PSP_GFX_TEX_MODULATE;
        state.wrapS = state.wrapT = PSP_GFX_WRAP_CLAMP;
        state.blend = state.premultiplied = state.depthTest = 1;
        PspGfxBackendGu_DrawReservedTriangles(&reservation, accepted * 3, &state);
        ctx->geometryMode |= G_CULL_BACK;
        ctx->primitiveR = ctx->primitiveG = ctx->primitiveB = 255;
        ctx->primitiveA = last->words.w0 & 255;
        psp_gfx_dl_mark_effective_material_dirty(ctx);
        ctx->stats.commandCount += accepted;
        return last + 1;
    }

fallback:
    psp_effect_tracks_fallback(ctx, first, depth);
    return first + 1;
}

static const Gfx* __attribute__((noinline)) psp_effect_firesmoke(PspGfxDlContext* ctx, const Gfx* first, u32 depth) {
    static const float center[3] = { 0.0f, 0.0f, 0.0f }, extent[3] = { 20.0f, 20.0f, 0.0f };
    PspGfxVertexReservation reservation;
    PspGfxDrawState state = {0};
    const Gfx* next = first;
    const Gfx* records[EFFECT_BATCH_MAX];
    unsigned count = 0, accepted = 0, drawn = 0;
    float guardSide;

    if (!psp_effect_batch_eligible(ctx, depth) ||
        ctx->otherModeL != (G_RM_ZB_CLD_SURF | G_RM_ZB_CLD_SURF2) ||
        ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA) goto fallback;
    while (count < EFFECT_BATCH_MAX) {
        u32 op = next->words.w0 & PSP_EFFECT_SUB_MASK;

        if (op == PSP_EFFECT_FIRESMOKE) {
            if ((next->words.w0 & 255) >= FIRESMOKE_PRESETS) break;
        } else if (op != PSP_EFFECT_SMOKE14 && op != PSP_EFFECT_SMOKE14_BLK && op != PSP_EFFECT_SMOKE10) {
            break;
        }
        if (!PspAquasParticles_ValidMatrix(next->words.w1)) break;
        records[count++] = next++;
    }
    if (count < 1) goto fallback;

    state.projectionMatrix = &ctx->projection[0][0];
    state.projectionSerial = ctx->projectionSerial;
    state.viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, state.projectionMatrix);
    if (!PspGfxGuDevice_CanAppendOverlay(count * 6 * sizeof(PspGfxVertex) + 4096)) goto fallback;
    guardSide = psp_effect_guard_side(state.viewport);

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    psp_gfx_dl_prepare_batch_matrices(ctx);
    while (accepted < count) {
        const Gfx* record = records[accepted];
        Matrix interpolated __attribute__((aligned(16)));
        const Mtx* source = (const Mtx*)record->words.w1;
        const Matrix* matrix = (const Matrix*)source;
        u32 op = record->words.w0 & PSP_EFFECT_SUB_MASK;
        unsigned frame;
        u32 color;
        int visible;

        if (PspFrameInterpolation_ResolveMatrix(source, G_MTX_LOAD | G_MTX_MODELVIEW, &interpolated)) {
            matrix = &interpolated;
        }
        visible = psp_gfx_dl_retained_classify_bounds(center, extent, (const n64psp_mat4f*)matrix,
                                                      &ctx->alignedMatrices.projection, guardSide);
        if (visible == RETAINED_FALLBACK) break;
        if (visible == RETAINED_CULL) {
            accepted++;
            continue;
        }
        if (drawn == 0) {
            if (!PspGfxBackendGu_ReserveVertices(count * 6, &reservation)) goto fallback;
        }
        if (op == PSP_EFFECT_SMOKE14) {
            frame = 13;
            color = psp_gfx_dl_pack_rgba_u8(255U, 255U, 255U, record->words.w0 & 255, 1);
        } else if (op == PSP_EFFECT_SMOKE14_BLK) {
            frame = 13;
            color = psp_gfx_dl_pack_rgba_u8(0U, 0U, 0U, record->words.w0 & 255, 1);
        } else if (op == PSP_EFFECT_SMOKE10) {
            frame = 9;
            color = psp_gfx_dl_pack_rgba_u8(255U, 255U, 255U, record->words.w0 & 255, 1);
        } else {
            unsigned preset = record->words.w0 & 255;

            frame = sEffectFireSmokeFrameMap[preset];
            color = psp_gfx_dl_pack_rgba_u8(
                psp_gfx_color_transfer_u8(sEffectFireSmokeColors[preset][0]),
                psp_gfx_color_transfer_u8(sEffectFireSmokeColors[preset][1]),
                psp_gfx_color_transfer_u8(sEffectFireSmokeColors[preset][2]),
                sEffectFireSmokeColors[preset][3], 1);
        }
        psp_effect_firesmoke_quad(reservation.vertices + drawn * 6, matrix, frame, color);
        drawn++;
        accepted++;
    }
    if (accepted) {
        const Gfx* last = records[accepted - 1];
        u32 lastOp = last->words.w0 & PSP_EFFECT_SUB_MASK;

        if (PspSettings_UseFastGraphics()) {
            sEffectFireSmokeFastHandle = PspGfxGuTexture_PlacePsm(
                sEffectFireSmokeFastHandle, sEffectFireSmokeAtlas4444,
                FIRESMOKE_WIDTH, FIRESMOKE_HEIGHT, GU_PSM_4444);
            state.texture = sEffectFireSmokeFastHandle;
        } else {
            state.texture = sEffectFireSmokeHandle;
        }
        state.textureEnv = PSP_GFX_TEX_MODULATE;
        state.wrapS = state.wrapT = PSP_GFX_WRAP_CLAMP;
        state.blend = state.premultiplied = state.depthTest = 1;
        if (drawn) PspGfxBackendGu_DrawReservedTriangles(&reservation, drawn * 6, &state);
        if (lastOp == PSP_EFFECT_SMOKE14 || lastOp == PSP_EFFECT_SMOKE10) {
            ctx->primitiveR = ctx->primitiveG = ctx->primitiveB = 255;
            ctx->primitiveA = last->words.w0 & 255;
        } else if (lastOp == PSP_EFFECT_SMOKE14_BLK) {
            ctx->primitiveR = ctx->primitiveG = ctx->primitiveB = 0;
            ctx->primitiveA = last->words.w0 & 255;
        } else {
            unsigned preset = last->words.w0 & 255;

            ctx->primitiveR = psp_gfx_color_transfer_u8(sEffectFireSmokeColors[preset][0]);
            ctx->primitiveG = psp_gfx_color_transfer_u8(sEffectFireSmokeColors[preset][1]);
            ctx->primitiveB = psp_gfx_color_transfer_u8(sEffectFireSmokeColors[preset][2]);
            ctx->primitiveA = sEffectFireSmokeColors[preset][3];
        }
        psp_gfx_dl_mark_effective_material_dirty(ctx);
        ctx->stats.commandCount += accepted;
        return last + 1;
    }

fallback:
    psp_effect_firesmoke_fallback(ctx, first, depth);
    return first + 1;
}

static const Gfx* __attribute__((noinline)) psp_effect_clouds(PspGfxDlContext* ctx, const Gfx* first, u32 depth) {
    static const float bounds[2][3] = { {-40.0f, 0.0f, -20.0f}, {40.0f, 0.0f, 20.0f} };
    PspGfxTextureRequest request = {0};
    PspGfxTextureResult texture;
    PspGfxVertexReservation reservation;
    PspGfxDrawState state = {0};
    const Gfx* next = first;
    const Gfx* records[EFFECT_BATCH_MAX];
    unsigned count = 0, accepted = 0;
    float guardSide;

    if (!psp_effect_batch_eligible(ctx, depth) ||
        ctx->otherModeL != (G_RM_ZB_CLD_SURF | G_RM_ZB_CLD_SURF2) ||
        ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA) goto fallback;
    while (count < EFFECT_BATCH_MAX &&
           (next->words.w0 & PSP_EFFECT_SUB_MASK) == PSP_EFFECT_CLOUDS) {
        if (!PspAquasParticles_ValidMatrix(next->words.w1)) break;
        records[count++] = next++;
    }
    if (count < 1) goto fallback;

    state.projectionMatrix = &ctx->projection[0][0];
    state.projectionSerial = ctx->projectionSerial;
    state.viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, state.projectionMatrix);
    if (!PspGfxGuDevice_CanAppendOverlay(count * 6 * sizeof(PspGfxVertex) + 4096)) goto fallback;
    guardSide = psp_effect_guard_side(state.viewport);

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    psp_gfx_dl_prepare_batch_matrices(ctx);
    while (accepted < count) {
        const Gfx* record = records[accepted];
        Matrix interpolated __attribute__((aligned(16)));
        const Mtx* source = (const Mtx*)record->words.w1;
        const Matrix* matrix = (const Matrix*)source;

        if (PspFrameInterpolation_ResolveMatrix(source, G_MTX_LOAD | G_MTX_MODELVIEW, &interpolated)) {
            matrix = &interpolated;
        }
        if (!n64psp_aabb_inside_clip_affine_sides(bounds, (const n64psp_mat4f*)matrix, &ctx->alignedMatrices.projection,
                                                  0.0f, 0.001f, 0.0005f, guardSide)) break;
        if (accepted == 0) {
            if (!PspGfxGuTexture_IsHandleValid(sEffectCloudsHandle)) {
                request.format = PSP_GFX_TEXTURE_IA16;
                request.pixels = aPlCloudsTex;
                request.width = 64;
                request.height = 32;
                if (!PspGfxBackendGu_FindTexture(&request, &texture) &&
                    !PspGfxBackendGu_CreateTexture(&request, &texture)) goto fallback;
                sEffectCloudsHandle = texture.handle;
            }
            if (!PspGfxBackendGu_ReserveVertices(count * 6, &reservation)) goto fallback;
        }
        psp_effect_clouds_quad(reservation.vertices + accepted * 6, matrix, record->words.w0 & 255);
        accepted++;
    }
    if (accepted) {
        const Gfx* last = records[accepted - 1];

        state.texture = sEffectCloudsHandle;
        state.textureEnv = PSP_GFX_TEX_MODULATE;
        state.wrapS = state.wrapT = PSP_GFX_WRAP_CLAMP;
        state.alphaTest = state.blend = state.depthTest = 1;
        PspGfxBackendGu_DrawReservedTriangles(&reservation, accepted * 6, &state);
        ctx->primitiveR = ctx->primitiveG = ctx->primitiveB = 255;
        ctx->primitiveA = last->words.w0 & 255;
        psp_gfx_dl_mark_effective_material_dirty(ctx);
        ctx->stats.commandCount += accepted;
        return last + 1;
    }

fallback:
    psp_effect_clouds_fallback(ctx, first, depth);
    return first + 1;
}

static const Gfx* __attribute__((noinline)) psp_effect_batch_dispatch(PspGfxDlContext* ctx, const Gfx* first,
                                                                      u32 depth) {
    u32 w0 = first->words.w0;

    if ((w0 & PSP_TITANIA_DUST_MASK) == PSP_TITANIA_DUST) return psp_titania_dust(ctx, first, depth);
    if ((w0 & PSP_EFFECT_SUB_MASK) == PSP_EFFECT_TRACKS) return psp_effect_tracks(ctx, first, depth);
    if ((w0 & PSP_EFFECT_SUB_MASK) == PSP_EFFECT_CLOUDS) return psp_effect_clouds(ctx, first, depth);
    return psp_effect_firesmoke(ctx, first, depth);
}
