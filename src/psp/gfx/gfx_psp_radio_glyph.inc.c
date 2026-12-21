static void psp_gfx_dl_set_radio_glyph_tile(PspGfxDlContext* ctx, unsigned glyph) {
    psp_gfx_dl_set_texture_image(ctx, gTextCharTextures[glyph / 4], G_IM_FMT_CI, G_IM_SIZ_16b);
    psp_gfx_dl_set_render_tile(ctx, G_IM_FMT_CI, G_IM_SIZ_4b, glyph % 4, G_TX_WRAP, 0, G_TX_WRAP, 0, 0, 0);
    psp_gfx_dl_set_render_tile_size(ctx, 0, 0, 15 << 2, 12 << 2);
}

static __attribute__((noinline)) const Gfx* psp_gfx_dl_submit_radio_glyphs(PspGfxDlContext* ctx, const Gfx* first) {
    const Gfx* record = first;
    unsigned i;
    unsigned count = 1;
    unsigned remaining = PSP_GFX_DL_MAX_COMMANDS - ctx->stats.commandCount;
    unsigned glyph = first->words.w0 & 255;
    float s = 2.0f;
    float t = 0.0f;
    PspGfxTextureHandle atlas;
    int fastPair = PspSettings_UseFastGraphics() &&
                   (!ctx->hudWidgetActive || (ctx->hudWidget.scale_x > 0.0f && ctx->hudWidget.scale_y > 0.0f));

    psp_gfx_dl_set_radio_glyph_tile(ctx, glyph);
    if (sRadioGlyphLookupAttempted && PspGfxTextureHandle_IsValid(sRadioGlyphTexture.handle) &&
        !PspGfxGuTexture_IsHandleValid(sRadioGlyphTexture.handle)) {
        sRadioGlyphLookupAttempted = 0;
    }
    if (!psp_gfx_dl_radio_glyph(ctx, &s, &t, &atlas)) {
        u32 xy = record->words.w1;
        s32 x = (xy >> 16) * 4;
        s32 y = (xy & 65535) * 4;
        Gfx rectangle[3];
        Gfx* out = rectangle;

        gSPTextureRectangle(out++, x, y, x + 52, y + 52, G_TX_RENDERTILE, 64, 0, 1024, 1024);
        psp_gfx_dl_handle_texture_rectangle(ctx, rectangle, rectangle + 1, rectangle + 2, 0);
        return record + 1;
    }

    while (count <= remaining && count < 64 && PSP_RENDERER_DL_RADIO_GLYPH_MATCH(first[count].words.w0)) {
        count++;
    }

    int pointFilter = psp_gfx_dl_effective_point_filter(ctx);
    psp_gfx_dl_set_batch_sprites(ctx, 1);
    psp_gfx_dl_set_batch_depth(ctx, 0, 0, 0);
    psp_gfx_dl_set_batch_fog(ctx, 0, NULL);
    psp_gfx_dl_set_batch_transform(ctx, 1, 1, 0, NULL);
    psp_gfx_dl_set_batch_texture(ctx, atlas, PSP_GFX_TEX_MODULATE, 0, ctx->combineMode,
                                 psp_gfx_dl_primitive_color(ctx), psp_gfx_dl_environment_color(ctx),
                                 PSP_GFX_WRAP_CLAMP, PSP_GFX_WRAP_CLAMP, psp_gfx_dl_alpha_test_enabled(ctx),
                                 psp_gfx_dl_blend_enabled(ctx), psp_gfx_dl_premultiplied_blend_enabled(ctx),
                                 pointFilter || ctx->uiLayout == PSP_GFX_DL_UI_LAYOUT_NATIVE);

    for (i = 0; i < count; i++, record++) {
        u32 xy = record->words.w1;
        float x0 = (float)(xy >> 16);
        float y0 = (float)(xy & 65535);
        float x1 = x0 + 13.0f;
        float y1 = y0 + 13.0f;

        HUD_COUNT(glyphs);
        HUD_COUNT(sprites);
        HUD_COUNT(rectangles);
        glyph = record->words.w0 & 255;
        s = (float)(glyph % PSP_RADIO_GLYPH_COLUMNS * 18 + 3);
        t = (float)(glyph / PSP_RADIO_GLYPH_COLUMNS * 15 + 1);
        if (ctx->uiLayout == PSP_GFX_DL_UI_LAYOUT_SQUARE_TEXT && pointFilter) {
            psp_gfx_dl_snap_square_ui_rect(&x0, &y0, &x1, &y1);
        }
        float s0 = s / PSP_RADIO_ATLAS_WIDTH;
        float t0 = t / PSP_RADIO_ATLAS_HEIGHT;
        float s1 = (s + 13) / PSP_RADIO_ATLAS_WIDTH;
        float t1 = (t + 13) / PSP_RADIO_ATLAS_HEIGHT;
        if (fastPair) {
            psp_gfx_dl_emit_sprite_pair(ctx, x0, y0, x1, y1, s0, t0, s1, t1);
        } else {
            psp_gfx_dl_emit_rect_vertex(ctx, x0, y0, s0, t0);
            psp_gfx_dl_emit_rect_vertex(ctx, x1, y1, s1, t1);
        }
    }
    if (count > 1) {
        psp_gfx_dl_set_radio_glyph_tile(ctx, glyph);
    }
    psp_gfx_dl_mark_effective_state_dirty(ctx);
    ctx->stats.commandCount += count - 1;
#if PROFILE_HW_COUNTERS
    ctx->commandSources[ctx->commandSource].commands += count - 1;
#endif
    ctx->stats.textureRectangleCount += count;
    return record;
}
