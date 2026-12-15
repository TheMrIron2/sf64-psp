#include "src/psp/gfx/gfx_psp_titania.h"

extern u16 aTiGroundTex1[];
extern Gfx D_i5_801C2528[PSP_TITANIA_ROWS][35];

typedef char PspTitaniaLayoutCheck[sizeof(PspTitaniaVertex) == sizeof(PspGfxGuLitVertex) ? 1 : -1];

#ifdef WORLD_GE_WIDE
#include "experiments/ge-optimisation/wide-trace.inc.c"
#else
#define TITANIA_COUNT(field, count) ((void)0)
#endif

int PspTitaniaTerrain_Enabled(void) {
    return PspGfxBackend_IsGu() && !PSP_ORIGINAL_FOG &&
           PspSettings_GetConfiguredGeLighting() == PSP_GE_LIGHTING_POWERED
#ifdef WORLD_GE_WIDE
           && gGeTerrainMode
#endif
        ;
}

enum { TITANIA_COMPAT, TITANIA_NATIVE, TITANIA_CULL };

static int psp_titania_classify(const PspTitaniaBounds* bounds, const n64psp_mat4f* clip,
                               const float side[2]) {
    const float* extent = bounds->extent;
    const float* position = bounds->center;
    float center[4];
    unsigned axis, component;
    int sign, inside;

    for (component = 0; component < 4; component++) {
        center[component] = clip->m[3][component] + position[0] * clip->m[0][component] +
            position[1] * clip->m[1][component] + position[2] * clip->m[2][component];
    }
    inside = !bounds->zeroNormal &&
        (center[3] - (__builtin_fabsf(clip->m[0][3]) * extent[0] +
                      __builtin_fabsf(clip->m[1][3]) * extent[1] +
                      __builtin_fabsf(clip->m[2][3]) * extent[2]) > 0.001f);
    for (component = 0; component < 3; component++) {
        float span = (component == 2 ? 1.0f : side[component]) - 0.0005f;

        for (sign = -1; sign <= 1; sign += 2) {
            float coord = center[component] * sign;
            float radius = 0.0f;

            if (center[3] + coord < 0.0f) {
                for (axis = 0; axis < 3; axis++) {
                    radius += __builtin_fabsf(clip->m[axis][3] + clip->m[axis][component] * sign) * extent[axis];
                }
                if (center[3] + coord + radius < -0.001f) return TITANIA_CULL;
            }
            if (!inside) continue;
            radius = 0.0f;
            for (axis = 0; axis < 3; axis++) {
                radius += __builtin_fabsf(clip->m[axis][3] * span + clip->m[axis][component] * sign) * extent[axis];
            }
            inside = center[3] * span + coord - radius > 0.0f;
        }
    }
    return inside ? TITANIA_NATIVE : TITANIA_COMPAT;
}

static void psp_titania_compat_core(PspGfxDlContext* ctx, const Vtx* src, unsigned first, unsigned end) {
    unsigned i;

    psp_gfx_dl_load_vertices(ctx, src + first * 2, (end - first + 1) * 2, first * 2);
    for (i = first; i < end; i++) {
        unsigned v = i * 2;

        psp_gfx_dl_emit_tri(ctx, v, v + 1, v + 3);
        psp_gfx_dl_emit_tri(ctx, v, v + 3, v + 2);
    }
}

static void psp_titania_compat_wing(PspGfxDlContext* ctx, const Vtx* core, const Vtx* wings, int right) {
    unsigned first = right ? 30 : 32;
    unsigned second = right ? 34 : 0;

    psp_gfx_dl_load_vertices(ctx, core + (right ? 30 : 0), 2, right ? 30 : 0);
    psp_gfx_dl_load_vertices(ctx, wings + right * 2, 2, 32 + right * 2);
    psp_gfx_dl_emit_tri(ctx, first, first + 1, second + 1);
    psp_gfx_dl_emit_tri(ctx, first, second + 1, second);
}

static void psp_titania_draw_strip(PspGfxDlContext* ctx, const PspTitaniaVertex* vertices,
                                  unsigned cells, const PspGfxDrawState* state,
                                  const PspGfxGuMeshLighting* lighting, const PspGfxGuMeshUv* uv) {
    unsigned count = (cells + 1) * 2;

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    PspGfxBackendGu_DrawTerrainStrip(vertices, count, state,
                                     &ctx->alignedMatrices.modelview.m[0][0], lighting, uv);
    TITANIA_COUNT(native, cells);
    TITANIA_COUNT(draws, 1);
    TITANIA_COUNT(inputs, count);
}

static int psp_titania_reject(unsigned reason) {
#ifdef WORLD_GE_WIDE
    sTitaniaSample.reason = reason;
    TITANIA_COUNT(rejected, 1);
#else
    (void)reason;
#endif
    return 0;
}

static __attribute__((noinline)) int psp_titania_render(PspGfxDlContext* ctx, const Gfx* commands,
                                                        const PspTitaniaPool* pool, unsigned depth) {
    const u32 geometry = G_ZBUFFER | G_SHADE | G_CULL_BACK | G_FOG | G_LIGHTING | G_SHADING_SMOOTH;
    const u32 matrix = ((u32) PSP_GFX_OP_PORT_MTXF << 24) | (G_MTX_PUSH << 16) | sizeof(Mtx);
    const Gfx expectedPop = gsSPPopMatrix(G_MTX_MODELVIEW);
    const Gfx expectedLoad = gsSPVertex(NULL, PSP_TITANIA_CORE_VERTICES, 0);
    const Gfx expectedWingLoad = gsSPVertex(NULL, 4, PSP_TITANIA_CORE_VERTICES);
    PspGfxDrawState state = {0};
    PspGfxDlFogProjection fogProjection;
    const PspGfxGuMeshLighting* lighting;
    PspGfxGuMeshUv uv;
    float fogColor[4], side[2];
    unsigned row, i;

    if (!PspTitaniaTerrain_Enabled() || !ctx->hasProjection || !ctx->hasModelview ||
        psp_gfx_dl_has_subviewport(ctx) || ctx->modelviewStackDepth >= PSP_GFX_DL_MTX_STACK_DEPTH ||
        ctx->hudCanvasScaleX != 1.0f || ctx->geometryMode != geometry ||
        ctx->otherModeL != (G_RM_FOG_SHADE_A | G_RM_AA_ZB_OPA_SURF2) ||
        ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA || !ctx->textureEnabled ||
        ctx->textureImage != aTiGroundTex1 || ctx->textureFormat != G_IM_FMT_RGBA ||
        ctx->textureSize != G_IM_SIZ_16b || ctx->textureWidth != 32 || ctx->textureHeight != 32 ||
        psp_gfx_dl_depth_bias_enabled(ctx) || depth + 1 >= PSP_GFX_DL_MAX_DEPTH ||
        PSP_GFX_DL_MAX_COMMANDS - ctx->stats.commandCount < PSP_TITANIA_DRAW_ROWS * 38) return psp_titania_reject(1);

    for (i = 0; i < GFX_TASK_POOL_COUNT; i++) {
        if (pool == &gPspTitaniaPools[i]) break;
    }
    if (i == GFX_TASK_POOL_COUNT || pool->first >= PSP_TITANIA_ROWS) return psp_titania_reject(2);
    row = pool->first;
    for (i = 0; i < PSP_TITANIA_DRAW_ROWS; i++) {
        const Gfx* chain = commands + i * 3;
        const Gfx* child = D_i5_801C2528[row];

        if (chain[0].words.w0 != matrix || !chain[0].words.w1 || (chain[0].words.w1 & 15u) ||
            chain[1].words.w0 != ((u32)(u8) G_DL << 24) || chain[1].words.w1 != (u32)child ||
            chain[2].words.w0 != expectedPop.words.w0 || chain[2].words.w1 != expectedPop.words.w1 ||
            child[0].words.w0 != expectedLoad.words.w0 || !child[0].words.w1 ||
            (pool->wide && (child[31].words.w0 != expectedWingLoad.words.w0 || !child[31].words.w1)) ||
            !psp_gfx_dl_is_end(psp_gfx_dl_opcode(child + (pool->wide ? 34 : 31)))) return psp_titania_reject(2);
        row = (row + PSP_TITANIA_ROWS - 1) % PSP_TITANIA_ROWS;
    }

    state.projectionMatrix = &ctx->projection[0][0];
    state.projectionSerial = ctx->projectionSerial;
    state.viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, state.projectionMatrix);
    if (!PspGfxBackendGu_TerrainGuardLimits(state.viewport, side)) return psp_titania_reject(3);

    psp_gfx_dl_prepare_effective_lights(ctx);
    lighting = psp_gfx_dl_retained_lighting_mode(ctx, 0, PSP_GE_LIGHTING_POWERED);
    if (!lighting) return psp_titania_reject(4);

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    psp_gfx_dl_resolve_effective_material_state(ctx);
    if (!PspGfxTextureHandle_IsValid(ctx->effectiveMaterial.texture) || ctx->textureMirrorFallback ||
        ctx->effectiveMaterial.classification.blend ||
        ctx->effectiveMaterial.classification.premultiplied) return psp_titania_reject(5);
    if (!PspGfxBackendGu_BeginStaticMesh((PSP_TITANIA_DRAW_ROWS - 1) * (PSP_TITANIA_GROUPS + 2 * pool->wide))) {
        return psp_titania_reject(6);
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

    row = pool->first;
    for (i = 0; i < PSP_TITANIA_DRAW_ROWS; i++, commands += 3) {
        const PspTitaniaRow* packed = &pool->rows[row];
        const Gfx* child = D_i5_801C2528[row];
        const Vtx* core = (const Vtx*)child[0].words.w1;
        n64psp_mat4f transform;
        int body, classes[PSP_TITANIA_GROUPS + 2];
        unsigned group, groups = PSP_TITANIA_GROUPS + 2 * pool->wide;

        row = (row + PSP_TITANIA_ROWS - 1) % PSP_TITANIA_ROWS;
        psp_gfx_dl_handle_mtx(ctx, commands, 1);

        // The last row restores the outgoing Fast3D slots
        if (i == PSP_TITANIA_DRAW_ROWS - 1) {
            psp_gfx_dl_run_internal(ctx, child, depth + 1);
            TITANIA_COUNT(fallback, PSP_TITANIA_CELLS + 2 * pool->wide);
        } else {
            psp_gfx_dl_prepare_batch_matrices(ctx);
            n64psp_mat4f_mul(&transform, &ctx->alignedMatrices.projection, &ctx->alignedMatrices.modelview);
            body = psp_titania_classify(&packed->body, &transform, side);
            for (group = 0; group < PSP_TITANIA_GROUPS; group++) {
                classes[group] = group > 0 && group < PSP_TITANIA_GROUPS - 1 && body != TITANIA_COMPAT
                    ? body : psp_titania_classify(&packed->groups[group], &transform, side);
            }
            for (; group < groups; group++) {
                classes[group] = psp_titania_classify(&packed->wings[group - PSP_TITANIA_GROUPS], &transform, side);
            }
            for (group = 0; group < PSP_TITANIA_GROUPS;) {
                unsigned first = group++;
                int kind = classes[first];
                unsigned start, end;

                while (group < PSP_TITANIA_GROUPS && classes[group] == kind) group++;
                start = sTitaniaCellEdges[first];
                end = sTitaniaCellEdges[group];
                if (kind == TITANIA_NATIVE) {
                    psp_titania_draw_strip(ctx, packed->vertices + 2 + start * 2, end - start, &state, lighting, &uv);
                } else if (kind == TITANIA_COMPAT) {
                    psp_titania_compat_core(ctx, core, start, end);
                    TITANIA_COUNT(fallback, end - start);
                } else {
                    TITANIA_COUNT(culled, end - start);
                }
            }
            for (; group < groups; group++) {
                unsigned right = group - PSP_TITANIA_GROUPS;

                if (classes[group] == TITANIA_NATIVE) {
                    psp_titania_draw_strip(ctx, packed->vertices + right * (PSP_TITANIA_VERTICES - 4),
                                           1, &state, lighting, &uv);
                } else if (classes[group] == TITANIA_COMPAT) {
                    psp_titania_compat_wing(ctx, core, (const Vtx*)child[31].words.w1, right);
                    TITANIA_COUNT(fallback, 1);
                } else {
                    TITANIA_COUNT(culled, 1);
                }
            }
        }
        psp_gfx_dl_handle_pop_mtx(ctx);
        ctx->stats.commandCount += 3;
    }
    return 1;
}
