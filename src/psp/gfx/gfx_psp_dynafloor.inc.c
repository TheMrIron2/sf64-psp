#include <malloc.h>
#include "src/psp/gfx/gfx_psp_dynafloor.h"

static const PspDynaFloorPool* sActiveDynaFloor;
static u16* sDynaFloorIndices;

int PspDynaFloor_Enabled(void) {
    return PspGfxBackend_IsGu() && !PSP_ORIGINAL_FOG &&
           PspSettings_GetConfiguredGeLighting() == PSP_GE_LIGHTING_POWERED;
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
    int fullClass, savedScissor, cullBack;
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
        if (!PspGfxBackendGu_BeginTerrain(&state, lighting, &uv, &savedScissor)) return 0;
        PspGfxBackendGu_DrawTerrainTriangles(pool->vertices, sDynaFloorIndices, PSP_DYNAFLOOR_INDICES,
                                             &ctx->alignedMatrices.modelview.m[0][0], cullBack);
        PspGfxBackendGu_EndTerrain(savedScissor);
        ctx->stats.commandCount += 715;
        return 1;
    }

    indices = PspGfxBackendGu_AllocateMeshVertices(PSP_DYNAFLOOR_INDICES, 2, sizeof(*indices));
    if (!indices) return 0;
    if (!PspGfxBackendGu_BeginTerrain(&state, lighting, &uv, &savedScissor)) return 0;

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
    PspGfxBackendGu_EndTerrain(savedScissor);

    for (i = 0; i < fallbackCount; i++) {
        psp_dynafloor_compat_group(ctx, pool, fallbacks[i].row, fallbacks[i].group);
    }

    ctx->stats.commandCount += 715;
    return 1;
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

static __attribute__((noinline)) void psp_hud_sublist_reset_frame(void) {
    if (sHudSublistState.capturing) {
        PspGfxBackendGu_AbortHudSublist();
        sHudSublistState.capturing = 0;
        sHudSublistState.valid = 0;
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
    texEpoch = PspGfxGuTexture_GetEvictEpoch();
    widescreen = PspDisplay_IsWidescreen();
    quality = (int) PspSettings_GetActiveGraphicsQuality();
    if (sHudSublistState.valid && sHudSublistState.epoch == epoch &&
        sHudSublistState.generation == generation && sHudSublistState.texEpoch == texEpoch &&
        sHudSublistState.widescreen == widescreen && sHudSublistState.quality == quality &&
        sHudSublistState.startPc == pc) {
        PspGfxBackendGu_ReplayHudSublist();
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
