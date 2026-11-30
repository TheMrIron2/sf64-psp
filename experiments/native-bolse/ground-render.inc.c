extern Gfx aCoGroundOnRailsDL[];
extern Vtx ast_corneria_seg6_vtx_1B660[];
extern u16 aCoGroundGrassTex[], aCoGroundRockTex[];

static const Gfx* World_RenderGround(PspGfxDlContext* ctx, const Gfx* next) {
    const PspGfxGuLitVertex* vertices = World_Resource(WORLD_GROUND_VERTICES);
    const u16* indices = World_Resource(WORLD_GROUND_INDICES);
    const Vtx* fallback = World_Resource(WORLD_GROUND_FALLBACK);
    PspGfxDrawState state = {0};
    PspGfxGuMeshUv uv;
    PspGfxDlFogProjection fogProjection;
    const PspGfxGuMeshLighting* lighting;
    float fogColor[4], fogStart, fogEnd;
    unsigned row, first = 0, count = 0;
    int software = 0, guardBand;
    u8 classes[16];
    unsigned clipped = 0;
    float xStep[4], zStep[4], origin[4];
    u32 required = G_SHADE | G_CULL_BACK | G_FOG | G_LIGHTING | G_SHADING_SMOOTH;

    if (!vertices || !ctx->worldRegion || (next->words.w0 >> 24) != (u8) G_DL ||
        (const Gfx*) next->words.w1 != aCoGroundOnRailsDL || !ctx->hasProjection ||
        (ctx->textureImage != aCoGroundGrassTex && ctx->textureImage != aCoGroundRockTex) ||
        (ctx->geometryMode & (required | G_CULL_FRONT | G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR)) != required ||
        ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA ||
        !ctx->textureEnabled || ctx->textureWidth != 32 || ctx->textureHeight != 32 ||
        psp_gfx_dl_blend_enabled(ctx) || psp_gfx_dl_depth_bias_enabled(ctx)) return next;

    psp_gfx_dl_prepare_batch_matrices(ctx);
    psp_gfx_dl_prepare_effective_lights(ctx);
    lighting = psp_gfx_dl_retained_lighting(ctx, 0);
    if (!lighting || !PspGfxBackendGu_BeginStaticMesh(16)) return next;

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    psp_gfx_dl_resolve_effective_material_state(ctx);
    if (!PspGfxTextureHandle_IsValid(ctx->effectiveMaterial.texture)) return next;
    psp_gfx_dl_resolve_effective_depth_state(ctx);
    psp_gfx_dl_update_texture_uv_coefficients(ctx);
    psp_gfx_dl_get_fog_projection(ctx->fogProjection, &fogProjection);
    psp_gfx_dl_resolve_fog_values(ctx, (ctx->otherModeL >> 30) == G_BL_CLR_FOG,
                                  &fogProjection, fogColor, &fogStart, &fogEnd);

    state.texture = ctx->effectiveMaterial.texture;
    state.textureEnv = ctx->effectiveMaterial.classification.textureEnv;
    state.textureEnvColor = ctx->effectiveMaterial.textureEnvColor;
    state.wrapS = ctx->effectiveMaterial.wrapS;
    state.wrapT = ctx->effectiveMaterial.wrapT;
    state.alphaTest = ctx->effectiveMaterial.classification.alphaTest;
    state.blend = ctx->effectiveMaterial.classification.blend;
    state.premultiplied = ctx->effectiveMaterial.classification.premultiplied;
    state.depthTest = ctx->effectiveDepth.depthTest;
    state.depthWrite = ctx->effectiveDepth.depthWrite;
    state.pointFilter = ctx->effectiveMaterial.classification.pointFilter;
    state.fog = ctx->fogMul != 0 && (ctx->otherModeL >> 30) == G_BL_CLR_FOG && fogEnd > fogStart;
    state.fogColor = fogColor;
    state.fogStart = fogStart;
    state.fogEnd = fogEnd;
    state.projectionMatrix = &ctx->projection[0][0];
    state.projectionSerial = ctx->projectionSerial;
    state.viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, state.projectionMatrix);
    psp_gfx_dl_apply_rsp_viewport(ctx, &state);
    uv = (PspGfxGuMeshUv) {ctx->textureUvMulS, ctx->textureUvMulT, ctx->textureUvAddS, ctx->textureUvAddT};

    guardBand = !psp_gfx_dl_has_subviewport(ctx) && ctx->hudCanvasScaleX == 1.0f &&
        PspGfxBackendGu_MeshSideClipSupported(state.viewport);
    for (row = 0; row < 4; row++) {
        const float (*mv)[4] = ctx->alignedMatrices.modelview.m;
        const float (*pr)[4] = ctx->alignedMatrices.projection.m;
        xStep[row] = mv[0][0] * pr[0][row] + mv[0][1] * pr[1][row] +
                     mv[0][2] * pr[2][row] + mv[0][3] * pr[3][row];
        zStep[row] = mv[2][0] * pr[0][row] + mv[2][1] * pr[1][row] +
                     mv[2][2] * pr[2][row] + mv[2][3] * pr[3][row];
        origin[row] = mv[3][0] * pr[0][row] + mv[3][1] * pr[1][row] +
                      mv[3][2] * pr[2][row] + mv[3][3] * pr[3][row];
    }

    for (row = 0; row < 16; row++) {
        float z0 = -6000.0f + row * 750.0f, z1 = z0 + 750.0f;
        u8 shared = 0xff;
        int inside = 1;
        unsigned corner;
        for (corner = 0; corner < 4; corner++) {
            float x = (corner & 1) ? 4000.0f : -4000.0f;
            float z = (corner & 2) ? z1 : z0;
            float cx = origin[0] + x * xStep[0] + z * zStep[0];
            float cy = origin[1] + x * xStep[1] + z * zStep[1];
            float cz = origin[2] + x * xStep[2] + z * zStep[2];
            float cw = origin[3] + x * xStep[3] + z * zStep[3];
            float margin = cw * 0.0005f;
            float side = cw * (guardBand ? 4.0f : 1.0f);
            shared &= psp_gfx_dl_clip_code(cx, cy, cz, cw);
            if (!(cw > 0.001f && cx > -side + margin && cx < side - margin &&
                  cy > -side + margin && cy < side - margin &&
                  cz > -cw + margin && cz < cw - margin)) inside = 0;
        }
        classes[row] = shared ? 0 : inside ? 1 : 2;
        if (classes[row] == 2) clipped++;
    }
    if (clipped >= 8) return next;

    for (row = 0; row < 16; row++) {
        if (classes[row] != 1) {
            if (count) {
                PspGfxBackendGu_DrawMesh(vertices, indices + first * 96,
                    count * 96, &state, &ctx->alignedMatrices.modelview.m[0][0], 0, 1, lighting, &uv);
                count = 0;
            }
            if (classes[row] == 2) {
                psp_gfx_dl_load_vertices(ctx, fallback + row * 4, 4, 0);
                psp_gfx_dl_emit_tri(ctx, 0, 2, 3);
                psp_gfx_dl_emit_tri(ctx, 0, 3, 1);
                software = 1;
            }
            continue;
        }
        if (software) {
            psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
            software = 0;
        }
        if (!count) first = row;
        count++;
    }
    if (software) psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    if (count) {
        PspGfxBackendGu_DrawMesh(vertices, indices + first * 96,
            count * 96, &state, &ctx->alignedMatrices.modelview.m[0][0], 0, 1, lighting, &uv);
    }
    psp_gfx_dl_load_vertices(ctx, ast_corneria_seg6_vtx_1B660, 6, 0);
    gWorldStats.groundNative++;
    gWorldStats.groundSoftware += clipped;
    return next + 1;
}
