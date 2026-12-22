int HudScore_DrawPersistent(const PspGfxVertex* vertices, const PspGfxDrawState* state) {
    if (!psp_gfx_gu_begin_mesh(0, 1, sizeof(*vertices)) || !psp_gfx_gu_prepare_colored_draw(state)) {
        return 0;
    }
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
                   6, 0, vertices);
    PspProfiler_CountDrawCall(6);
    return 1;
}
