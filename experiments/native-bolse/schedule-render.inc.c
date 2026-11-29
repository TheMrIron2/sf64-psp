extern void World_GuLights(const PspGfxGuMeshLighting* lighting);

int World_CorneriaModel(const Gfx* child) {
    int model = World_Model(child);
    return model >= 0 && sWorldMeshInfo[model].outputs ? model : -1;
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
    const WorldDraw* last;
    const PspGfxGuMeshLighting* lighting;
    u32 geometry, projection, fog, fogColor, color;
    unsigned modelview;
    WorldTextureBinding binding;
    int active, setup, filter, fogEnabled;
} WorldRunState;

static void World_ScheduleInfo(const Gfx* cmd) {
    unsigned pool = cmd->words.w1;
    if (pool >= GFX_TASK_POOL_COUNT) return;
    const WorldSchedule* schedule = &gWorldSchedules[pool];
    gWorldStats.schedule = schedule;
    gWorldStats.packUs = schedule->packUs;
    gWorldStats.tick = schedule->tick;
    gWorldStats.candidates += schedule->count;
}

static int World_CorneriaSetup(PspGfxDlContext* ctx) {
    const u32 required = G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH;
    const u32 flags = G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH | G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR;
    const u32 opaque = G_RM_FOG_SHADE_A | G_RM_AA_ZB_OPA_SURF2;
    const u32 edge = G_RM_FOG_SHADE_A | G_RM_AA_ZB_TEX_EDGE2;
    const u32 high = G_AD_PATTERN | G_CD_MAGICSQ | G_CK_NONE | G_TC_FILT | G_TF_BILERP | G_TT_NONE |
                     G_TL_TILE | G_TD_CLAMP | G_TP_PERSP | G_CYC_2CYCLE | G_PM_NPRIMITIVE;
    u32 low = ctx->otherModeL;
    if ((ctx->geometryMode & flags) != required || (ctx->geometryMode & G_CULL_BOTH) == G_CULL_BOTH ||
        (ctx->otherModeH & ~(3u << G_MDSFT_TEXTFILT)) != (high & ~(3u << G_MDSFT_TEXTFILT)) ||
        !ctx->textureEnabled || ctx->textureScaleS != 0xffff || ctx->textureScaleT != 0xffff ||
        ctx->terrainDepthBias) return -1;

    if (low == opaque || low == edge) {
        if (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA) return low == edge ? 57 : 29;
        if (ctx->combineMode == PSP_GFX_DL_COMBINE_DECAL_RGBA) return low == edge ? 60 : 33;
        if (low == opaque && ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA) return 34;
    }
    if (low == (G_RM_PASS | G_RM_AA_ZB_OPA_SURF2) &&
        ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA) return 27;
    return -1;
}

static void World_RestoreTexture(PspGfxDlContext* ctx, const WorldDraw* draw) {
    const WorldMeshInfo* asset = &sWorldMeshInfo[draw->model];
    const Gfx* source = sModels[draw->model].source;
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
    if (state->last) {
        World_RestoreTexture(ctx, state->last);
        state->last = NULL;
    }
    if (state->active) {
        sceGuTexScale(1, 1);
        sceGuColor(0xffffffff);
        World_GuLeave();
        state->active = 0;
    }
}

static void World_DrawMesh(PspGfxDlContext* ctx, WorldRunState* state, const WorldDraw* draw, int setup,
                           const PspGfxGuMeshLighting* lighting, int lightChanged) {
    const WorldModel* model = &sModels[draw->model];
    u32 geometry = ctx->geometryMode;
    int cull = geometry & G_CULL_BOTH;
    int lit = lighting != NULL;
    u32 color = setup == 27 || setup == 34 ? psp_gfx_dl_primitive_color(ctx) : 0xffffffff;
    u32 fog = ((u32)(u16)ctx->fogMul << 16) | (u16)ctx->fogOffset;
    u32 fogColor = GU_RGBA(ctx->fogR, ctx->fogG, ctx->fogB, 255);
    int fogEnabled = (geometry & G_FOG) && setup != 27 && ctx->fogMul;
    int filter = (ctx->otherModeH & (3u << G_MDSFT_TEXTFILT)) == G_TF_POINT ? GU_NEAREST : GU_LINEAR;
    int first = !state->active;
    unsigned j;

    if (first) {
        psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
        World_GuLeave();
        World_SetProjection(ctx);
        sceGuEnable(GU_DEPTH_TEST);
        sceGuDepthMask(GU_FALSE);
        sceGuDisable(GU_BLEND);
        state->binding.material = -1;
    }
    if (first || state->modelview != ctx->modelviewSerial)
        sceGuSetMatrix(GU_MODEL, (const ScePspFMatrix4*)&ctx->alignedMatrices.modelview);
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
    if (first || state->color != color || state->lighting != lighting || lightChanged)
        World_SetTint(color, lit, setup == 27);
    if (first || state->setup != setup) {
        sceGuTexFunc(setup == 33 || setup == 60 ? GU_TFX_REPLACE : GU_TFX_MODULATE,
                     setup == 34 ? GU_TCC_RGB : GU_TCC_RGBA);
        if (setup == 57 || setup == 60) {
            sceGuAlphaFunc(GU_GREATER, 127, 255);
            sceGuEnable(GU_ALPHA_TEST);
        } else {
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
        World_BindSpan(&state->binding, span->material, 0xffffffff);
        World_DrawSpan(span, (const WorldVertex*)(worldData + span->vertices));
    }
    state->last = draw;
    state->active = 1;
    state->geometry = geometry;
    state->setup = setup;
    state->color = color;
    state->lighting = lighting;
    state->filter = filter;
    state->modelview = ctx->modelviewSerial;
    state->projection = ctx->projectionSerial;
    state->fog = fog;
    state->fogColor = fogColor;
    state->fogEnabled = fogEnabled;
}

static void World_ApplyState(PspGfxDlContext* ctx, const Gfx* cmd, const Gfx** lastSetup) {
    switch (cmd->words.w0 >> 24) {
        case (u8)G_DL: {
            const Gfx* setup = (const Gfx*)cmd->words.w1;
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
        const WorldModel* model = &sModels[draw->model];
        const PspGfxGuMeshLighting* lighting = NULL;
        const char* reason;
        int setup;

        for (; pc < draw->call; pc++) World_ApplyState(ctx, pc, &lastSetup);
        pc = draw->call + 1;
        setup = allowed ? World_CorneriaSetup(ctx) : -1;
        if (setup < 0) {
            gWorldStats.rejectedState++;
            reason = "packet-state";
        } else {
            const WorldMeshInfo* asset = &sWorldMeshInfo[draw->model];
            const n64psp_mat4f* mv = &ctx->alignedMatrices.modelview;
            const n64psp_mat4f* pr = &ctx->alignedMatrices.projection;
            int wantsLight = (ctx->geometryMode & G_LIGHTING) && setup != 33 && setup != 34 && setup != 60;
            int clip, lightChanged = 0;
            psp_gfx_dl_prepare_batch_matrices(ctx);
            clip = World_ClassifyMesh(asset, mv, pr, guardBand ? 4.0f : 1.0f);
            if (clip == WORLD_CLIP_OUTSIDE) {
                state.last = draw;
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
            if (clip == WORLD_CLIP_FALLBACK) {
                gWorldStats.rejectedClip++;
                reason = "packet-clip";
            } else if (wantsLight && !lighting) {
                gWorldStats.rejectedLight++;
                reason = "packet-light";
            } else if (!PspGfxBackendGu_BeginStaticMesh(model->count)) {
                gWorldStats.rejectedSpace++;
                reason = "packet-list-space";
            } else {
                if (!state.active) gWorldStats.runs++;
                World_DrawMesh(ctx, &state, draw, setup, lighting, lightChanged);
                if (draw->live) {
                    World_RestoreTexture(ctx, draw);
                    World_RestoreSlots(ctx, draw);
                }
                gWorldStats.nativeMeshes++;
                gWorldStats.nativeBySource[draw->source]++;
                continue;
            }
        }
        World_RunExit(ctx, &state);
        if (gWorldStats.corneriaTrial == WORLD_CORNERIA_LOG)
            World_Fallback(ctx->worldLevel, reason, NULL, model->source, G_DL << 24, (u32)model->source, setup);
        lastSetup = NULL;
        psp_gfx_dl_run_internal(ctx, model->source, depth + 1);
    }
    World_RunExit(ctx, &state);
    return pc;
}
