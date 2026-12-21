extern Gfx aBlueMarineBubbleDL[];

static void fx_commands(PspGfxDlContext* ctx, const Gfx* record, u32 depth, int draw) {
    Gfx commands[16], *out = commands;
    int bubble = (record->words.w0 & PSP_EFFECT_SUB_MASK) == FX_BUBBLE;
    Gfx* mesh = bubble ? aBlueMarineBubbleDL : aPlFireSmokeFrame14DL;
    if (bubble) gSPDisplayList(out++, gRcpSetupDLs[SETUPDL_67]);
    PSP_RENDERER_DL_MTXF(out++, (const Mtx*)record->words.w1, G_MTX_LOAD | G_MTX_MODELVIEW);
    if (bubble) {
        gDPSetPrimColor(out++, 0, 0, 255, 255, 255, record->words.w0 & 255);
        gDPSetEnvColor(out++, 101, 138, 153, 255);
    } else {
        gDPSetPrimColor(out++, 0, 0, 140, 99, 58, record->words.w0 & 255);
    }
    if (draw) {
        gSPDisplayList(out++, mesh);
        if (bubble) gSPDisplayList(out++, gRcpSetupDLs[SETUPDL_64]);
    } else {
        for (unsigned i = 0; i < 8; i++) *out++ = mesh[i];
    }
    gSPEndDisplayList(out++);
    psp_gfx_dl_run_internal(ctx, commands, depth);
}

static const Gfx* __attribute__((noinline)) fx_triangles(PspGfxDlContext* ctx, const Gfx* first, u32 depth) {
    static const float bounds[2][3] = {{-40,-20,0},{40,40,0}};
    PspGfxDrawState state = {0};
    PspGfxVertexReservation buffer;
    unsigned op = first->words.w0 & PSP_EFFECT_SUB_MASK;
    unsigned n = 0;
    float side;

    if (!psp_effect_batch_eligible(ctx, depth) || (op == FX_SILT &&
        (ctx->otherModeL != (G_RM_ZB_CLD_SURF | G_RM_ZB_CLD_SURF2) ||
         ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA))) goto fallback;
    state.projectionMatrix = &ctx->projection[0][0];
    state.projectionSerial = ctx->projectionSerial;
    state.viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, state.projectionMatrix);
    side = psp_effect_guard_side(state.viewport);
    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    psp_gfx_dl_prepare_batch_matrices(ctx);
    while (n < 64 && (first[n].words.w0 & PSP_EFFECT_SUB_MASK) == op &&
           PspAquasParticles_ValidMatrix(first[n].words.w1)) {
        const Mtx* source = (const Mtx*)first[n].words.w1;
        const Matrix* matrix = (const Matrix*)source;
        Matrix resolved __attribute__((aligned(16)));
        if (PspFrameInterpolation_ResolveMatrix(source, G_MTX_LOAD | G_MTX_MODELVIEW, &resolved)) matrix = &resolved;
        if (!n64psp_aabb_inside_clip_affine_sides(bounds, (const n64psp_mat4f*)matrix,
                &ctx->alignedMatrices.projection, 0.0f, 0.001f, 0.0005f, side)) break;
        if (!n) {
            unsigned cap = 1;
            while (cap < 64 && (first[cap].words.w0 & PSP_EFFECT_SUB_MASK) == op) cap++;
            if (cap < 2 || !PspGfxGuDevice_CanAppendOverlay(cap * 3 * sizeof(PspGfxVertex) + 4096)) goto fallback;
            fx_commands(ctx, first, depth, 0);
            psp_gfx_dl_resolve_effective_material_state(ctx);
            psp_gfx_dl_update_texture_uv_coefficients(ctx);
            state.texture = ctx->effectiveMaterial.texture;
            state.textureEnv = ctx->effectiveMaterial.classification.textureEnv;
            state.wrapS = ctx->effectiveMaterial.wrapS;
            state.wrapT = ctx->effectiveMaterial.wrapT;
            state.alphaTest = ctx->effectiveMaterial.classification.alphaTest;
            state.pointFilter = ctx->effectiveMaterial.classification.pointFilter;
            state.blend = state.depthTest = 1;
            if (!PspGfxTextureHandle_IsValid(state.texture) || state.textureEnv != PSP_GFX_TEX_MODULATE ||
                !PspGfxBackendGu_ReserveVertices(cap * 3, &buffer)) goto fallback;
        }
        for (unsigned j = 0; j < 3; j++) {
            float x = j == 0 ? -40 : j == 1 ? 40 : 0;
            float y = j == 2 ? 40 : -20;
            PspGfxVertex* v = &buffer.vertices[3*n+j];
            v->x = matrix->m[3][0] + x * matrix->m[0][0] + y * matrix->m[1][0];
            v->y = matrix->m[3][1] + x * matrix->m[0][1] + y * matrix->m[1][1];
            v->z = matrix->m[3][2] + x * matrix->m[0][2] + y * matrix->m[1][2];
            v->u = (j == 0 ? -512.0f : j == 1 ? 1536.0f : 512.0f) * ctx->textureUvMulS + ctx->textureUvAddS;
            v->v = (j == 2 ? -512.0f : 1024.0f) * ctx->textureUvMulT + ctx->textureUvAddT;
            v->color = psp_gfx_dl_pack_rgba_u8(ctx->primitiveR, ctx->primitiveG, ctx->primitiveB,
                                               first[n].words.w0 & 255, 0);
        }
        n++;
    }
    if (n) {
        PspGfxBackendGu_DrawReservedTriangles(&buffer, n * 3, &state);
        if (n > 1) fx_commands(ctx, first + n - 1, depth, 0);
        if (op == FX_BUBBLE) psp_gfx_dl_try_rcp_setup(ctx, gRcpSetupDLs[SETUPDL_64], depth + 1);
        ctx->stats.commandCount += n;
        return first + n;
    }
fallback:
    fx_commands(ctx, first, depth, 1);
    return first + 1;
}
