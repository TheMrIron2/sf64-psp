#include "src/psp/gfx/gfx_psp_gu_texture.h"
extern void World_GuLights(const PspGfxGuMeshLighting* lighting);

int World_CorneriaModel(const Gfx* child) {
    int model = World_Model(child);
    const WorldMeshInfo* asset = model >= 0 ? &sWorldMeshInfo[model] : NULL;
    return asset && asset->outputs && (gWorldExpanded || (!asset->expanded && !asset->shared)) ? model : -1;
}

u32 World_ModelWrites(unsigned model) {
    return sWorldMeshInfo[model].outputs;
}

int World_ContinuationWrites(const Gfx* cmd, u32* writes) {
    n64psp_mesh_vertex_effect effect;
    if ((cmd->words.w0 >> 24) == (u8)G_DL) {
        const Gfx* child = (const Gfx*)cmd->words.w1;
        uintptr_t setup = (uintptr_t)child - (uintptr_t)gRcpSetupDLs;
        u32 count, slot;
        int model;
        if ((cmd->words.w0 >> 16) & 255) return 0;
        if (setup < PSP_RETAINED_SETUP_ROWS * sizeof(gRcpSetupDLs[0]) && setup % sizeof(gRcpSetupDLs[0]) == 0) {
            *writes = 0;
            return 1;
        }
        model = World_CorneriaModel(child);
        if (model >= 0) {
            *writes = World_ModelWrites(model);
            return 1;
        }
        slot = PspGfxRetainedSource_Find(child, &count);
        if (slot >= PSP_RETAINED_CACHE_SLOTS) return 0;
        *writes = sRetainedWrites[slot].slots[0];
        return 1;
    }
    if ((cmd->words.w0 >> 24) == (u8)G_VTX &&
        (!PSP_IS_NATIVE_PTR(cmd->words.w1) || (cmd->words.w1 & 7))) return 0;
    if (!n64psp_mesh_command_effect((const n64psp_mesh_command*)cmd, &effect) || effect.reads[0] || effect.reads[1])
        return 0;
    *writes = effect.writes[0];
    return 1;
}

typedef struct {
    WorldDraw last;
    int hasLast;
    const PspGfxGuMeshLighting* lighting;
    u32 geometry, projection, fog, fogColor, color;
    unsigned modelview;
    WorldTextureBinding binding;
    unsigned scrollMaterial;
    int active, setup, filter, fogEnabled, coverage, premultiplied, alphaTest, biased;
} WorldRunState;

static void World_ScheduleInfo(const Gfx* cmd) {
    unsigned pool = cmd->words.w1;
    if (pool >= GFX_TASK_POOL_COUNT) return;
    const WorldSchedule* schedule = &gWorldSchedules[pool];
    gWorldStats.schedule = schedule;
    gWorldStats.packUs = schedule->packUs;
    gWorldStats.tick = schedule->tick;
#ifdef NATIVE_CORNERIA_PROFILE
    World_ProfileSample(schedule->tick);
#endif
    gWorldStats.candidates += schedule->count;
}

static int World_CorneriaSetup(PspGfxDlContext* ctx, int coverage, int automatic) {
    const u32 required = G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH;
    const u32 flags = G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH | G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR;
    const u32 opaque = G_RM_FOG_SHADE_A | G_RM_AA_ZB_OPA_SURF2;
    const u32 edge = G_RM_FOG_SHADE_A | G_RM_AA_ZB_TEX_EDGE2;
    const u32 high = G_AD_PATTERN | G_CD_MAGICSQ | G_CK_NONE | G_TC_FILT | G_TF_BILERP | G_TT_NONE |
                     G_TL_TILE | G_TD_CLAMP | G_TP_PERSP | G_CYC_2CYCLE | G_PM_NPRIMITIVE;
    u32 low = ctx->otherModeL;
    if ((ctx->geometryMode & G_CULL_BOTH) == G_CULL_BOTH || !ctx->textureEnabled ||
        ctx->textureScaleS != 0xffff || ctx->textureScaleT != 0xffff || ctx->terrainDepthBias) return -1;

    if (coverage) {
        const u32 geometry = ctx->geometryMode & (flags | G_LIGHTING | G_FOG);
        const u32 other = ctx->otherModeH & ~(3u << G_MDSFT_TEXTFILT);
        const u32 standard = high & ~(3u << G_MDSFT_TEXTFILT);
        const u32 single = (standard & ~(3u << G_MDSFT_CYCLETYPE)) | G_CYC_1CYCLE;
        if (ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA || !ctx->combineUsesTextureAlpha) return -1;
        if (low == (G_RM_ZB_CLD_SURF | G_RM_ZB_CLD_SURF2) && geometry == G_ZBUFFER && other == single)
            return 64;
        if (low == (G_RM_FOG_SHADE_A | G_RM_ZB_CLD_SURF2) && geometry == (required | G_FOG) && other == standard)
            return 66;
        return -1;
    }
    if ((ctx->geometryMode & (flags | G_FOG | G_LIGHTING)) == (required | G_FOG) &&
        (ctx->otherModeH & ~(3u << G_MDSFT_TEXTFILT)) == (high & ~(3u << G_MDSFT_TEXTFILT)) &&
        low == (G_RM_FOG_SHADE_A | G_RM_AA_ZB_XLU_SURF2) &&
        ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA && ctx->combineUsesTextureAlpha) return 47;
    if (automatic && !(ctx->geometryMode & G_LIGHTING) && ctx->combineMode != PSP_GFX_DL_COMBINE_DECAL_RGBA &&
        ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA) return -1;
    if ((ctx->geometryMode & flags) != required ||
        (ctx->otherModeH & ~(3u << G_MDSFT_TEXTFILT)) != (high & ~(3u << G_MDSFT_TEXTFILT))) return -1;

    if (low == opaque || low == edge) {
        if (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA) return low == edge ? 57 : 29;
        if (ctx->combineMode == PSP_GFX_DL_COMBINE_DECAL_RGBA) return low == edge ? 60 : 33;
        if (low == opaque && ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA) return 34;
    }
    if ((ctx->geometryMode & (G_LIGHTING | G_FOG)) == G_LIGHTING &&
        low == (G_RM_PASS | G_RM_AA_ZB_XLU_SURF2) &&
        ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA && ctx->combineUsesTextureAlpha) return 46;
    if (low == (G_RM_PASS | G_RM_AA_ZB_OPA_SURF2) &&
        ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA) return 27;
    return -1;
}

enum { WORLD_SETUP_GLOW = 100, WORLD_SETUP_GLOW_EDGE, WORLD_SETUP_ARC, WORLD_SETUP_SHADOW, WORLD_SETUP_LASER };

static int World_SharedSetup(const PspGfxDlContext* ctx, unsigned shared) {
    const u32 shaded = G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH;
    const u32 cloud = G_RM_ZB_CLD_SURF | G_RM_ZB_CLD_SURF2;
    const u32 fogCloud = G_RM_FOG_SHADE_A | G_RM_ZB_CLD_SURF2;
    const u32 standard = G_AD_PATTERN | G_CD_MAGICSQ | G_CK_NONE | G_TC_FILT | G_TT_NONE |
                         G_TL_TILE | G_TD_CLAMP | G_TP_PERSP | G_PM_NPRIMITIVE;
    u32 geometry = ctx->geometryMode & ~G_CULL_BOTH;
    u32 high = ctx->otherModeH & ~(3u << G_MDSFT_TEXTFILT);
    u32 low = ctx->otherModeL;

    if (!ctx->textureEnabled || ctx->terrainDepthBias || (ctx->geometryMode & G_CULL_BOTH) == G_CULL_BOTH)
        return -1;
    if (shared == WORLD_SHARED_PALETTE) {
        if (high != (standard | G_CYC_2CYCLE) || ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA ||
            (geometry & ~(G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR)) != (shaded | G_FOG | G_LIGHTING)) return -1;
        if (!(geometry & G_TEXTURE_GEN) && (ctx->textureScaleS != 0xffff || ctx->textureScaleT != 0xffff)) return -1;
        if (low == (G_RM_FOG_SHADE_A | G_RM_AA_ZB_OPA_SURF2)) return 29;
        if (low == (G_RM_FOG_SHADE_A | G_RM_AA_ZB_TEX_EDGE2)) return 57;
        return -1;
    }
    if (ctx->textureScaleS != 0xffff || ctx->textureScaleT != 0xffff) return -1;
    if (shared == WORLD_SHARED_SHADOW && high == (standard | G_CYC_2CYCLE) && low == fogCloud &&
        geometry == (shaded | G_FOG) && ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA &&
        ctx->combineUsesTextureAlpha) return WORLD_SETUP_SHADOW;
    if (high != (standard | G_CYC_1CYCLE)) return -1;
    if (shared == WORLD_SHARED_ARC && low == cloud && geometry == G_ZBUFFER &&
        ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA && ctx->combineUsesTextureAlpha)
        return WORLD_SETUP_ARC;
    if (shared == WORLD_SHARED_GLOW && geometry == shaded &&
        ctx->combineMode == PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND && ctx->combineUsesTextureAlpha) {
        if (low == cloud) return WORLD_SETUP_GLOW;
        if (low == (G_RM_AA_ZB_XLU_SURF | G_RM_AA_ZB_XLU_SURF2)) return WORLD_SETUP_GLOW_EDGE;
    }
    if (shared == WORLD_SHARED_LASER && low == (G_RM_AA_ZB_OPA_SURF | G_RM_AA_ZB_OPA_SURF2) &&
        geometry == shaded && ctx->combineMode == PSP_GFX_DL_COMBINE_DECAL_RGB && !ctx->combineUsesTextureAlpha)
        return WORLD_SETUP_LASER;
    return -1;
}

static int World_SelectSetup(PspGfxDlContext* ctx, const WorldMeshInfo* asset) {
    return asset->shared ? World_SharedSetup(ctx, asset->shared) :
        World_CorneriaSetup(ctx, asset->coverage, asset->automatic);
}

static void World_RestoreTexture(PspGfxDlContext* ctx, const WorldDraw* draw) {
    const WorldMeshInfo* asset = &sWorldMeshInfo[draw->model];
    const Gfx* source = sModels[draw->model].source;
    if (asset->inherited) return;
    if (asset->palette) ctx->texturePalette = asset->palette;
    psp_gfx_dl_handle_set_texture_image(ctx, source + asset->image);
    psp_gfx_dl_handle_set_tile(ctx, source + asset->tile);
    psp_gfx_dl_handle_set_tile_size(ctx, source + asset->size);
}

static void World_RestoreSlots(PspGfxDlContext* ctx, const WorldDraw* draw) {
    const WorldMeshInfo* asset = &sWorldMeshInfo[draw->model];
    u32 mask = draw->live;
    while (mask) {
        unsigned first = __builtin_ctz(mask), slot = first;
        do {
            mask &= ~(1u << slot++);
        } while (slot < 32 && (mask & (1u << slot)) && asset->slots[slot] == asset->slots[slot - 1] + 1);
        psp_gfx_dl_load_vertices(ctx, asset->slots[first], slot - first, first);
        gWorldStats.restoredSlots += slot - first;
    }
}

static void World_RunExit(PspGfxDlContext* ctx, WorldRunState* state) {
    if (state->hasLast) {
        World_RestoreTexture(ctx, &state->last);
        state->hasLast = 0;
    }
    if (state->active) {
        sceGuTexScale(1, 1);
        sceGuTexOffset(0, 0);
        sceGuColor(0xffffffff);
        World_GuLeave();
        state->active = 0;
    }
}

static void World_ApplyCoverage(PspGfxDlContext* ctx, WorldRunState* state, const WorldTexture* texture,
                                int setup) {
    int premultiplied = texture->alpha != WORLD_ALPHA_IA16;
    int alphaTest = texture->alpha == WORLD_ALPHA_IA16 ? 1 :
                    texture->alpha == WORLD_ALPHA_RGBA16 && setup == 66 ? 2 : 0;
    u32 color = psp_gfx_dl_pack_rgba_u8(ctx->primitiveR, ctx->primitiveG, ctx->primitiveB,
                                       ctx->primitiveA, premultiplied);

    if (state->premultiplied != premultiplied) {
        sceGuBlendFunc(GU_ADD, premultiplied ? GU_FIX : GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0xffffff, 0);
        state->premultiplied = premultiplied;
    }
    if (state->alphaTest != alphaTest) {
        if (alphaTest) {
            sceGuAlphaFunc(GU_GREATER, alphaTest == 2 ? 127 : 0, 255);
            sceGuEnable(GU_ALPHA_TEST);
        } else sceGuDisable(GU_ALPHA_TEST);
        state->alphaTest = alphaTest;
    }
    if (state->color != color) {
        sceGuColor(color);
        state->color = color;
    }
}

typedef struct {
    const void* pixels;
    u32 width, height;
    int psm, wrapS, wrapT;
    float offsetS, offsetT;
} WorldBoundTexture;

static int World_ResolveInherited(PspGfxDlContext* ctx, WorldBoundTexture* texture, int setup) {
    PspGfxTextureWrap wrapS, wrapT;

    if ((setup != 29 && setup != 33 && setup != 57 && setup != 60) ||
        ctx->textureFormat != G_IM_FMT_RGBA || ctx->textureSize != G_IM_SIZ_16b ||
        !ctx->effectiveMaterial.valid || ctx->effectiveMaterial.dirty || ctx->effectiveMaterial.classification.premultiplied ||
        ctx->textureMirrorFallback || !PspGfxGuTexture_Resolve(ctx->texture, &texture->pixels,
        &texture->width, &texture->height, &texture->psm)) return 0;
    wrapS = psp_gfx_dl_texture_material_wrap(ctx, ctx->textureCms, ctx->textureMaskS);
    wrapT = psp_gfx_dl_texture_material_wrap(ctx, ctx->textureCmt, ctx->textureMaskT);
    if (wrapS == PSP_GFX_WRAP_MIRROR || wrapT == PSP_GFX_WRAP_MIRROR) return 0;
    texture->wrapS = wrapS == PSP_GFX_WRAP_CLAMP ? GU_CLAMP : GU_REPEAT;
    texture->wrapT = wrapT == PSP_GFX_WRAP_CLAMP ? GU_CLAMP : GU_REPEAT;
    psp_gfx_dl_update_texture_uv_coefficients(ctx);
    texture->offsetS = ctx->textureUvAddS;
    texture->offsetT = ctx->textureUvAddT;
    return 1;
}

enum { WORLD_CACHE_SPAN_LIMIT = 16 };

static int World_ResolveCached(PspGfxDlContext* ctx, const WorldModel* model, WorldBoundTexture* bindings) {
    for (unsigned i = 0; i < model->count; i++) {
        int material = sSpans[model->first + i].material;
        if (material >= -1) continue;
        const WorldCacheTexture* source = &sWorldCacheTextures[-material - 2];
        PspGfxTextureRequest request = {
            .pixels = World_TextureBank(source->pixels, source->width, source->height),
            .width = source->width, .height = source->height, .format = PSP_GFX_TEXTURE_RGBA16,
            .mirrorS = source->mirrorS, .mirrorT = source->mirrorT,
        };
        PspGfxTextureResult result = {0};
        WorldBoundTexture* binding = &bindings[i];
        if (!PspGfxBackend_FindTexture(&request, &result)) {
            psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
            if (!PspGfxBackend_CreateTexture(&request, &result)) return 0;
        }
        if (!PspGfxGuTexture_Resolve(result.handle, &binding->pixels,
                                    &binding->width, &binding->height, &binding->psm)) return 0;
        binding->wrapS = source->clampS ? GU_CLAMP : GU_REPEAT;
        binding->wrapT = source->clampT ? GU_CLAMP : GU_REPEAT;
        binding->offsetS = (float)result.uploadX / binding->width;
        binding->offsetT = (float)result.uploadY / binding->height;
    }
    return 1;
}

static void World_BindOrderedTexture(WorldRunState* state, const WorldScrollPhase* scroll,
                                      int material, u32 scale, const WorldBoundTexture* inherited) {
    if (inherited) {
        sceGuTexMode(inherited->psm, 0, 0, 1);
        sceGuTexImage(0, inherited->width, inherited->height, inherited->width, inherited->pixels);
        sceGuTexWrap(inherited->wrapS, inherited->wrapT);
        sceGuTexScale((float)(scale >> 16) / (65536.0f * inherited->width),
                      (float)(scale & 0xffff) / (65536.0f * inherited->height));
        sceGuTexOffset(inherited->offsetS, inherited->offsetT);
        state->binding.material = -1;
        state->scrollMaterial = ~0u;
        gWorldStats.materials++;
        return;
    }
    World_BindSpan(&state->binding, material, scale);
    unsigned slot = sWorldScrollMaterials[material];
    unsigned offsetKey = slot ? (unsigned)material + 1 : 0;
    if (state->scrollMaterial != offsetKey) {
        const WorldTexture* texture = &sTextures[material];
        sceGuTexOffset(slot ? (float)scroll[slot - 1].s / texture->width : 0.0f,
                       slot ? (float)scroll[slot - 1].t / texture->height : 0.0f);
        state->scrollMaterial = offsetKey;
    }
}

static void World_DrawMesh(PspGfxDlContext* ctx, WorldRunState* state, const WorldDraw* draw, int setup,
                           const PspGfxGuMeshLighting* lighting, int lightChanged, const n64psp_mat4f* modelview,
                           WorldVertex* generated, const WorldScrollPhase* scroll,
                           const WorldBoundTexture* inherited, const WorldBoundTexture* bindings) {
    const WorldModel* model = &sModels[draw->model];
    u32 geometry = ctx->geometryMode;
    int cull = geometry & G_CULL_BOTH;
    int lit = lighting != NULL;
    const WorldMeshInfo* asset = &sWorldMeshInfo[draw->model];
    int glow = setup == WORLD_SETUP_GLOW || setup == WORLD_SETUP_GLOW_EDGE;
    int sharedBlend = glow || setup == WORLD_SETUP_SHADOW || setup == WORLD_SETUP_ARC || setup == 46 || setup == 47;
    int coverage = asset->coverage || sharedBlend;
    u32 textureScale = ((u32)ctx->textureScaleS << 16) | ctx->textureScaleT;
    u32 color = setup == 27 || setup == 34 ? psp_gfx_dl_primitive_color(ctx) : 0xffffffff;
    u32 fog = ((u32)(u16)ctx->fogMul << 16) | (u16)ctx->fogOffset;
    u32 fogColor = GU_RGBA(ctx->fogR, ctx->fogG, ctx->fogB, 255);
    int fogEnabled = (geometry & G_FOG) && setup != 27 && ctx->fogMul;
    int filter = (ctx->otherModeH & (3u << G_MDSFT_TEXTFILT)) == G_TF_POINT ? GU_NEAREST : GU_LINEAR;
    int first = !state->active;
    int biased = modelview != &ctx->alignedMatrices.modelview;
    unsigned j;

    if (first) {
        psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
        World_GuLeave();
        World_SetProjection(ctx);
        sceGuEnable(GU_DEPTH_TEST);
        state->binding.material = -1;
        state->scrollMaterial = 0;
    }
    if (first || state->coverage != coverage) {
        sceGuDepthMask(coverage ? GU_TRUE : GU_FALSE);
        if (coverage) sceGuEnable(GU_BLEND);
        else sceGuDisable(GU_BLEND);
        state->premultiplied = -1;
        state->alphaTest = -1;
        state->color = coverage ? ~psp_gfx_dl_primitive_color(ctx) : ~color;
    }
    if (first || state->modelview != ctx->modelviewSerial || state->biased != biased)
        sceGuSetMatrix(GU_MODEL, (const ScePspFMatrix4*)modelview);
    if (first || cull != (state->geometry & G_CULL_BOTH)) {
        if (cull) {
            sceGuEnable(GU_CULL_FACE);
            sceGuFrontFace(cull == G_CULL_FRONT ? GU_CW : GU_CCW);
        } else sceGuDisable(GU_CULL_FACE);
    }
    if (first || state->lighting != lighting) {
        if (lit) sceGuEnable(GU_LIGHTING);
        else sceGuDisable(GU_LIGHTING);
    }
    if (lit && (first || lightChanged || !state->lighting)) World_GuLights(lighting);
    if (!coverage && (first || state->color != color || state->lighting != lighting || lightChanged))
        World_SetTint(color, lit, setup == 27);
    if (sharedBlend) {
        int premultiply = setup == WORLD_SETUP_ARC;
        int alphaTest = setup == WORLD_SETUP_GLOW || setup == WORLD_SETUP_SHADOW;
        u32 prim = psp_gfx_dl_primitive_color(ctx);
        u32 tint = glow ? (prim & 0xff000000) |
            (psp_gfx_dl_environment_color(ctx) & 0xffffff) : prim;
        if (premultiply) tint = psp_gfx_dl_pack_rgba_u8(ctx->primitiveR, ctx->primitiveG, ctx->primitiveB,
                                                        ctx->primitiveA, 1);
        if (first || state->setup != setup) {
            sceGuTexFunc(glow ? GU_TFX_BLEND : GU_TFX_MODULATE, GU_TCC_RGBA);
            sceGuBlendFunc(GU_ADD, premultiply ? GU_FIX : GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0xffffff, 0);
            if (alphaTest) {
                sceGuAlphaFunc(GU_GREATER, 0, 255);
                sceGuEnable(GU_ALPHA_TEST);
            } else sceGuDisable(GU_ALPHA_TEST);
        }
        if (glow) sceGuTexEnvColor(prim & 0xffffff);
        if (setup == 46) World_SetTint(tint, lit, 1);
        else sceGuColor(tint);
        state->alphaTest = alphaTest;
        state->premultiplied = premultiply;
        state->color = tint;
    } else if (first || state->setup != setup) {
        sceGuTexFunc(setup == 33 || setup == 60 || setup == WORLD_SETUP_LASER ? GU_TFX_REPLACE : GU_TFX_MODULATE,
                     (setup == 34 || setup == WORLD_SETUP_LASER) ? GU_TCC_RGB : GU_TCC_RGBA);
        if (!coverage && (setup == 57 || setup == 60)) {
            sceGuAlphaFunc(GU_GREATER, 127, 255);
            sceGuEnable(GU_ALPHA_TEST);
        } else if (!coverage) {
            sceGuDisable(GU_ALPHA_TEST);
        }
    }
    if (first || state->filter != filter) sceGuTexFilter(filter, filter);
    if (first || state->fogEnabled != fogEnabled || state->fog != fog ||
        state->fogColor != fogColor || state->projection != ctx->projectionSerial) {
        PspGfxDlFogProjection projection;
        float rgba[4], start, end;
        if (fogEnabled) {
            psp_gfx_dl_get_fog_projection(ctx->fogProjection, &projection);
            psp_gfx_dl_resolve_fog_values(ctx, 1, &projection, rgba, &start, &end);
            if (end > start) {
                sceGuFog(start, end, fogColor);
                sceGuEnable(GU_FOG);
            } else sceGuDisable(GU_FOG);
        } else sceGuDisable(GU_FOG);
    }
    for (j = 0; j < model->count; j++) {
        const WorldSpan* span = &sSpans[model->first + j];
        int material = (asset->sharedMaterial && setup != WORLD_SETUP_GLOW_EDGE) ? asset->sharedMaterial - 1 : span->material;
        const WorldVertex* vertices = (const WorldVertex*)(worldData + span->vertices);
        if (asset->coverage) World_ApplyCoverage(ctx, state, &sTextures[material], setup);
        World_BindOrderedTexture(state, scroll, material, textureScale,
                                 material < -1 ? &bindings[j] : inherited);
        if (generated) {
            World_GenerateUv(generated, vertices, span->vertexCount, modelview, geometry);
            vertices = generated;
            generated += span->vertexCount;
        }
        World_DrawSpan(span, vertices);
    }
    state->last = *draw;
    state->hasLast = 1;
    state->active = 1;
    state->geometry = geometry;
    state->setup = setup;
    if (!coverage) state->color = color;
    state->coverage = coverage;
    state->lighting = lighting;
    state->filter = filter;
    state->modelview = ctx->modelviewSerial;
    state->biased = biased;
    state->projection = ctx->projectionSerial;
    state->fog = fog;
    state->fogColor = fogColor;
    state->fogEnabled = fogEnabled;
}

static void World_ApplyState(PspGfxDlContext* ctx, const Gfx* cmd, const Gfx** lastSetup) {
#ifdef NATIVE_WORLD_CENSUS
    if (cmd->words.w0 == WORLD_SOURCE_COMMAND) sCensusSource = cmd->words.w1;
#endif
    switch (cmd->words.w0 >> 24) {
        case (u8)G_DL: {
            const Gfx* setup = (const Gfx*)cmd->words.w1;
#ifdef NATIVE_WORLD_CENSUS
            World_CensusPoint(ctx, setup, WC_FOLDED_SETUP);
#endif
            u32 geometry = (ctx->geometryMode & ~setup[1].words.w1) | setup[4].words.w1;
            if (setup != *lastSetup) {
                psp_gfx_dl_handle_texture(ctx, setup + 2);
                psp_gfx_dl_handle_set_combine(ctx, setup + 3);
                psp_gfx_dl_handle_other_mode_l(ctx, setup + 5);
                psp_gfx_dl_handle_other_mode_l(ctx, setup + 6);
                psp_gfx_dl_handle_other_mode_h(ctx, setup + 7);
                *lastSetup = setup;
            }
            if (ctx->geometryMode != geometry) {
                ctx->geometryMode = geometry;
                psp_gfx_dl_mark_effective_state_dirty(ctx);
            }
            break;
        }
        case PSP_GFX_OP_F3D_TEXTURE: psp_gfx_dl_handle_texture(ctx, cmd); *lastSetup = NULL; break;
        case PSP_RENDERER_DL_OP_MTXF: psp_gfx_dl_handle_mtx(ctx, cmd, 1); break;
        case (u8)G_SETGEOMETRYMODE: psp_gfx_dl_handle_geometry_mode(ctx, cmd, 1); break;
        case (u8)G_CLEARGEOMETRYMODE: psp_gfx_dl_handle_geometry_mode(ctx, cmd, 0); break;
        case (u8)G_SETPRIMCOLOR: psp_gfx_dl_handle_set_primitive_color(ctx, cmd); break;
        case (u8)G_SETENVCOLOR: psp_gfx_dl_handle_set_environment_color(ctx, cmd); break;
        case (u8)G_SETFOGCOLOR: psp_gfx_dl_handle_set_fog_color(ctx, cmd); break;
        case (u8)G_SETOTHERMODE_H: psp_gfx_dl_handle_other_mode_h(ctx, cmd); *lastSetup = NULL; break;
        case (u8)G_MOVEMEM: psp_gfx_dl_handle_movemem(ctx, cmd); break;
        case (u8)G_MOVEWORD: psp_gfx_dl_handle_move_word(ctx, cmd); break;
    }
}

enum { WORLD_CLIP_FALLBACK, WORLD_CLIP_INSIDE, WORLD_CLIP_OUTSIDE };

static int World_ClassifyMesh(const WorldMeshInfo* asset, const n64psp_mat4f* mv,
                              const n64psp_mat4f* projection, float side) {
    n64psp_mat4f clip __attribute__((aligned(16)));
    float center[4], wMin;
    int inside = 1;
    unsigned axis, component;

    if (mv->m[0][3] || mv->m[1][3] || mv->m[2][3] || mv->m[3][3] != 1) return WORLD_CLIP_FALLBACK;
    n64psp_mat4f_mul(&clip, projection, mv);
    for (component = 0; component < 4; component++) {
        center[component] = clip.m[3][component] + asset->center[0] * clip.m[0][component] +
            asset->center[1] * clip.m[1][component] + asset->center[2] * clip.m[2][component];
    }
    wMin = center[3] - (__builtin_fabsf(clip.m[0][3]) * asset->extent[0] +
                        __builtin_fabsf(clip.m[1][3]) * asset->extent[1] +
                        __builtin_fabsf(clip.m[2][3]) * asset->extent[2]);
    if (!(wMin > 0.001f)) inside = 0;
    for (component = 0; component < 3; component++) {
        float extent = component == 2 ? 1.0f : side;
        float span = extent - 0.0005f;
        int sign;
        for (sign = -1; sign <= 1; sign += 2) {
            float coord = center[component] * sign;
            float radius = 0.0f;
            for (axis = 0; axis < 3; axis++)
                radius += __builtin_fabsf(clip.m[axis][3] * span + clip.m[axis][component] * sign) *
                    asset->extent[axis];
            if (!(center[3] * span + coord - radius > 0.0f)) inside = 0;

            // Reject only beyond the original N64 plane
            if (center[3] + coord < 0.0f) {
                radius = 0.0f;
                for (axis = 0; axis < 3; axis++)
                    radius += __builtin_fabsf(clip.m[axis][3] + clip.m[axis][component] * sign) *
                        asset->extent[axis];
                if (center[3] + coord + radius < -0.001f) return WORLD_CLIP_OUTSIDE;
            }
        }
    }
    return inside ? WORLD_CLIP_INSIDE : WORLD_CLIP_FALLBACK;
}

static __attribute__((noinline)) const Gfx* World_RenderRun(PspGfxDlContext* ctx, const Gfx* cmd, u32 depth) {
    unsigned pool = cmd->words.w1 >> 16, index = cmd->words.w1 & 0xffff;
    const WorldSchedule* schedule;
    const WorldRun* run;
    const Gfx* pc = cmd;
    const Gfx* lastSetup = NULL;
    WorldRunState state = {0};
    unsigned i;
    int allowed, guardBand;

    if (pool >= GFX_TASK_POOL_COUNT || index >= gWorldSchedules[pool].runCount) return cmd + 1;
    schedule = &gWorldSchedules[pool];
    run = &schedule->runs[index];
    if (run->start != cmd) return cmd + 1;

    allowed = ctx->worldRegion && ctx->hasProjection && !psp_gfx_dl_has_subviewport(ctx) &&
        ctx->hudCanvasScaleX == 1.0f &&
        psp_gfx_dl_resolve_viewport(ctx, NULL, 0, &ctx->projection[0][0]) == PSP_GFX_VIEWPORT_FULL;
    guardBand = allowed && PspGfxBackendGu_MeshSideClipSupported(PSP_GFX_VIEWPORT_FULL);
    if (pc < schedule->draws[run->first].call) {
        World_ApplyState(ctx, &run->head, &lastSetup);
        pc++;
    }
    for (i = 0; i < run->count; i++) {
        const WorldDraw* draw = &schedule->draws[run->first + i];
        WorldDraw alternate;
        const WorldModel* model = &sModels[draw->model];
        const WorldMeshInfo* asset = &sWorldMeshInfo[draw->model];
        const PspGfxGuMeshLighting* lighting = NULL;
        const char* reason;
        int setup;
#ifdef NATIVE_WORLD_CENSUS
        unsigned censusOutcome;
#endif

        for (; pc < draw->call; pc++) World_ApplyState(ctx, pc, &lastSetup);
        pc = draw->call + 1;
#ifdef NATIVE_WORLD_CENSUS
        sCensusSource = draw->source;
#endif
        setup = allowed ? World_SelectSetup(ctx, asset) : -1;
        if (allowed && setup < 0 && sWorldAlternates[draw->model]) {
            alternate = *draw;
            alternate.model = sWorldAlternates[draw->model] - 1;
            const WorldMeshInfo* other = &sWorldMeshInfo[alternate.model];
            setup = World_SelectSetup(ctx, other);
            if (setup >= 0) {
                draw = &alternate;
                asset = other;
                model = &sModels[draw->model];
            }
        }
        if (setup < 0) {
            gWorldStats.rejectedState++;
            reason = "packet-state";
#ifdef NATIVE_WORLD_CENSUS
            censusOutcome = allowed ? WC_MATERIAL : WC_VIEW;
#endif
        } else {
            const n64psp_mat4f* mv = &ctx->alignedMatrices.modelview;
            const n64psp_mat4f* pr = &ctx->alignedMatrices.projection;
            n64psp_mat4f biased __attribute__((aligned(16)));
            int wantsLight = (ctx->geometryMode & G_LIGHTING) && setup != 33 && setup != 34 && setup != 60;
            int clip, lightChanged = 0;
            psp_gfx_dl_prepare_batch_matrices(ctx);
            WorldVertex* generated = NULL;
            WorldBoundTexture inherited, bindings[WORLD_CACHE_SPAN_LIMIT];
            int hasInherited = 0;
            if (asset->inherited) {
                World_RunExit(ctx, &state);
                hasInherited = World_ResolveInherited(ctx, &inherited, setup);
            }
            int texgen = (ctx->geometryMode & (G_LIGHTING | G_TEXTURE_GEN)) == (G_LIGHTING | G_TEXTURE_GEN);
            if (asset->coverage || (asset->shared && psp_gfx_dl_depth_bias_enabled(ctx))) {
                biased = *mv;
                biased.m[3][2] += PSP_GFX_DL_DEPTH_BIAS_VIEW;
                mv = &biased;
            }
            clip = World_ClassifyMesh(asset, mv, pr, guardBand ? 4.0f : 1.0f);
            if (clip == WORLD_CLIP_OUTSIDE) {
                if (asset->palette) ctx->texturePalette = asset->palette;
                state.last = *draw;
                state.hasLast = 1;
#ifdef NATIVE_WORLD_CENSUS
                World_CensusPoint(ctx, model->source, WC_CULLED);
#endif
                if (draw->live) {
                    World_RestoreTexture(ctx, draw);
                    World_RestoreSlots(ctx, draw);
                }
                gWorldStats.culled++;
                continue;
            }
            if (clip == WORLD_CLIP_INSIDE && wantsLight) {
                psp_gfx_dl_prepare_effective_lights(ctx);
                lightChanged = !sPspGfxDlRetainedLightingValid;
                lighting = psp_gfx_dl_retained_lighting(ctx, 0);
            }
            if (asset->inherited && !hasInherited) {
                gWorldStats.rejectedState++;
                reason = "packet-inherited-texture";
#ifdef NATIVE_WORLD_CENSUS
                censusOutcome = WC_TEXTURE;
#endif
            } else if (clip == WORLD_CLIP_FALLBACK) {
                gWorldStats.rejectedClip++;
                reason = "packet-clip";
#ifdef NATIVE_WORLD_CENSUS
                censusOutcome = WC_CLIP;
#endif
            } else if (wantsLight && !lighting) {
                gWorldStats.rejectedLight++;
                reason = "packet-light";
#ifdef NATIVE_WORLD_CENSUS
                censusOutcome = WC_LIGHT;
#endif
            } else if (asset->cached &&
                       (model->count > WORLD_CACHE_SPAN_LIMIT || !World_ResolveCached(ctx, model, bindings))) {
                gWorldStats.rejectedState++;
                reason = "packet-texture-cache";
#ifdef NATIVE_WORLD_CENSUS
                censusOutcome = WC_TEXTURE;
#endif
            } else if (texgen ?
                       !(generated = PspGfxBackendGu_AllocateMeshVertices(sSpans[model->first].vertexCount,
                                                                          model->count, sizeof(*generated))) :
                       !PspGfxBackendGu_BeginStaticMesh(model->count)) {
                gWorldStats.rejectedSpace++;
                reason = "packet-list-space";
#ifdef NATIVE_WORLD_CENSUS
                censusOutcome = WC_SPACE;
#endif
            } else {
#ifdef NATIVE_WORLD_CENSUS
                World_CensusPoint(ctx, model->source, WC_NATIVE);
#endif
                if (!state.active) gWorldStats.runs++;
                if (asset->palette) ctx->texturePalette = asset->palette;
                World_DrawMesh(ctx, &state, draw, setup, lighting, lightChanged, mv, generated,
                               schedule->scroll, hasInherited ? &inherited : NULL, bindings);
                if (draw->live) {
                    World_RestoreTexture(ctx, draw);
                    World_RestoreSlots(ctx, draw);
                }
                gWorldStats.nativeMeshes++;
                gWorldStats.expandedMeshes += asset->expanded && !asset->coverage;
                gWorldStats.coverageMeshes += asset->coverage;
                gWorldStats.nativeBySource[draw->source]++;
                continue;
            }
        }
        World_RunExit(ctx, &state);
        if (gWorldStats.corneriaTrial == WORLD_CORNERIA_LOG)
            World_Fallback(ctx->worldLevel, reason, NULL, model->source, G_DL << 24, (u32)model->source, setup);
        lastSetup = NULL;
#ifdef NATIVE_CORNERIA_PROFILE
        WorldProfileCall call = World_ProfileBegin(ctx, depth);
        unsigned commands = ctx->stats.commandCount;
#endif
#ifdef NATIVE_WORLD_CENSUS
        WorldCensusScope censusScope;
        if (sCensusMode) World_CensusOpen(&censusScope, ctx, model->source, depth, censusOutcome);
#endif
        psp_gfx_dl_run_internal(ctx, model->source, depth + 1);
#ifdef NATIVE_WORLD_CENSUS
        if (sCensusMode) World_CensusClose(&censusScope, depth, 1);
#endif
#ifdef NATIVE_CORNERIA_PROFILE
        World_ProfileEnd(&call, model->source, depth, ctx->stats.commandCount - commands);
#endif
    }
    World_RunExit(ctx, &state);
    return pc;
}
