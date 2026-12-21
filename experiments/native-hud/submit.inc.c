#include "experiments/native-hud/rect.h"

static __attribute__((noinline)) void HudNative_Submit(PspGfxDlContext* ctx, const Gfx* record) {
    u32 header = record[0].words.w0;
    u32 kind = (header >> 14) & 3;
    u32 width = ((header >> 6) & 127) + 1;
    u32 height = (header & 63) + 1;
    u32 xy0 = record[1].words.w0;
    u32 xy1 = record[1].words.w1;
    u32 steps = record[2].words.w0;
    const void* pixels = (const void*) record[0].words.w1;
    const u16* palette = (const u16*) record[2].words.w1;
    u32 format = palette ? G_IM_FMT_CI : G_IM_FMT_IA;
    u32 size = kind == HUD_RECT_CI4 ? G_IM_SIZ_4b : G_IM_SIZ_8b;

    if (palette != NULL) ctx->texturePalette = palette;
    psp_gfx_dl_set_texture_image(ctx, pixels, format, size);
    psp_gfx_dl_set_render_tile(ctx, format, size, 0, G_TX_WRAP, 0, G_TX_WRAP, 0, 0, 0);
    psp_gfx_dl_set_render_tile_size(ctx, 0, 0, (width - 1) << 2, (height - 1) << 2);
    psp_gfx_dl_draw_texture_rectangle(ctx, xy0 >> 12, xy0 & 4095, xy1 >> 12, xy1 & 4095,
                                     kind == HUD_RECT_IA8_MIRROR ? width - 1 : 0, 0,
                                     (s16)(steps >> 16) / 1024.0f, (s16)steps / 1024.0f, 0);
}
