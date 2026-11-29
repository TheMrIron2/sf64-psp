extern void World_GuSceneryLights(const PspGfxGuMeshLighting* lighting);


static int World_SceneryState(const PspGfxDlContext* ctx) {
    const u32 required = G_ZBUFFER | G_SHADE | G_CULL_BACK | G_FOG | G_LIGHTING | G_SHADING_SMOOTH;
    const u32 forbidden = G_CULL_FRONT | G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR;
    const u32 otherH = G_AD_PATTERN | G_CD_MAGICSQ | G_CK_NONE | G_TC_FILT | G_TF_BILERP | G_TT_NONE |
                       G_TL_TILE | G_TD_CLAMP | G_TP_PERSP | G_CYC_2CYCLE | G_PM_NPRIMITIVE;

    return ctx->hasProjection && !psp_gfx_dl_has_subviewport(ctx) && ctx->hudCanvasScaleX == 1.0f &&
           psp_gfx_dl_resolve_viewport(ctx, NULL, 0, &ctx->projection[0][0]) == PSP_GFX_VIEWPORT_FULL &&
           (ctx->geometryMode & (required | forbidden)) == required &&
           ctx->otherModeL == (G_RM_FOG_SHADE_A | G_RM_AA_ZB_OPA_SURF2) && ctx->otherModeH == otherH &&
           ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA &&
           ctx->textureEnabled && ctx->textureScaleS == 0xffff && ctx->textureScaleT == 0xffff &&
           !ctx->terrainDepthBias;
}

int World_SceneryModel(const Gfx* child) {
    int id = World_Model(child);
    return id >= 0 && sSceneryAssets[id].outputs ? id : -1;
}

static void World_SceneryFallback(const PspGfxDlContext* ctx, const WorldSceneryInstance* inst,
                                  const char* reason) {
    if (gWorldStats.corneriaTrial == WORLD_CORNERIA_LOG)
        World_Fallback(ctx->worldLevel, reason, NULL, sModels[inst->model].source,
                       inst->marker[2].words.w0, inst->marker[2].words.w1, 29);
}

static void World_SceneryRestore(PspGfxDlContext* ctx, const WorldSceneryInstance* instances,
                                 const Matrix* matrices, unsigned count) {
    const WorldSceneryAsset* last = &sSceneryAssets[instances[count - 1].model];
    const Gfx* source = sModels[instances[count - 1].model].source;
    unsigned i;
    u32 live = 0;
    for (i = 0; i < count; i++) live |= sSceneryAssets[instances[i].model].outputs;

    // Restore only the last writer of each slot
    for (i = count; i > 0 && live;) {
        const WorldSceneryAsset* asset = &sSceneryAssets[instances[--i].model];
        u32 mask = live & asset->outputs;
        unsigned slot;
        if (!mask) continue;
        live &= ~mask;
        psp_gfx_dl_handle_mtx_generic(ctx, &matrices[i], G_MTX_LOAD, 1);
        for (slot = 0; mask; ) {
            unsigned first, length;
            slot = __builtin_ctz(mask);
            first = slot;
            do {
                mask &= ~(1u << slot);
                slot++;
            } while (slot < 32 && (mask & (1u << slot)) &&
                     asset->slots[slot] == asset->slots[slot - 1] + 1);
            length = slot - first;
            psp_gfx_dl_load_vertices(ctx, asset->slots[first], length, first);
            gWorldStats.restoredSlots += length;
        }
    }
    if (i + 1 != count) psp_gfx_dl_handle_mtx_generic(ctx, &matrices[count - 1], G_MTX_LOAD, 1);

    psp_gfx_dl_handle_set_texture_image(ctx, source + last->image);
    psp_gfx_dl_handle_set_tile(ctx, source + last->tile);
    psp_gfx_dl_handle_set_tile_size(ctx, source + last->size);
}

static void World_SceneryDraw(PspGfxDlContext* ctx, const PspGfxGuMeshLighting* lighting,
                              const WorldSceneryInstance* instances, const Matrix* matrices, unsigned count) {
    const ScePspFMatrix4 identity = {.x={1,0,0,0},.y={0,1,0,0},.z={0,0,1,0},.w={0,0,0,1}};
    PspGfxDlFogProjection projection;
    float fogColor[4], fogStart, fogEnd;
    int material = -1;
    unsigned i, j;

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    World_GuEnter();
    sceGuSetMatrix(GU_PROJECTION, (const ScePspFMatrix4*) ctx->projection);
    sceGuSetMatrix(GU_VIEW, &identity);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuDepthMask(GU_FALSE);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuEnable(GU_CULL_FACE);
    sceGuFrontFace(GU_CCW);
    sceGuShadeModel(GU_SMOOTH);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexOffset(0, 0);
    sceGuDisable(GU_BLEND);
    sceGuDisable(GU_ALPHA_TEST);
    sceGuEnable(GU_LIGHTING);
    World_GuSceneryLights(lighting);
    sceGuColor(0xffffffff);

    psp_gfx_dl_get_fog_projection(ctx->fogProjection, &projection);
    psp_gfx_dl_resolve_fog_values(ctx, 1, &projection, fogColor, &fogStart, &fogEnd);
    if (fogEnd > fogStart) {
        sceGuFog(fogStart, fogEnd, GU_RGBA(ctx->fogR, ctx->fogG, ctx->fogB, 255));
        sceGuEnable(GU_FOG);
    } else {
        sceGuDisable(GU_FOG);
    }

    for (i = 0; i < count; i++) {
        const WorldModel* model = &sModels[instances[i].model];
        sceGuSetMatrix(GU_MODEL, (const ScePspFMatrix4*) &matrices[i]);
        for (j = 0; j < model->count; j++) {
            const WorldSpan* span = sSpans + model->first + j;
            if (span->material != material) {
                const WorldTexture* tex;
                material = span->material;
                tex = World_BindTexture(material);
                sceGuTexScale((65535.0f / 65536.0f) / tex->width, (65535.0f / 65536.0f) / tex->height);
            }
            sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_NORMAL_8BIT | GU_VERTEX_32BITF |
                          GU_INDEX_16BIT | GU_TRANSFORM_3D, span->count,
                          worldData + span->indices, worldData + span->vertices);
        }
    }
    sceGuTexScale(1, 1);
    sceGuColor(0xffffffff);
    World_GuLeave();
    World_SceneryRestore(ctx, instances, matrices, count);
}

static __attribute__((noinline)) const Gfx* World_RenderScenery(PspGfxDlContext* ctx, const Gfx* cmd,
                                                                 const Gfx* next) {
    const unsigned pool = cmd->words.w1 >> 16;
    const unsigned index = cmd->words.w1 & 0xffff;
    const WorldSceneryPacket* packet;
    const WorldSceneryInstance* first;
    const PspGfxGuMeshLighting* lighting;
    Matrix matrices[16] __attribute__((aligned(16)));
    unsigned count = 0, draws = 0;
    int guardBand;

    if (!ctx->worldRegion || pool >= GFX_TASK_POOL_COUNT) return next;
    packet = &gWorldSceneryPackets[pool];
    if (index == WORLD_SCENERY_INFO) {
        gWorldStats.sceneryPackUs = packet->packUs;
        gWorldStats.sceneryTick = packet->tick;
        gWorldStats.sceneryCandidates = packet->count;
        gWorldStats.scenerySeen = 1;
        return next;
    }
    if ((gWorldStats.corneriaTrial != WORLD_CORNERIA_TRIAL && gWorldStats.corneriaTrial != WORLD_CORNERIA_LOG) ||
        index >= packet->count || packet->instances[index].marker != cmd) return next;
    first = &packet->instances[index];
    if (!World_SceneryState(ctx)) {
        World_SceneryFallback(ctx, first, "scenery-state");
        return next;
    }
    psp_gfx_dl_prepare_effective_lights(ctx);
    lighting = psp_gfx_dl_retained_lighting(ctx, 0);
    if (!lighting) {
        World_SceneryFallback(ctx, first, "scenery-light");
        return next;
    }

    psp_gfx_dl_prepare_batch_matrices(ctx);
    guardBand = PspGfxBackendGu_MeshSideClipSupported(PSP_GFX_VIEWPORT_FULL);
    while (count < ARRAY_COUNT(matrices) && index + count < packet->count) {
        const WorldSceneryInstance* inst = &first[count];
        const n64psp_mat4f* mv = (const n64psp_mat4f*) &matrices[count];
        const float (*bounds)[3] = sSceneryAssets[inst->model].bounds;
        if (inst->marker != cmd + count * 3) break;
        World_ResolveModelview(inst->matrix, &matrices[count]);
        if (!(guardBand ? n64psp_aabb_inside_clip_affine_sides(bounds, mv, &ctx->alignedMatrices.projection,
                                                              1.0f, 0.001f, 0.0005f, 4.0f)
                        : n64psp_aabb_inside_clip_affine(bounds, mv, &ctx->alignedMatrices.projection,
                                                       1.0f, 0.001f, 0.0005f))) {
            if (!count) {
                gWorldStats.sceneryClip++;
                World_SceneryFallback(ctx, inst, "scenery-clip");
            }
            break;
        }
        draws += sModels[inst->model].count;
        count++;
    }
    if (!count) return next;
    if (!PspGfxBackendGu_BeginStaticMesh(draws)) {
        World_SceneryFallback(ctx, first, "scenery-list-space");
        return next;
    }
    World_SceneryDraw(ctx, lighting, first, matrices, count);
    gWorldStats.sceneryRuns++;
    gWorldStats.sceneryObjects += count;
    return cmd + count * 3;
}
