enum { HUD_PORTRAIT_TAG = 0x004c0000u, HUD_PORTRAIT_COMMANDS = 2 };

static void HudPortrait_SetImage(PspGfxDlContext* ctx, const u16* pixels, unsigned height) {
    psp_gfx_dl_set_texture_image(ctx, pixels, G_IM_FMT_RGBA, G_IM_SIZ_16b);
    psp_gfx_dl_set_render_tile(ctx, G_IM_FMT_RGBA, G_IM_SIZ_16b, 0, G_TX_WRAP, 0, G_TX_WRAP, 0, 0, 0);
    psp_gfx_dl_set_render_tile_size(ctx, 0, 0, 43 << 2, (height - 1) << 2);
}

static __attribute__((noinline)) void HudPortrait_Submit(PspGfxDlContext* ctx, const Gfx* record) {
    const u16* pixels = (const u16*)record->words.w1;
    s32 x0 = record[1].words.w0 >> 12;
    s32 y0 = record[1].words.w0 & 4095;
    s32 x1 = record[1].words.w1 >> 12;
    s32 y1 = record[1].words.w1 & 4095;

    if (PspSettings_UseFastGraphics()) {
        HudPortrait_SetImage(ctx, pixels, 44);
        if (psp_gfx_dl_prepare_texture(ctx, psp_gfx_dl_premultiplied_blend_enabled(ctx))) {
            psp_gfx_dl_draw_texture_rectangle(ctx, x0, y0, x1, y1, 0, 0, 1, 1, 0);
            HudPortrait_SetImage(ctx, pixels + 44 * 40, 4);
            return;
        }
    }

    for (unsigned strip = 0; strip < 3; strip++) {
        unsigned height = strip == 2 ? 4 : 20;
        s32 top = y0 + strip * 80;
        s32 bottom = strip == 2 ? y1 : top + height * 4;
        HudPortrait_SetImage(ctx, pixels + 44 * 20 * strip, height);
        psp_gfx_dl_draw_texture_rectangle(ctx, x0, top, x1, bottom, 0, 0, 1, 1, 0);
    }
}
