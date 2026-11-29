#include "build/experiments/native-bolse/gen/ground.inc.c"

extern Gfx aCoGroundOnRailsDL[];
extern Vtx ast_corneria_seg6_vtx_1B660[];
extern u16 aCoGroundGrassTex[], aCoGroundRockTex[];

static const Gfx* World_RenderGround(PspGfxDlContext* ctx, const Gfx* next) {
    PspGfxDrawState state = {0};
    PspGfxGuMeshUv uv;
    PspGfxDlFogProjection fogProjection;
    const PspGfxGuMeshLighting* lighting;
    float fogColor[4], fogStart, fogEnd;
    unsigned cell, first = 0, count = 0;
    u32 required = G_SHADE | G_CULL_BACK | G_FOG | G_LIGHTING | G_SHADING_SMOOTH;

    if (!ctx->worldRegion || (next->words.w0 >> 24) != (u8) G_DL ||
        (const Gfx*) next->words.w1 != aCoGroundOnRailsDL || !ctx->hasProjection ||
        (ctx->textureImage != aCoGroundGrassTex && ctx->textureImage != aCoGroundRockTex) ||
        (ctx->geometryMode & (required | G_CULL_FRONT | G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR)) != required ||
        ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA ||
        !ctx->textureEnabled || ctx->textureWidth != 32 || ctx->textureHeight != 32 ||
        psp_gfx_dl_blend_enabled(ctx) || psp_gfx_dl_depth_bias_enabled(ctx)) return next;

    psp_gfx_dl_prepare_batch_matrices(ctx);
    psp_gfx_dl_prepare_effective_lights(ctx);
    lighting = psp_gfx_dl_retained_lighting(ctx, 0);
    if (!lighting || !PspGfxBackendGu_BeginStaticMesh(256)) return next;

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

    for (cell = 0; cell < 256; cell++) {
        const PspGfxGuLitVertex* vertex = sCorneriaGroundVertices + cell * 4;
        const float bounds[2][3] = {{vertex[0].x, -0.01f, vertex[0].z},
                                    {vertex[3].x, 0.01f, vertex[3].z}};
        const float (*mv)[4] = ctx->alignedMatrices.modelview.m;
        const float (*pr)[4] = ctx->alignedMatrices.projection.m;
        u8 shared = 0xff;
        unsigned corner;
        for (corner = 0; corner < 4; corner++) {
            float x = vertex[corner].x, z = vertex[corner].z;
            float vx = mv[0][0] * x + mv[2][0] * z + mv[3][0];
            float vy = mv[0][1] * x + mv[2][1] * z + mv[3][1];
            float vz = mv[0][2] * x + mv[2][2] * z + mv[3][2];
            float vw = mv[0][3] * x + mv[2][3] * z + mv[3][3];
            float cx = pr[0][0] * vx + pr[1][0] * vy + pr[2][0] * vz + pr[3][0] * vw;
            float cy = pr[0][1] * vx + pr[1][1] * vy + pr[2][1] * vz + pr[3][1] * vw;
            float cz = pr[0][2] * vx + pr[1][2] * vy + pr[2][2] * vz + pr[3][2] * vw;
            float cw = pr[0][3] * vx + pr[1][3] * vy + pr[2][3] * vz + pr[3][3] * vw;
            shared &= psp_gfx_dl_clip_code(cx, cy, cz, cw);
        }
        if (shared) {
            if (count) {
                PspGfxBackendGu_DrawMesh(sCorneriaGroundVertices, sCorneriaGroundIndices + first * 6,
                    count * 6, &state, &ctx->alignedMatrices.modelview.m[0][0], 0, 1, lighting, &uv);
                count = 0;
            }
            continue;
        }
        int inside = n64psp_aabb_inside_clip_affine(bounds, &ctx->alignedMatrices.modelview,
                                                    &ctx->alignedMatrices.projection, 0.0f, 0.001f, 0.0005f);
        if (inside) {
            if (!count) first = cell;
            count++;
            continue;
        }
        if (count) {
            PspGfxBackendGu_DrawMesh(sCorneriaGroundVertices, sCorneriaGroundIndices + first * 6,
                count * 6, &state, &ctx->alignedMatrices.modelview.m[0][0], 0, 1, lighting, &uv);
            count = 0;
        }
        psp_gfx_dl_load_vertices(ctx, sCorneriaGroundFallback + cell * 4, 4, 0);
        psp_gfx_dl_emit_tri(ctx, 0, 2, 3);
        psp_gfx_dl_emit_tri(ctx, 0, 3, 1);
        psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    }
    if (count) {
        PspGfxBackendGu_DrawMesh(sCorneriaGroundVertices, sCorneriaGroundIndices + first * 6,
            count * 6, &state, &ctx->alignedMatrices.modelview.m[0][0], 0, 1, lighting, &uv);
    }
    psp_gfx_dl_load_vertices(ctx, ast_corneria_seg6_vtx_1B660, 6, 0);
    gWorldStats.sceneryObjects++;
    gWorldStats.sceneryCandidates++;
    return next + 1;
}
