#include "gfx_psp_gu_device.h"
#include "gfx_psp_titania.h"

extern u8 aTiEffectTiDustFrame1Tex[], aTiEffectTiDustFrame2Tex[], aTiEffectTiDustFrame3Tex[];
extern u8 aTiEffectTiDustFrame4Tex[], aTiEffectTiDustFrame5Tex[], aTiEffectTiDustFrame6Tex[];
static int psp_gfx_dl_try_rcp_setup(PspGfxDlContext* ctx, const Gfx* child, u32 depth);

enum {
    TITANIA_DUST_SIDE = 32,
    TITANIA_DUST_TILE = TITANIA_DUST_SIDE + 2,
    TITANIA_DUST_WIDTH = 256,
    TITANIA_DUST_HEIGHT = 64,
    TITANIA_DUST_BATCH = 32,
};

static u8 sTitaniaDustAtlas[TITANIA_DUST_WIDTH * TITANIA_DUST_HEIGHT] __attribute__((aligned(16)));
static int sTitaniaDustAtlasReady;
static PspGfxTextureHandle sTitaniaDustHandle;
static u32 sTitaniaDustPrim;
static u32 sTitaniaDustEnv;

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
    psp_gfx_dl_run_internal(ctx, commands, depth);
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

static const Gfx* __attribute__((noinline)) psp_titania_dust(PspGfxDlContext* ctx, const Gfx* first, u32 depth) {
    static const float bounds[2][3] = { {-20.0f, -20.0f, 0.0f}, {20.0f, 20.0f, 0.0f} };
    const u32 loadMatrix = ((u32)PSP_GFX_OP_PORT_MTXF << 24) | (G_MTX_LOAD << 16) | sizeof(Mtx);
    PspGfxTextureRequest request = {0};
    PspGfxTextureResult texture;
    PspGfxVertexReservation reservation;
    PspGfxDrawState state = {0};
    const Gfx* next = first;
    const Gfx* records[TITANIA_DUST_BATCH];
    unsigned count = 0, accepted = 0;

#if PSP_RENDERER_DIAGNOSTICS
    if (ctx->traceActive) goto fallback;
#endif
    if (!PspGfxBackend_IsGu() || !ctx->hasProjection || ctx->terrainDepthBias ||
        psp_gfx_dl_has_subviewport(ctx) || ctx->hudCanvasScaleX != 1.0f ||
        depth + 1 >= PSP_GFX_DL_MAX_DEPTH) goto fallback;

    while (count < TITANIA_DUST_BATCH &&
           (next->words.w0 & PSP_TITANIA_DUST_MASK) == PSP_TITANIA_DUST) {
        unsigned frame = (next->words.w0 >> 8) & 7;

        if (frame >= PSP_TITANIA_DUST_FRAMES || !PspAquasParticles_ValidMatrix(next->words.w1)) break;
        records[count++] = next++;
        // The dust matrix replaces the object matrix before any geometry
        if (next->words.w0 == loadMatrix &&
            (next[1].words.w0 & PSP_TITANIA_DUST_MASK) == PSP_TITANIA_DUST) next++;
    }
    if (count < 1) goto fallback;

    state.projectionMatrix = &ctx->projection[0][0];
    state.projectionSerial = ctx->projectionSerial;
    state.viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, state.projectionMatrix);
    if (!PspGfxGuDevice_CanAppendOverlay(count * 6 * sizeof(PspGfxVertex) + 4096)) goto fallback;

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
        if (!n64psp_aabb_inside_clip(bounds, (const n64psp_mat4f*)matrix, &ctx->alignedMatrices.projection,
                                    0.0f, 0.001f, 0.0005f)) break;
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
        if (!psp_gfx_dl_try_rcp_setup(ctx, gRcpSetupDLs[SETUPDL_64], depth)) {
            psp_gfx_dl_run_internal(ctx, gRcpSetupDLs[SETUPDL_64], depth);
        }
        psp_gfx_dl_mark_effective_material_dirty(ctx);
        ctx->stats.commandCount += last - first + 1;
        return last + 1;
    }

fallback:
    psp_titania_dust_fallback(ctx, first, depth);
    return first + 1;
}
