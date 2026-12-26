#include "experiments/ge-optimisation/trial.h"

extern u16 aTiGroundTex1[];
void GeTerrain_Draw(const GeTerrainVertex* vertices, const u16* indices, unsigned count,
                    const PspGfxDrawState* state, const float* modelview,
                    const PspGfxGuMeshLighting* lighting, const PspGfxGuMeshUv* uv, int guard);

#define GE_CELL(i) (2 * (i) + 1), (2 * (i)), (2 * (i) + 2), (2 * (i) + 1), (2 * (i) + 2), (2 * (i) + 3)
static const u16 sGeTerrainIndices[] __attribute__((aligned(16))) = {
    GE_CELL(0), GE_CELL(1), GE_CELL(2), GE_CELL(3), GE_CELL(4),
    GE_CELL(5), GE_CELL(6), GE_CELL(7), GE_CELL(8), GE_CELL(9),
    GE_CELL(10), GE_CELL(11), GE_CELL(12), GE_CELL(13), GE_CELL(14),
};
#undef GE_CELL

#ifdef WORLD_GE_PREVIEW
#define GeTerrain_Measure(ctx, begin) ((void)0)
#define GE_TERRAIN_COUNT(field, count) ((void)0)

int GeTerrain_Enabled(void) {
    return PspGfxBackend_IsGu() && PspSettings_UseFastGraphics() &&
           PspSettings_GetGeLighting() == PSP_GE_LIGHTING_POWERED;
}
#else
#define GE_TERRAIN_COUNT(field, count) (sGeTerrainSample.field += (count))

typedef struct {
    unsigned at, clipped, shared, submitted;
    unsigned native, outside, fallback, draws, inputs, rejected;
    unsigned rejectReason;
} GeTerrainSample;

static GeTerrainSample sGeTerrainSample;

static void GeTerrain_Measure(PspGfxDlContext* ctx, int begin) {
    GeTerrainSample* s = &sGeTerrainSample;

    if (begin) {
        if (!gPaceActive) return;
        sGeTerrainCountLoads = 1;
        sGeTerrainLoadCount = 0;
        *s = (GeTerrainSample) {
            .at = sceKernelGetSystemTimeLow(),
            .clipped = ctx->stats.clippedTriangleCount, .shared = ctx->stats.sharedClipTriangleCount,
            .submitted = ctx->stats.drawVertexCount,
        };
    } else if (s->at) {
        unsigned elapsed = sceKernelGetSystemTimeLow() - s->at;

        sGeTerrainCountLoads = 0;
        PACE_EVENT(PACE_GE_TERRAIN, elapsed, sGeTerrainLoadCount,
                   ctx->stats.clippedTriangleCount - s->clipped,
                   ctx->stats.sharedClipTriangleCount - s->shared, ctx->stats.drawVertexCount - s->submitted);
        PACE_EVENT(PACE_GE_ADMIT, s->native, s->outside, s->fallback, s->draws, s->rejected);
        PACE_EVENT(PACE_GE_INPUTS, s->inputs, s->rejectReason, 0, 0, 0);
        s->at = 0;
    }
}
#endif

static void GeTerrain_CompatCells(PspGfxDlContext* ctx, const Vtx* src, unsigned first, unsigned cells) {
    unsigned end = first + cells;

    psp_gfx_dl_load_vertices(ctx, src + first * 2, (cells + 1) * 2, first * 2);
    for (unsigned i = first; i < end; i++) {
        unsigned v = i * 2;

        psp_gfx_dl_emit_tri(ctx, v, v + 1, v + 3);
        psp_gfx_dl_emit_tri(ctx, v, v + 3, v + 2);
    }
}

static int GeTerrain_Class(const GeTerrainBounds* bounds, const n64psp_mat4f* transform, float side) {
    unsigned failed;
    int result = World_ClassifyBounds(bounds->center, bounds->extent, transform, side, &failed);

    return bounds->hasZeroNormal && result == WORLD_CLIP_INSIDE ? WORLD_CLIP_FALLBACK : result;
}

static int GeTerrain_Reject(unsigned reason) {
#ifdef WORLD_GE_PREVIEW
    (void)reason;
#else
    sGeTerrainSample.rejectReason = reason;
#endif
    return 0;
}

static unsigned GeTerrain_ClassRow(const GeTerrainRow* packed, const n64psp_mat4f* transform,
                                   float side, unsigned mode, int last, int* classes, const u8** edges) {
    static const u8 full[] = {0, GE_TERRAIN_CELLS};
    static const u8 uniform[] = {0, 5, 10, 15};
    int whole;

    *edges = full;
    if (last) {
        // The last row restores the outgoing Fast3D slots
        classes[0] = WORLD_CLIP_FALLBACK;
        return 1;
    }
    if (mode == 4) {
        int body = GeTerrain_Class(&packed->bounds[GE_TERRAIN_BODY], transform, side);

        *edges = sGeTerrainWingEdges;
        for (unsigned group = 0; group < GE_TERRAIN_WING_GROUPS; group++) {
            classes[group] = group > 0 && group < GE_TERRAIN_WING_GROUPS - 1 && body != WORLD_CLIP_FALLBACK
                ? body : GeTerrain_Class(&packed->bounds[GE_TERRAIN_WINGS + group], transform, side);
        }
        return GE_TERRAIN_WING_GROUPS;
    }
    whole = GeTerrain_Class(&packed->bounds[0], transform, side);
    if (whole != WORLD_CLIP_FALLBACK) {
        classes[0] = whole;
        return 1;
    }
    *edges = uniform;
    for (unsigned group = 0; group < GE_TERRAIN_GROUPS; group++) {
        classes[group] = GeTerrain_Class(&packed->bounds[group + 1], transform, side);
    }
    return GE_TERRAIN_GROUPS;
}

static __attribute__((noinline)) int GeTerrain_Render(PspGfxDlContext* ctx, const Gfx* commands,
                                                       const GeTerrainPool* pool, unsigned depth) {
    const u32 geometry = G_ZBUFFER | G_SHADE | G_CULL_BACK | G_FOG | G_LIGHTING | G_SHADING_SMOOTH;
    const Gfx expectedMatrix = { .words = {
        ((u32) PSP_GFX_OP_PORT_MTXF << 24) | (G_MTX_PUSH << 16) | sizeof(Mtx), 0,
    }};
    const Gfx expectedPop = gsSPPopMatrix(G_MTX_MODELVIEW);
    const Gfx expectedLoad = gsSPVertex(NULL, GE_TERRAIN_COLS * 2, 0);
    PspGfxDrawState state = {0};
    PspGfxDlFogProjection fogProjection;
    const PspGfxGuMeshLighting* lighting;
    PspGfxGuMeshUv uv;
    float fogColor[4], side;
    const unsigned mode = gGeTerrainMode;
    unsigned row = pool->first;
    static int indicesSealed;

    if (pool->wide || row >= GE_TERRAIN_ROWS || !PspGfxBackend_IsGu() || PSP_ORIGINAL_FOG ||
        !ctx->hasProjection || !ctx->hasModelview || psp_gfx_dl_has_subviewport(ctx) ||
        ctx->modelviewStackDepth >= PSP_GFX_DL_MTX_STACK_DEPTH || ctx->hudCanvasScaleX != 1.0f ||
        ctx->geometryMode != geometry || ctx->otherModeL != (G_RM_FOG_SHADE_A | G_RM_AA_ZB_OPA_SURF2) ||
        ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA || !ctx->textureEnabled ||
        ctx->textureImage != aTiGroundTex1 || ctx->textureFormat != G_IM_FMT_RGBA ||
        ctx->textureSize != G_IM_SIZ_16b || ctx->textureWidth != 32 || ctx->textureHeight != 32 ||
        psp_gfx_dl_depth_bias_enabled(ctx) || depth + 1 >= PSP_GFX_DL_MAX_DEPTH ||
        PSP_GFX_DL_MAX_COMMANDS - ctx->stats.commandCount < GE_TERRAIN_DRAW_ROWS * 38) return GeTerrain_Reject(1);

    for (unsigned i = 0; i < GE_TERRAIN_DRAW_ROWS; i++) {
        const Gfx* chain = commands + i * 3;
        const Gfx* child = (const Gfx*)chain[1].words.w1;

        if (chain[0].words.w0 != expectedMatrix.words.w0 || !chain[0].words.w1 || (chain[0].words.w1 & 15u) ||
            chain[1].words.w0 != ((u32)(u8) G_DL << 24) || !child ||
            chain[2].words.w0 != expectedPop.words.w0 || chain[2].words.w1 != expectedPop.words.w1 ||
            child[0].words.w0 != expectedLoad.words.w0 || !child[0].words.w1 ||
            !psp_gfx_dl_is_end(psp_gfx_dl_opcode(child + 31))) return GeTerrain_Reject(2);
    }

    state.projectionMatrix = &ctx->projection[0][0];
    state.projectionSerial = ctx->projectionSerial;
    state.viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, state.projectionMatrix);
    if (!PspGfxBackendGu_MeshViewportSupported(state.viewport)) return GeTerrain_Reject(3);
    side = mode >= 3 || PspGfxBackendGu_MeshSideClipSupported(state.viewport) ? 4.0f : 1.0f;

    psp_gfx_dl_prepare_effective_lights(ctx);
    lighting = psp_gfx_dl_retained_lighting(ctx, 0);
    if (!lighting) return GeTerrain_Reject(4);

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    psp_gfx_dl_resolve_effective_material_state(ctx);
    if (!PspGfxTextureHandle_IsValid(ctx->effectiveMaterial.texture) || ctx->textureMirrorFallback ||
        ctx->effectiveMaterial.classification.blend ||
        ctx->effectiveMaterial.classification.premultiplied) return GeTerrain_Reject(5);
    if (!PspGfxBackendGu_BeginStaticMesh((GE_TERRAIN_DRAW_ROWS - 1) *
                                         (mode == 4 ? GE_TERRAIN_WING_GROUPS : GE_TERRAIN_GROUPS))) {
        return GeTerrain_Reject(6);
    }
    psp_gfx_dl_resolve_effective_depth_state(ctx);
    psp_gfx_dl_update_texture_uv_coefficients(ctx);
    psp_gfx_dl_get_fog_projection(ctx->fogProjection, &fogProjection);
    psp_gfx_dl_resolve_fog_values(ctx, 1, &fogProjection, fogColor, &state.fogStart, &state.fogEnd);
    state.fog = ctx->fogMul != 0 && state.fogEnd > state.fogStart;
    state.fogColor = fogColor;
    state.texture = ctx->effectiveMaterial.texture;
    state.textureEnv = ctx->effectiveMaterial.classification.textureEnv;
    state.textureEnvColor = ctx->effectiveMaterial.textureEnvColor;
    state.wrapS = ctx->effectiveMaterial.wrapS;
    state.wrapT = ctx->effectiveMaterial.wrapT;
    state.alphaTest = ctx->effectiveMaterial.classification.alphaTest;
    state.pointFilter = ctx->effectiveMaterial.classification.pointFilter;
    state.depthTest = ctx->effectiveDepth.depthTest;
    state.depthWrite = ctx->effectiveDepth.depthWrite;
    psp_gfx_dl_apply_rsp_viewport(ctx, &state);
    uv = (PspGfxGuMeshUv) {ctx->textureUvMulS, ctx->textureUvMulT, ctx->textureUvAddS, ctx->textureUvAddT};

    if (!indicesSealed && mode == 1) {
        PspGfxBackendGu_SealMeshData(sGeTerrainIndices, sizeof(sGeTerrainIndices));
        indicesSealed = 1;
    }
    for (unsigned i = 0; i < GE_TERRAIN_DRAW_ROWS; i++, commands += 3) {
        const GeTerrainRow* packed = &pool->rows[row];
        const Gfx* child = (const Gfx*)commands[1].words.w1;
        const float* mv = &ctx->alignedMatrices.modelview.m[0][0];
        n64psp_mat4f transform;
        int classes[GE_TERRAIN_WING_GROUPS];
        const u8* edges;
        unsigned groups;

        row = (row + GE_TERRAIN_ROWS - 1) % GE_TERRAIN_ROWS;
        psp_gfx_dl_handle_mtx(ctx, commands, 1);
        psp_gfx_dl_prepare_batch_matrices(ctx);
        n64psp_mat4f_mul(&transform, &ctx->alignedMatrices.projection, &ctx->alignedMatrices.modelview);
        groups = GeTerrain_ClassRow(packed, &transform, side, mode, i == GE_TERRAIN_DRAW_ROWS - 1, classes, &edges);

        for (unsigned group = 0; group < groups;) {
            unsigned first = group++;
            int kind = classes[first];

            while (group < groups && classes[group] == kind) group++;
            unsigned cell = edges[first], count = edges[group] - cell;

            switch (kind) {
                case WORLD_CLIP_INSIDE: {
                    unsigned input = mode == 1 ? count * 6 : (count + 1) * 2;

                    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                    GeTerrain_Draw(packed->vertex + (mode == 1 ? 0 : cell * 2),
                                   mode == 1 ? sGeTerrainIndices + cell * 6 : NULL,
                                   input, &state, mv, lighting, &uv, mode >= 3);
                    GE_TERRAIN_COUNT(native, count);
                    GE_TERRAIN_COUNT(draws, 1);
                    GE_TERRAIN_COUNT(inputs, input);
                    break;
                }
                case WORLD_CLIP_OUTSIDE:
                    GE_TERRAIN_COUNT(outside, count);
                    break;
                default:
                    if (count == GE_TERRAIN_CELLS) {
                        psp_gfx_dl_run_internal(ctx, child, depth + 1);
                    } else {
                        GeTerrain_CompatCells(ctx, (const Vtx*)child[0].words.w1, cell, count);
                    }
                    GE_TERRAIN_COUNT(fallback, count);
                    break;
            }
        }
        psp_gfx_dl_handle_pop_mtx(ctx);
        ctx->stats.commandCount += 3;
    }
    return 1;
}
