#include <malloc.h>
#include "src/psp/gfx/gfx_psp_gu_device.h"
#include "src/psp/gfx/gfx_psp_dynafloor.h"

static const PspDynaFloorPool* sActiveDynaFloor;
static u16* sDynaFloorIndices;
extern u16 aBoGroundTex1[];
extern u16 aBoGroundTex2[];

static const u16 sBolseArcIndices[PSP_BOLSE_ARC_INDICES] __attribute__((aligned(64))) = {
     0,  1,  2,  0,  2,  3,  4,  0,  3,  4,  3,  5,
     1,  6,  7,  1,  7,  2,  6,  8,  9,  6,  9,  7,
     8, 10, 11,  8, 11,  9, 10, 12, 13, 10, 13, 11,
    12, 14, 23, 12, 23, 13, 14, 24, 25, 14, 25, 23,
    15,  4,  5, 15,  5, 26, 16, 27, 17, 16, 17, 28,
    17, 18, 29, 17, 29, 28, 18, 19, 30, 18, 30, 29,
    19, 20, 31, 19, 31, 30, 20, 22, 32, 20, 32, 31,
    21, 15, 26, 21, 26, 33, 22, 21, 33, 22, 33, 32,
};

int PspDynaFloor_Enabled(void) {
    return PspGfxBackend_IsGu() && !PSP_ORIGINAL_FOG &&
           PspSettings_GetConfiguredGeLighting() == PSP_GE_LIGHTING_POWERED;
}

int PspBolseNative_Enabled(void) {
    return PspGfxBackend_IsGu() && !PSP_ORIGINAL_FOG;
}

typedef struct {
    u8 row;
    u8 group;
} PspDynaFloorFallback;

static __attribute__((noinline)) int psp_dynafloor_init_indices(void) {
    unsigned r, c, out = 0;

    if (sDynaFloorIndices) return 1;
    sDynaFloorIndices = (u16*) memalign(64, PSP_DYNAFLOOR_INDICES * sizeof(u16));
    if (!sDynaFloorIndices) return 0;
    // Match the exact grid diagonal and winding of Zoness water and Solar lava
    for (r = 0; r < PSP_DYNAFLOOR_CELLS; r++) {
        for (c = 0; c < PSP_DYNAFLOOR_CELLS; c++) {
            u16 v00 = (u16) (r * PSP_DYNAFLOOR_GRID + c);
            u16 v01 = (u16) (v00 + 1);
            u16 v10 = (u16) (v00 + PSP_DYNAFLOOR_GRID);
            u16 v11 = (u16) (v10 + 1);

            sDynaFloorIndices[out++] = v00;
            sDynaFloorIndices[out++] = v10;
            sDynaFloorIndices[out++] = v11;
            sDynaFloorIndices[out++] = v00;
            sDynaFloorIndices[out++] = v11;
            sDynaFloorIndices[out++] = v01;
        }
    }
    PspGfxBackendGu_SealMeshData(sDynaFloorIndices, PSP_DYNAFLOOR_INDICES * sizeof(u16));
    return 1;
}

static void psp_dynafloor_compat_group(PspGfxDlContext* ctx, const PspDynaFloorPool* pool, unsigned row,
                                       unsigned group) {
    Vtx local[10];
    unsigned col = group * PSP_DYNAFLOOR_GROUP_CELLS;
    unsigned k;

    for (k = 0; k < 5; k++) {
        local[k] = pool->sourceVtx[row * PSP_DYNAFLOOR_GRID + col + k];
        local[k + 5] = pool->sourceVtx[(row + 1) * PSP_DYNAFLOOR_GRID + col + k];
    }
    psp_gfx_dl_load_vertices(ctx, local, 10, 0);
    for (k = 0; k < PSP_DYNAFLOOR_GROUP_CELLS; k++) {
        psp_gfx_dl_emit_tri(ctx, k, k + 5, k + 6);
        psp_gfx_dl_emit_tri(ctx, k, k + 6, k + 1);
    }
}

static __attribute__((noinline)) int psp_dynafloor_render(PspGfxDlContext* ctx, const PspDynaFloorPool* pool,
                                                          unsigned depth) {
    const u32 reqGeometry = G_ZBUFFER | G_SHADE | G_FOG | G_LIGHTING | G_SHADING_SMOOTH;
    PspGfxDrawState state = { 0 };
    PspGfxDlFogProjection fogProjection;
    const PspGfxGuMeshLighting* lighting;
    PspGfxGuMeshUv uv;
    n64psp_mat4f transform;
    float fogColor[4], side[2];
    Gfx prefix[9];
    PspDynaFloorFallback fallbacks[PSP_DYNAFLOOR_CELLS * PSP_DYNAFLOOR_GROUPS];
    unsigned fallbackCount = 0;
    unsigned r, g, i;
    int fullClass, cullBack;
    u16* indices = NULL;
    unsigned indexCount = 0;

    if (!PspDynaFloor_Enabled() || !ctx->hasProjection || !ctx->hasModelview ||
        psp_gfx_dl_has_subviewport(ctx) || ctx->hudCanvasScaleX != 1.0f ||
        (ctx->geometryMode & ~G_CULL_BACK) != reqGeometry ||
        ctx->otherModeL != (G_RM_FOG_SHADE_A | G_RM_AA_ZB_OPA_SURF2) ||
        ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA || !ctx->textureEnabled ||
        psp_gfx_dl_depth_bias_enabled(ctx) || depth + 1 >= PSP_GFX_DL_MAX_DEPTH ||
        PSP_GFX_DL_MAX_COMMANDS - ctx->stats.commandCount < 724) {
        return 0;
    }

    state.projectionMatrix = &ctx->projection[0][0];
    state.projectionSerial = ctx->projectionSerial;
    state.viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, state.projectionMatrix);
    if (!PspGfxBackendGu_TerrainGuardLimits(state.viewport, side)) return 0;

    psp_gfx_dl_prepare_effective_lights(ctx);
    lighting = psp_gfx_dl_retained_lighting_mode(ctx, 0, PSP_GE_LIGHTING_POWERED);
    if (!lighting) return 0;

    // Replay the 8 command texture load prefix to keep scroll state exact
    __builtin_memcpy(prefix, pool->sourceDl, 8 * sizeof(Gfx));
    gSPEndDisplayList(prefix + 8);
    psp_gfx_dl_run_internal(ctx, prefix, depth + 1);

    if (ctx->textureImage != pool->texture || ctx->textureFormat != G_IM_FMT_RGBA ||
        ctx->textureSize != G_IM_SIZ_16b || ctx->textureWidth != 32 || ctx->textureHeight != 32) {
        return 0;
    }

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    psp_gfx_dl_resolve_effective_material_state(ctx);
    if (!PspGfxTextureHandle_IsValid(ctx->effectiveMaterial.texture) || ctx->textureMirrorFallback ||
        ctx->effectiveMaterial.classification.blend ||
        ctx->effectiveMaterial.classification.premultiplied) {
        return 0;
    }

    if (!psp_dynafloor_init_indices()) return 0;
    psp_gfx_dl_prepare_batch_matrices(ctx);
    n64psp_mat4f_mul(&transform, &ctx->alignedMatrices.projection, &ctx->alignedMatrices.modelview);

    fullClass = psp_titania_classify(&pool->fullTile, &transform, side);
    if (fullClass == TITANIA_CULL) {
        ctx->stats.commandCount += 715;
        return 1;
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
    uv = (PspGfxGuMeshUv) { ctx->textureUvMulS, ctx->textureUvMulT, ctx->textureUvAddS, ctx->textureUvAddT };
    cullBack = (ctx->geometryMode & G_CULL_BACK) != 0;

    if (fullClass == TITANIA_NATIVE) {
        if (!PspGfxBackendGu_BeginTerrain(&state, lighting, &uv)) return 0;
        PspGfxBackendGu_DrawTerrainTriangles(pool->vertices, sDynaFloorIndices, PSP_DYNAFLOOR_INDICES,
                                             &ctx->alignedMatrices.modelview.m[0][0], cullBack);
        PspGfxBackendGu_EndTerrain();
        ctx->stats.commandCount += 715;
        return 1;
    }

    indices = PspGfxBackendGu_AllocateMeshVertices(PSP_DYNAFLOOR_INDICES, 2, sizeof(*indices));
    if (!indices) return 0;
    if (!PspGfxBackendGu_BeginTerrain(&state, lighting, &uv)) return 0;

    for (r = 0; r < PSP_DYNAFLOOR_CELLS; r++) {
        int rowClass = psp_titania_classify(&pool->rows[r], &transform, side);

        if (rowClass == TITANIA_CULL) continue;
        if (rowClass == TITANIA_NATIVE) {
            __builtin_memcpy(indices + indexCount, sDynaFloorIndices + r * 96, 96 * sizeof(u16));
            indexCount += 96;
            continue;
        }
        for (g = 0; g < PSP_DYNAFLOOR_GROUPS; g++) {
            int groupClass = psp_titania_classify(&pool->groups[r][g], &transform, side);

            if (groupClass == TITANIA_CULL) continue;
            if (groupClass == TITANIA_NATIVE) {
                __builtin_memcpy(indices + indexCount, sDynaFloorIndices + r * 96 + g * 24, 24 * sizeof(u16));
                indexCount += 24;
            } else {
                fallbacks[fallbackCount++] = (PspDynaFloorFallback) { (u8) r, (u8) g };
            }
        }
    }

    if (indexCount) {
        PspGfxBackendGu_DrawTerrainTriangles(pool->vertices, indices, indexCount,
                                             &ctx->alignedMatrices.modelview.m[0][0], cullBack);
    }
    PspGfxBackendGu_EndTerrain();

    for (i = 0; i < fallbackCount; i++) {
        psp_dynafloor_compat_group(ctx, pool, fallbacks[i].row, fallbacks[i].group);
    }

    ctx->stats.commandCount += 715;
    return 1;
}

static int psp_bolse_classify(const PspTitaniaBounds* bounds, const n64psp_mat4f* clip, const float side[2]) {
    // The GE near clipper handles the far plane for these draws
    return psp_terrain_classify(bounds, clip, side, 1);
}

static __attribute__((noinline)) int psp_bolse_arc_render(PspGfxDlContext* ctx, const PspBolseArcPool* pool,
                                                          unsigned depth) {
    Gfx prefix[9];
    float side[2];
    n64psp_mat4f clip;
    PspGfxViewportPolicy viewport;
    PspGfxDrawState state = { 0 };
    PspGfxGuMeshUv uv;
    int cls;
    u32 meshColor;
    u32 envRgb;

    if (!pool || !PspGfxBackend_IsGu() || !ctx->hasProjection || !ctx->textureEnabled ||
        (ctx->geometryMode & (G_LIGHTING | G_TEXTURE_GEN)) ||
        ctx->combineMode != PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND) {
        return 0;
    }
    if (depth >= PSP_GFX_DL_MAX_DEPTH) {
        return 0;
    }
    viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, &ctx->projection[0][0]);
    if (!PspGfxBackendGu_MeshSideClipSupported(viewport) ||
        !PspGfxBackendGu_TerrainGuardLimits(viewport, side)) {
        return 0;
    }

    psp_gfx_dl_prepare_batch_matrices(ctx);
    n64psp_mat4f_mul(&clip, &ctx->alignedMatrices.projection, &ctx->alignedMatrices.modelview);
    cls = psp_bolse_classify(&pool->bounds, &clip, side);
    if (cls == TITANIA_CULL) {
        ctx->stats.commandCount += 49;
        return 1;
    }
    if (cls != TITANIA_NATIVE) {
        return 0;
    }

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_OTHER);
    // Replay the 8 command texture load prefix to keep tile state exact
    __builtin_memcpy(prefix, pool->sourceDl, 8 * sizeof(Gfx));
    prefix[8].words.w0 = ((u32) G_ENDDL) << 24;
    prefix[8].words.w1 = 0;
    psp_gfx_dl_run_internal(ctx, prefix, depth + 1);
    psp_gfx_dl_resolve_effective_material_state(ctx);
    psp_gfx_dl_update_texture_uv_coefficients(ctx);
    if (!PspGfxTextureHandle_IsValid(ctx->effectiveMaterial.texture)) {
        return 0;
    }

    state.pretransformed = 0;
    state.depthTest = (ctx->geometryMode & G_ZBUFFER) != 0;
    state.depthWrite = (ctx->otherModeL & Z_UPD) != 0;
    state.fog = 0;
    state.fogColor = NULL;
    state.fogStart = 0.0f;
    state.fogEnd = 0.0f;
    state.projectionMatrix = &ctx->projection[0][0];
    state.projectionSerial = ctx->projectionSerial;
    state.viewport = viewport;
    state.texture = ctx->effectiveMaterial.texture;
    state.textureEnv = ctx->effectiveMaterial.classification.textureEnv;
    state.textureEnvColor = ctx->effectiveMaterial.textureEnvColor;
    state.wrapS = ctx->effectiveMaterial.wrapS;
    state.wrapT = ctx->effectiveMaterial.wrapT;
    state.alphaTest = ctx->effectiveMaterial.classification.alphaTest;
    state.blend = ctx->effectiveMaterial.classification.blend;
    state.premultiplied = 0;
    state.pointFilter = ctx->effectiveMaterial.classification.pointFilter;
    psp_gfx_dl_apply_rsp_viewport(ctx, &state);

    if (!PspGfxBackendGu_BeginStaticMesh(1) ||
        !PspGfxBackendGu_BeginMeshDraw(&state, &ctx->alignedMatrices.modelview.m[0][0],
                                       (ctx->geometryMode & G_CULL_FRONT) != 0,
                                       (ctx->geometryMode & G_CULL_BACK) != 0, NULL)) {
        return 0;
    }

    uv = (PspGfxGuMeshUv) {
        ctx->textureUvMulS, ctx->textureUvMulT, ctx->textureUvAddS, ctx->textureUvAddT,
    };
    envRgb = ((u32) ctx->environmentR) | ((u32) ctx->environmentG << 8) | ((u32) ctx->environmentB << 16);
    meshColor = (state.textureEnv == PSP_GFX_TEX_MODULATE ? 0x00FFFFFFU : envRgb) |
                ((u32) ctx->primitiveA << 24);
    PspGfxGuDevice_SetFarClip(state.projectionMatrix, 1);
    PspGfxBackendGu_DrawMeshSpan(pool->vertices, sBolseArcIndices, PSP_BOLSE_ARC_INDICES,
                                 GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_INDEX_16BIT | GU_TRANSFORM_3D,
                                 &state, &uv, 1, meshColor);
    PspGfxGuDevice_SetFarClip(state.projectionMatrix, 0);
    psp_gfx_dl_mark_effective_material_dirty(ctx);
    ctx->effectiveDepth.dirty = 1;
    ctx->stats.commandCount += 49;
    return 1;
}

static void psp_bolse_ground_load_tex(PspGfxDlContext* ctx, int texId, const Gfx* sourceDl, unsigned depth) {
    Gfx load[12];
    Gfx* dst = load;

    if (texId) {
        gDPLoadTileTexture(dst++, aBoGroundTex2, G_IM_FMT_RGBA, G_IM_SIZ_16b, 32, 32);
    } else {
        gDPLoadTileTexture(dst++, aBoGroundTex1, G_IM_FMT_RGBA, G_IM_SIZ_16b, 32, 32);
    }
    *dst++ = sourceDl[0];
    *dst++ = sourceDl[1];
    *dst++ = sourceDl[2];
    dst->words.w0 = ((u32) G_ENDDL) << 24;
    dst->words.w1 = 0;
    psp_gfx_dl_run_internal(ctx, load, depth + 1);
}

static __attribute__((noinline)) void psp_bolse_ground_render(PspGfxDlContext* ctx, const PspBolseGroundPool* pool,
                                                              unsigned depth) {
    float side[2];
    float fogColor[4];
    float fogStart = 0.0f, fogEnd = 0.0f;
    n64psp_mat4f clip;
    PspGfxViewportPolicy viewport;
    PspGfxDrawState state = { 0 };
    PspGfxGuMeshUv uv;
    u16 idx1[PSP_BOLSE_GROUND_INDICES];
    u16 idx2[PSP_BOLSE_GROUND_INDICES];
    u8 fallbacks[PSP_BOLSE_GROUND_TILES];
    u32 count1 = 0, count2 = 0, fbCount = 0;
    u32 i;
    u32 meshColor;
    int cullFront, cullBack;
    int canGe;

    if (!pool || !ctx->hasProjection || depth + 1 >= PSP_GFX_DL_MAX_DEPTH) return;
    psp_gfx_dl_prepare_batch_matrices(ctx);
    viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, &ctx->projection[0][0]);
    canGe = PspGfxBackend_IsGu() && ctx->textureEnabled && !(ctx->geometryMode & (G_LIGHTING | G_TEXTURE_GEN)) &&
            PspGfxBackendGu_MeshSideClipSupported(viewport) &&
            PspGfxBackendGu_TerrainGuardLimits(viewport, side);

    if (canGe) {
        n64psp_mat4f_mul(&clip, &ctx->alignedMatrices.projection, &ctx->alignedMatrices.modelview);
        for (i = 0; i < PSP_BOLSE_GROUND_TILES; i++) {
            int cls = psp_bolse_classify(&pool->tileBounds[i], &clip, side);

            if (cls == TITANIA_CULL) continue;
            if (cls == TITANIA_NATIVE) {
                u16 base = (u16) (i * 4u);
                u16* out = pool->tileTex[i] ? (idx2 + count2) : (idx1 + count1);

                out[0] = (u16) (base + 1u);
                out[1] = (u16) (base + 2u);
                out[2] = (u16) (base + 3u);
                out[3] = (u16) (base + 1u);
                out[4] = (u16) (base + 3u);
                out[5] = base;
                if (pool->tileTex[i]) count2 += 6u;
                else count1 += 6u;
            } else {
                fallbacks[fbCount++] = (u8) i;
            }
        }
    } else {
        for (i = 0; i < PSP_BOLSE_GROUND_TILES; i++) fallbacks[fbCount++] = (u8) i;
    }

    if (count1 || count2) {
        u16* geIdx = PspGfxBackendGu_AllocateMeshVertices(count1 + count2, 2, sizeof(u16));

        if (!geIdx) {
            for (i = 0; i < PSP_BOLSE_GROUND_TILES; i++) fallbacks[i] = (u8) i;
            fbCount = PSP_BOLSE_GROUND_TILES;
            count1 = count2 = 0;
        } else {
            psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_OTHER);
            if (count1) __builtin_memcpy(geIdx, idx1, count1 * sizeof(u16));
            if (count2) __builtin_memcpy(geIdx + count1, idx2, count2 * sizeof(u16));

            {
                PspGfxDlFogProjection fogProjection;
                int wantFog = (ctx->otherModeL >> 30) == G_BL_CLR_FOG;

                psp_gfx_dl_get_fog_projection(ctx->fogProjection, &fogProjection);
                psp_gfx_dl_resolve_fog_values(ctx, wantFog, &fogProjection, fogColor, &fogStart, &fogEnd);
                state.pretransformed = 0;
                state.depthTest = (ctx->geometryMode & G_ZBUFFER) != 0;
                state.depthWrite = (ctx->otherModeL & Z_UPD) != 0;
                state.fog = wantFog && ctx->fogMul != 0 && fogEnd > fogStart;
                state.fogColor = fogColor;
                state.fogStart = fogStart;
                state.fogEnd = fogEnd;
            }
            state.projectionMatrix = &ctx->projection[0][0];
            state.projectionSerial = ctx->projectionSerial;
            state.viewport = viewport;
            psp_gfx_dl_apply_rsp_viewport(ctx, &state);
            cullFront = (ctx->geometryMode & G_CULL_FRONT) != 0;
            cullBack = (ctx->geometryMode & G_CULL_BACK) != 0;
            meshColor = (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA ||
                         ctx->combineMode == PSP_GFX_DL_COMBINE_PRIMITIVE)
                            ? psp_gfx_dl_primitive_color(ctx)
                            : 0xFFFFFFFFU;

            if (PspGfxBackendGu_BeginMeshDraw(&state, &ctx->alignedMatrices.modelview.m[0][0],
                                              cullFront, cullBack, NULL)) {
                u32 pass;

                PspGfxGuDevice_SetFarClip(state.projectionMatrix, 1);
                for (pass = 0; pass < 2; pass++) {
                    u32 cnt = pass == 0 ? count1 : count2;
                    const u16* ptr = pass == 0 ? geIdx : (geIdx + count1);

                    if (!cnt) continue;
                    psp_bolse_ground_load_tex(ctx, (int) pass, pool->sourceDl, depth);
                    psp_gfx_dl_resolve_effective_material_state(ctx);
                    psp_gfx_dl_update_texture_uv_coefficients(ctx);
                    if (!PspGfxTextureHandle_IsValid(ctx->effectiveMaterial.texture)) continue;
                    state.texture = ctx->effectiveMaterial.texture;
                    state.textureEnv = ctx->effectiveMaterial.classification.textureEnv;
                    state.textureEnvColor = ctx->effectiveMaterial.textureEnvColor;
                    state.wrapS = ctx->effectiveMaterial.wrapS;
                    state.wrapT = ctx->effectiveMaterial.wrapT;
                    state.alphaTest = ctx->effectiveMaterial.classification.alphaTest;
                    state.blend = ctx->effectiveMaterial.classification.blend;
                    state.premultiplied = ctx->effectiveMaterial.classification.premultiplied;
                    state.pointFilter = ctx->effectiveMaterial.classification.pointFilter;
                    uv = (PspGfxGuMeshUv) {
                        ctx->textureUvMulS, ctx->textureUvMulT, ctx->textureUvAddS, ctx->textureUvAddT,
                    };
                    PspGfxBackendGu_DrawMeshSpan(pool->vertices, ptr, cnt,
                                                 GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_INDEX_16BIT | GU_TRANSFORM_3D,
                                                 &state, &uv, 1, meshColor);
                }
                PspGfxGuDevice_SetFarClip(state.projectionMatrix, 0);
            }
            psp_gfx_dl_mark_effective_material_dirty(ctx);
            ctx->effectiveDepth.dirty = 1;
        }
    }

    if (fbCount) {
        float savedRow3[4];
        u32 c;
        int curTex = -1;

        for (c = 0; c < 4; c++) savedRow3[c] = ctx->modelview[3][c];
        for (i = 0; i < fbCount; i++) {
            u32 t = fallbacks[i];
            int texId = pool->tileTex[t];
            float tx = pool->tileX[t];
            float tz = pool->tileZ[t];

            if (texId != curTex) {
                Gfx load[8];
                Gfx* dst = load;
                if (texId) {
                    gDPLoadTileTexture(dst++, aBoGroundTex2, G_IM_FMT_RGBA, G_IM_SIZ_16b, 32, 32);
                } else {
                    gDPLoadTileTexture(dst++, aBoGroundTex1, G_IM_FMT_RGBA, G_IM_SIZ_16b, 32, 32);
                }
                dst->words.w0 = ((u32) G_ENDDL) << 24;
                dst->words.w1 = 0;
                psp_gfx_dl_run_internal(ctx, load, depth + 1);
                curTex = texId;
            }
            for (c = 0; c < 4; c++) {
                ctx->modelview[3][c] = savedRow3[c] + tx * ctx->modelview[0][c] + tz * ctx->modelview[2][c];
            }
            ctx->alignedMatricesValid = 0;
            psp_gfx_dl_run_internal(ctx, pool->sourceDl, depth + 1);
        }
        for (c = 0; c < 4; c++) ctx->modelview[3][c] = savedRow3[c];
        ctx->alignedMatricesValid = 0;
    }
    ctx->stats.commandCount += PSP_BOLSE_GROUND_TILES * 6;
}

static __attribute__((noinline)) const Gfx* psp_bolse_noop_dispatch(PspGfxDlContext* ctx, const Gfx* cmd,
                                                                    const Gfx* pc, unsigned depth) {
    if (cmd->words.w0 == PSP_BOLSE_ARC_BIND) {
        if (psp_bolse_arc_render(ctx, (const PspBolseArcPool*) cmd->words.w1, depth)) {
            return pc + 1;
        }
        return pc;
    }
    if (cmd->words.w0 == PSP_BOLSE_GROUND_DRAW) {
        psp_bolse_ground_render(ctx, (const PspBolseGroundPool*) cmd->words.w1, depth);
        return pc;
    }
    return pc;
}

typedef struct {
    int valid;
    int capturing;
    int overflowValid;
    u32 epoch;
    u32 generation;
    u32 texEpoch;
    int widescreen;
    int quality;
    const Gfx* startPc;
    const Gfx* endPc;
    u32 startCommands;
    u32 replayCommands;
    u32 overflowEpoch;
    u32 overflowGeneration;
} PspHudSublistState;

static PspHudSublistState sHudSublistState;
static u32 sInvDoneEpoch;
static u32 sInvDoneGen;
static int sInvDoneValid;

static __attribute__((noinline)) int psp_hud_skip_invalidate_rgba16(void) {
    u32 epoch, gen;

    if (sInvDoneValid && PspFrameInterpolation_GetPresentationStamp(&epoch, &gen) &&
        epoch == sInvDoneEpoch && gen == sInvDoneGen) {
        return 1;
    }
    return 0;
}

static __attribute__((noinline)) void psp_hud_sublist_reset_frame(void) {
    u32 epoch, gen;

    if (sHudSublistState.capturing) {
        PspGfxBackendGu_AbortHudSublist();
        sHudSublistState.capturing = 0;
        sHudSublistState.valid = 0;
    }
    if (PspFrameInterpolation_GetPresentationStamp(&epoch, &gen)) {
        sInvDoneEpoch = epoch;
        sInvDoneGen = gen;
        sInvDoneValid = 1;
    } else {
        sInvDoneValid = 0;
    }
}

static __attribute__((noinline)) const Gfx* psp_hud_sublist_begin(PspGfxDlContext* ctx, const Gfx* pc,
                                                                  unsigned depth) {
    u32 epoch, generation, texEpoch;
    int widescreen, quality;

    if (depth != 0 || !PspGfxBackend_IsGu() || sHudSublistState.capturing) {
        return pc;
    }
    if (!PspFrameInterpolation_GetPresentationStamp(&epoch, &generation)) {
        sHudSublistState.valid = 0;
        return pc;
    }
    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    runs_finish(ctx, pc - 1);
    texEpoch = PspGfxGuTexture_GetEvictEpoch();
    widescreen = PspDisplay_IsWidescreen();
    quality = (int) PspSettings_GetActiveGraphicsQuality();
    if (sHudSublistState.valid && sHudSublistState.epoch == epoch &&
        sHudSublistState.generation == generation && sHudSublistState.texEpoch == texEpoch &&
        sHudSublistState.widescreen == widescreen && sHudSublistState.quality == quality &&
        sHudSublistState.startPc == pc) {
        PspGfxBackendGu_ReplayHudSublist();
#if PROFILE_CENSUS
        if (ctx->censusSawClippedQuadrant) ctx->censusQuadrantHudReplays++;
#endif
        ctx->hudWidgetActive = 0;
        ctx->hudCanvasScaleX = 1.0f;
        ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_AUTO;
        ctx->viewportPolicy = PSP_GFX_VIEWPORT_AUTO;
        ctx->stats.commandCount += sHudSublistState.replayCommands;
        return sHudSublistState.endPc;
    }
    sHudSublistState.valid = 0;
    if (sHudSublistState.overflowValid && sHudSublistState.overflowEpoch == epoch &&
        sHudSublistState.overflowGeneration == generation) {
        return pc;
    }
    sHudSublistState.overflowValid = 0;
    if (PspGfxBackendGu_BeginHudSublist()) {
        sHudSublistState.capturing = 1;
        sHudSublistState.epoch = epoch;
        sHudSublistState.generation = generation;
        sHudSublistState.texEpoch = texEpoch;
        sHudSublistState.widescreen = widescreen;
        sHudSublistState.quality = quality;
        sHudSublistState.startPc = pc;
        sHudSublistState.startCommands = ctx->stats.commandCount;
    }
    return pc;
}

static __attribute__((noinline)) const Gfx* psp_hud_sublist_end(PspGfxDlContext* ctx, const Gfx* pc,
                                                                unsigned depth) {
    if (depth != 0 || !sHudSublistState.capturing) {
        return pc;
    }
    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    sHudSublistState.capturing = 0;
    if (PspGfxBackendGu_EndHudSublist()) {
        if (sHudSublistState.texEpoch == PspGfxGuTexture_GetEvictEpoch()) {
            sHudSublistState.endPc = pc;
            sHudSublistState.replayCommands = ctx->stats.commandCount - sHudSublistState.startCommands;
            sHudSublistState.valid = 1;
        }
        return pc;
    }
    // Overflow spilled cleanly to direct rendering mid-HUD
    sHudSublistState.valid = 0;
    sHudSublistState.overflowValid = 1;
    sHudSublistState.overflowEpoch = sHudSublistState.epoch;
    sHudSublistState.overflowGeneration = sHudSublistState.generation;
    return pc;
}
