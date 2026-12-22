#include "assets/ast_text.h"

extern int HudScore_DrawPersistent(const PspGfxVertex* vertices, const PspGfxDrawState* state);

static const u8* const sHudScoreDigits[] = {
    aLargeText_0, aLargeText_1, aLargeText_2, aLargeText_3, aLargeText_4,
    aLargeText_5, aLargeText_6, aLargeText_7, aLargeText_8, aLargeText_9,
};
static PspGfxVertex sHudScoreVertices[6] __attribute__((aligned(64)));
static u8* sHudScorePixels;
static PspGfxTextureResult sHudScoreAtlas;
static unsigned sHudScoreValue = 1000;
static u32 sHudScoreTint;
static int sHudScoreCoverage = -1;
static int sHudScoreIssued;

enum { HUD_SCORE_TAG = 0x004b0000u, HUD_SCORE_WIDTH = 256, HUD_SCORE_HEIGHT = 32 };

static int HudScore_Texture(PspGfxDlContext* ctx, int coverage) {
    PspGfxTextureRequest request = {
        .format = PSP_GFX_TEXTURE_IA8, .width = HUD_SCORE_WIDTH, .height = HUD_SCORE_HEIGHT,
        .softCoverage = coverage,
    };

    if (sHudScoreCoverage == coverage && PspGfxGuTexture_IsHandleValid(sHudScoreAtlas.handle)) return 1;
    if (sHudScorePixels == NULL) {
        sHudScorePixels = calloc(HUD_SCORE_WIDTH, HUD_SCORE_HEIGHT);
        if (!sHudScorePixels) return 0;
        for (unsigned digit = 0; digit < 10; digit++) {
            for (unsigned y = 0; y < 17; y++) {
                unsigned sourceY = y == 0 ? 0 : y > 15 ? 14 : y - 1;
                const u8* source = sHudScoreDigits[digit] + sourceY * 16;
                u8* dest = sHudScorePixels + y * HUD_SCORE_WIDTH + digit * 18;
                dest[0] = source[0];
                __builtin_memcpy(dest + 1, source, 16);
                dest[17] = source[15];
            }
        }
    }

    request.pixels = sHudScorePixels;
    if (!PspGfxBackend_FindTexture(&request, &sHudScoreAtlas)) {
        psp_gfx_dl_flush_texture_change(ctx, PSP_PROFILE_TEXTURE_FLUSH_CACHE_MISS_UPLOAD);
        if (!PspGfxBackend_CreateTexture(&request, &sHudScoreAtlas)) return 0;
    }
    sHudScoreCoverage = coverage;
    return 1;
}

static void HudScore_Build(unsigned score, u32 tint) {
    unsigned digits[] = {score / 100, score / 10 % 10, score % 10};

    for (unsigned i = 0; i < ARRAY_COUNT(digits); i++) {
        float s = (float)(digits[i] * 18 + 1);
        float x = 24.0f + (float)i * 13.0f;
        sHudScoreVertices[i * 2] = (PspGfxVertex){
            s / HUD_SCORE_WIDTH, 1.0f / HUD_SCORE_HEIGHT, tint,
            x * 2.0f / 320.0f - 1.0f, 1.0f - 33.0f / 120.0f, 0.0f,
        };
        sHudScoreVertices[i * 2 + 1] = (PspGfxVertex){
            (s + 16) / HUD_SCORE_WIDTH, 16.0f / HUD_SCORE_HEIGHT, tint,
            (x + 16) * 2.0f / 320.0f - 1.0f, 1.0f - 48.0f / 120.0f, 0.0f,
        };
    }
    PspGfxBackendGu_SealMeshData(sHudScoreVertices, sizeof(sHudScoreVertices));
    sHudScoreValue = score;
    sHudScoreTint = tint;
}

static void HudScore_Fallback(PspGfxDlContext* ctx, unsigned score, u32 depth) {
    Gfx list[31];
    Gfx* out = list;
    unsigned digits[] = {score / 100, score / 10 % 10, score % 10};
    for (unsigned i = 0; i < ARRAY_COUNT(digits); i++) {
        unsigned x = 24 + i * 13;
        gDPLoadTextureBlock(out++, sHudScoreDigits[digits[i]], G_IM_FMT_IA, G_IM_SIZ_8b, 16, 15, 0,
                            G_TX_WRAP, G_TX_WRAP, 0, 0, 0, 0);
        gSPTextureRectangle(out++, x * 4, 33 * 4, (x + 16) * 4, 48 * 4, G_TX_RENDERTILE, 0, 0, 1024, 1024);
    }
    gSPEndDisplayList(out);
    psp_gfx_dl_run_internal(ctx, list, depth + 1);
}

static __attribute__((noinline)) void HudScore_Submit(PspGfxDlContext* ctx, unsigned score, u32 depth) {
    PspGfxDrawState state = {0};
    u32 tint = psp_gfx_dl_pack_rgba_u8(ctx->primitiveR, ctx->primitiveG, ctx->primitiveB, ctx->primitiveA, 0);

    if (sHudScoreIssued || !PspSettings_UseFastGraphics() ||
        ctx->viewportPolicy != PSP_GFX_VIEWPORT_HUD_TOP_LEFT || ctx->uiLayout != PSP_GFX_DL_UI_LAYOUT_AUTO ||
        ctx->hudWidgetActive || ctx->hudCanvasScaleX != 1.0f ||
        psp_gfx_dl_baked_env_blend_texture_enabled(ctx)) {
        HudScore_Fallback(ctx, score, depth);
        return;
    }
    psp_gfx_dl_set_texture_image(ctx, sHudScoreDigits[score % 10], G_IM_FMT_IA, G_IM_SIZ_8b);
    psp_gfx_dl_set_render_tile(ctx, G_IM_FMT_IA, G_IM_SIZ_8b, 0, G_TX_WRAP, 0, G_TX_WRAP, 0, 0, 0);
    psp_gfx_dl_set_render_tile_size(ctx, 0, 0, 15 << 2, 14 << 2);
    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    if (!HudScore_Texture(ctx, psp_gfx_dl_soft_coverage_material(ctx))) {
        HudScore_Fallback(ctx, score, depth);
        return;
    }
    if (sHudScoreValue != score || sHudScoreTint != tint) HudScore_Build(score, tint);

    state.texture = sHudScoreAtlas.handle;
    state.textureEnv = PSP_GFX_TEX_MODULATE;
    state.wrapS = state.wrapT = PSP_GFX_WRAP_CLAMP;
    state.alphaTest = psp_gfx_dl_alpha_test_enabled(ctx);
    state.blend = psp_gfx_dl_blend_enabled(ctx);
    state.pretransformed = 1;
    state.pointFilter = psp_gfx_dl_effective_point_filter(ctx);
    state.viewport = PSP_GFX_VIEWPORT_HUD_TOP_LEFT;
    if (!HudScore_DrawPersistent(sHudScoreVertices, &state)) {
        HudScore_Fallback(ctx, score, depth);
        return;
    }
    sHudScoreIssued = 1;
    psp_gfx_dl_mark_effective_state_dirty(ctx);
    ctx->stats.textureRectangleCount += 3;
}
