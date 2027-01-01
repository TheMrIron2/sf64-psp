#include "src/psp/hud_gauges.h"
#include "src/psp/display.h"
#include "src/psp/gfx/gfx_psp_backend.h"
#include "src/psp/gfx/gfx_psp_color.h"
#include "src/psp/settings.h"
#include "assets/ast_arwing.h"
#include "assets/ast_blue_marine.h"
#include "assets/ast_common.h"
#include "assets/ast_landmaster.h"
#include "assets/ast_text.h"

#include <malloc.h>
#include <math.h>
#include <stdint.h>

enum {
    ATLAS_WIDTH = 256,
    ATLAS_HEIGHT = 64,
    ATLAS_BYTES = ATLAS_WIDTH * ATLAS_HEIGHT * 4,
    MAX_SPRITES = 12,
    // A fallback widget can split a group into two draws per task
    BUFFER_COUNT = GFX_TASK_POOL_COUNT * 2,
};

// Position of the first texel inside each one texel border
enum {
    RING_X = 1, RING_Y = 1, RING_STEP = 18,
    DIGIT_X = 1, DIGIT_Y = 19, DIGIT_STEP = 18,
    EDGE_X = 183, EDGE_Y = 19,
    SPAN_X = 194, SPAN_Y = 19,
    CROSS_X = 204, CROSS_Y = 19,
    BOMB_X = 1, BOMB_Y = 36,
    LIFE_X = 19, LIFE_Y = 36, LIFE_STEP = 18,
    FILL_X = 73, FILL_Y = 36,
    BOOST_X = 123, BOOST_Y = 36,
    HEAT_X = 173, HEAT_Y = 36,
    COOL_X = 215, COOL_Y = 36,
    NUMBER_X = 1, NUMBER_Y = 54, NUMBER_STEP = 18,
    MARINE_X = 181, MARINE_Y = 54,
};

enum {
    WIDGET_SCORE = 1 << 0,
    WIDGET_SHIELD = 1 << 1,
    WIDGET_RINGS = 1 << 2,
    WIDGET_BOOST = 1 << 3,
    WIDGET_BOMBS = 1 << 4,
    WIDGET_MARINE_BOMBS = 1 << 5,
    WIDGET_LIVES = 1 << 6,
};

// These values fully determine the vertices of a group
typedef struct {
    int widgets;
    int score;
    u32 scoreColor;
    float shieldFill;
    float shieldScale;
    u32 shieldColor;
    int rings[3];
    float fovY;
    int wideFov;
    float heat;
    u32 boostColor;
    int bombs;
    u32 bombColor;
    u32 bombTextColor;
    int lifeIcon;
    int lives;
    int anchorX;
    int anchorY;
    int displayMode;
    int uiScaling;
} GaugeValues;

typedef struct {
    PspGfxVertex vertices[BUFFER_COUNT][MAX_SPRITES * 2] __attribute__((aligned(64)));
    GaugeValues next;
    GaugeValues built;
    int buffer;
    int vertexCount;
} GaugeGroup;

typedef struct {
    float centerX;
    float centerY;
    float halfWidth;
    float halfHeight;
} GaugeView;

typedef struct {
    const u8* pixels;
    const u16* palette;
} GaugeImage;

static GaugeGroup sGroups[PSP_HUD_GAUGES_GROUPS];
static u32* sAtlas;
static int sAtlasFailed;

static u32 gauge_color(u32 rgba) {
    return psp_gfx_color_transfer_u8(rgba & 255) | (psp_gfx_color_transfer_u8((rgba >> 8) & 255) << 8) |
           (psp_gfx_color_transfer_u8((rgba >> 16) & 255) << 16) | (rgba & 0xFF000000u);
}

static u32 gauge_palette_texel(u16 color, int opaque) {
    u32 result = (opaque || (color & 1)) ? 0xFF000000u : 0;
    int i;

    // Keep the five bit levels of the normal palette upload
    for (i = 0; i < 3; i++) {
        u32 level = psp_gfx_color_transfer_u8(((color >> (11 - i * 5)) & 31) * 255 / 31);

        level = (level * 31 + 127) / 255;
        result |= ((level << 3) | (level >> 2)) << (i * 8);
    }
    return result;
}

static u32 gauge_ia8_texel(u8 value, int softCoverage) {
    u32 level = psp_gfx_color_transfer_u8((value >> 4) * 17);
    u32 alpha = (value & 15) * 17;

    if (softCoverage) alpha = alpha <= 32 ? 0 : ((alpha - 32) * 255 + 111) / 223;
    return level | (level << 8) | (level << 16) | (alpha << 24);
}

static u32* gauge_atlas_texel(int x, int y) {
    // GE swizzled blocks hold four texels by eight rows
    return &sAtlas[((y >> 3) * (ATLAS_WIDTH / 4) + (x >> 2)) * 32 + (y & 7) * 4 + (x & 3)];
}

static int gauge_clamp(int value, int limit) {
    return value < 0 ? 0 : value >= limit ? limit - 1 : value;
}

static void gauge_tile_ia8(int x, int y, int width, int height, const u8* pixels, int softCoverage) {
    int row, col;

    for (row = -1; row <= height; row++) {
        for (col = -1; col <= width; col++) {
            u8 value = pixels[gauge_clamp(row, height) * width + gauge_clamp(col, width)];

            *gauge_atlas_texel(x + col, y + row) = gauge_ia8_texel(value, softCoverage);
        }
    }
}

static void gauge_tile_ci(int x, int y, int width, int height, const u8* pixels, const u16* palette, int bits,
                          int opaque) {
    int row, col;

    for (row = -1; row <= height; row++) {
        for (col = -1; col <= width; col++) {
            int index = gauge_clamp(row, height) * width + gauge_clamp(col, width);
            u32 entry = bits == 8 ? pixels[index] : (pixels[index >> 1] >> ((index & 1) ? 0 : 4)) & 15;

            *gauge_atlas_texel(x + col, y + row) = gauge_palette_texel(palette[entry], opaque);
        }
    }
}

static void gauge_build_atlas(void) {
    static const u8* const digits[] = {
        aLargeText_0, aLargeText_1, aLargeText_2, aLargeText_3, aLargeText_4,
        aLargeText_5, aLargeText_6, aLargeText_7, aLargeText_8, aLargeText_9,
    };
#define NUMBER(n) { aHudNumber_##n, aHudNumber_##n##_TLUT }
#define RING(n) { aGoldRingFrame##n##Tex, aGoldRingFrame##n##TLUT }
    static const GaugeImage numbers[] = {
        NUMBER(0), NUMBER(1), NUMBER(2), NUMBER(3), NUMBER(4),
        NUMBER(5), NUMBER(6), NUMBER(7), NUMBER(8), NUMBER(9),
    };
    static const GaugeImage rings[] = {
        RING(1), RING(2), RING(3), RING(4), RING(5), RING(6),
        RING(7), RING(8), RING(9), RING(10), RING(11), RING(12),
    };
#undef NUMBER
#undef RING
    static const GaugeImage lives[] = {
        { aAwArwingLifeIconTex, aAwArwingLifeIconTLUT },
        { aLandmasterLifeIconTex, aLandmasterLifeIconTLUT },
        { aBlueMarineLifeIconTex, aBlueMarineLifeIconTLUT },
    };
    int i;

    gauge_tile_ia8(RING_X, RING_Y, 16, 16, aGoldRingEmptySlotTex, 1);
    for (i = 0; i < 12; i++) {
        gauge_tile_ci(RING_X + (i + 1) * RING_STEP, RING_Y, 16, 16, rings[i].pixels, rings[i].palette, 4, 0);
    }
    for (i = 0; i < 10; i++) {
        gauge_tile_ia8(DIGIT_X + i * DIGIT_STEP, DIGIT_Y, 16, 15, digits[i], 0);
        gauge_tile_ci(NUMBER_X + i * NUMBER_STEP, NUMBER_Y, 16, 8, numbers[i].pixels, numbers[i].palette, 4, 0);
    }
    for (i = 0; i < 3; i++) {
        gauge_tile_ci(LIFE_X + i * LIFE_STEP, LIFE_Y, 16, 16, lives[i].pixels, lives[i].palette, 4, 0);
    }
    gauge_tile_ia8(EDGE_X, EDGE_Y, 8, 12, aShieldGaugeFrameEdgeTex, 0);
    // The mirrored edge also filters one texel past its border
    for (i = -1; i <= 12; i++) {
        *gauge_atlas_texel(EDGE_X - 2, EDGE_Y + i) = *gauge_atlas_texel(EDGE_X, EDGE_Y + i);
    }
    gauge_tile_ia8(SPAN_X, SPAN_Y, 8, 12, aShieldGaugeFrameTex, 0);
    gauge_tile_ci(CROSS_X, CROSS_Y, 16, 7, aXTex, aXTLUT, 4, 0);
    gauge_tile_ci(BOMB_X, BOMB_Y, 16, 16, aVsBombIconTex, aVsBombIconTLUT, 4, 0);
    // The original shield fill draws without blending
    gauge_tile_ci(FILL_X, FILL_Y, 48, 8, aShieldGaugeTex, aShieldGaugeTLUT, 8, 1);
    gauge_tile_ia8(BOOST_X, BOOST_Y, 48, 9, aBoostGaugeFrameTex, 0);
    gauge_tile_ci(HEAT_X, HEAT_Y, 40, 5, aBoostGaugeOverheatTex, aBoostGaugeOverheatTLUT, 8, 0);
    gauge_tile_ci(COOL_X, COOL_Y, 40, 5, aBoostGaugeCoolTex, aBoostGaugeCoolTLUT, 8, 0);
    gauge_tile_ci(MARINE_X, MARINE_Y, 32, 9, aBlueMarineBombCountTex, aBlueMarineBombCountTLUT, 4, 0);
    PspGfxBackendGu_SealMeshData(sAtlas, ATLAS_BYTES);
}

void PspHudGauges_Init(void) {
    if (sAtlas != NULL || sAtlasFailed) return;
    sAtlas = memalign(64, ATLAS_BYTES);
    if (sAtlas == NULL) {
        sAtlasFailed = 1;
        return;
    }
    __builtin_memset(sAtlas, 0, ATLAS_BYTES);
    PspGfxColor_Init();
    gauge_build_atlas();
}

int PspHudGauges_Available(void) {
    if (!PspGfxBackend_IsGu() || !PspSettings_UseFastGraphics() || sAtlasFailed) return 0;
    if (sAtlas == NULL) PspHudGauges_Init();
    return sAtlas != NULL;
}

const void* PspHudGauges_Atlas(u32* width, u32* height) {
    *width = ATLAS_WIDTH;
    *height = ATLAS_HEIGHT;
    return sAtlas;
}

// Match the framebuffer placement of the backend HUD anchors
static GaugeView gauge_view(PspHudGaugeGroup group, int anchorX, int anchorY, int scaled) {
    const n64psp_display_config* display = PspDisplay_GetConfig();
    int full = scaled || PspDisplay_IsUiScalingEnabled();
    int width = full ? display->ui_viewport_width : 320;
    int height = full ? display->ui_viewport_height : 240;
    int left = display->viewport_x;
    int top = display->viewport_y;
    int right = left + display->viewport_width;
    int x, y;
    GaugeView view;

    if (PspDisplay_IsWidescreen()) {
        left = top = 0;
        right = display->framebuffer_width;
    }
    x = group == PSP_HUD_GAUGES_RIGHT ? right - width : left;
    y = top;
    if (!full) {
        float scale = display->ui_viewport_width / 320.0f;
        float targetX = group == PSP_HUD_GAUGES_RIGHT ? right - (320 - anchorX) * scale : left + anchorX * scale;

        x = (int) roundf(targetX) - anchorX;
        y = (int) roundf(top + anchorY * (display->ui_viewport_height / 240.0f)) - anchorY;
    }
    view.centerX = x + width / 2;
    view.centerY = y + height / 2;
    view.halfWidth = width * 0.5f;
    view.halfHeight = height * 0.5f;
    return view;
}

static void gauge_place(PspGfxVertex* vertex, const PspGfxVertex* end, GaugeView from, GaugeView to) {
    float scaleX = from.halfWidth / to.halfWidth;
    float scaleY = from.halfHeight / to.halfHeight;
    // Stay just past the pixel grid before the GE truncates to sixteenths
    float offsetX = (from.centerX - to.centerX + 1.0f / 64.0f) / to.halfWidth;
    float offsetY = (to.centerY - from.centerY - 1.0f / 64.0f) / to.halfHeight;

    for (; vertex < end; vertex++) {
        vertex->x = vertex->x * scaleX + offsetX;
        vertex->y = vertex->y * scaleY + offsetY;
    }
}

static PspGfxVertex* gauge_corner(PspGfxVertex* out, float s, float t, u32 color, float x, float y) {
    out->u = s / ATLAS_WIDTH;
    out->v = t / ATLAS_HEIGHT;
    out->color = color;
    out->x = x;
    out->y = y;
    out->z = 0.0f;
    return out + 1;
}

// Keep the quarter pixel and 1/1024 texel steps of N64 rectangles
static PspGfxVertex* gauge_rect(PspGfxVertex* out, int u, int v, float width, float height, float limit, u32 color,
                                float x, float y, float scale, int mirror) {
    float x0 = (int) (x * 4.0f) * 0.25f;
    float y0 = (int) (y * 4.0f) * 0.25f;
    float x1 = (int) ((x + width * scale) * 4.0f) * 0.25f;
    float y1 = (int) ((y + height) * 4.0f) * 0.25f;
    float s0 = 0.0f;
    float s1;

    if (x1 <= x0) return out;
    s1 = (x1 - x0) * ((int) (1.0f / scale * 1024.0f) / 1024.0f);
    if (mirror) {
        s0 = limit - 1.0f;
        s1 = s0 - s1;
    } else if (s1 > limit) {
        s1 = limit;
    }
    out = gauge_corner(out, u + s0, v, color, x0 / 160.0f - 1.0f, 1.0f - y0 / 120.0f);
    return gauge_corner(out, u + s1, v + y1 - y0, color, x1 / 160.0f - 1.0f, 1.0f - y1 / 120.0f);
}

static PspGfxVertex* gauge_icon(PspGfxVertex* out, int u, int v, int width, int height, u32 color, int x, int y) {
    return gauge_rect(out, u, v, width, height, width, color, x, y, 1.0f, 0);
}

static PspGfxVertex* gauge_number(PspGfxVertex* out, int x, int y, int number, u32 color) {
    if (number >= 10) {
        out = gauge_icon(out, NUMBER_X + number / 10 * NUMBER_STEP, NUMBER_Y, 16, 8, color, x, y);
        x += 9;
    }
    return gauge_icon(out, NUMBER_X + number % 10 * NUMBER_STEP, NUMBER_Y, 16, 8, color, x, y);
}

static PspGfxVertex* gauge_build_left(PspGfxVertex* out, const GaugeValues* now) {
    int i;

    if (now->widgets & WIDGET_SCORE) {
        int digits[3];

        digits[0] = now->score / 100;
        digits[1] = now->score / 10 % 10;
        digits[2] = now->score % 10;
        for (i = 0; i < 3; i++) {
            out = gauge_icon(out, DIGIT_X + digits[i] * DIGIT_STEP, DIGIT_Y, 16, 15, now->scoreColor, 24 + i * 13, 33);
        }
    }
    if (now->widgets & WIDGET_SHIELD) {
        float span = now->shieldScale * 6.0f;

        out = gauge_rect(out, FILL_X, FILL_Y, 48.0f * now->shieldFill, 8, 48, 0xFFFFFFFFu, 28, 20, now->shieldScale, 0);
        out = gauge_icon(out, EDGE_X, EDGE_Y, 8, 12, now->shieldColor, 20, 18);
        out = gauge_rect(out, EDGE_X, EDGE_Y, 8, 12, 8, now->shieldColor, 27.0f + span * 8.0f, 18, 1.0f, 1);
        out = gauge_rect(out, SPAN_X, SPAN_Y, 8, 12, 8, now->shieldColor, 27, 18, span, 0);
    }
    if (now->widgets & WIDGET_RINGS) {
        // The ring meshes share one depth so a perspective sprite is exact
        PspGfxVertex* first = out;
        float scaleY = 0.01f / tanf(now->fovY * (float) (3.14159265358979 / 360.0));
        float scaleX = scaleY * 0.75f;
        float size = 8.0f * (now->wideFov ? 0.34f : 0.28f);
        float y = now->wideFov ? 35.0f : 28.0f;

        for (i = 0; i < 3; i++) {
            float x = (now->wideFov ? -37.0f : -30.0f) + i * 4;
            int u = RING_X + now->rings[i] * RING_STEP;
            u32 color = now->rings[i] ? 0xFFFFFFFFu : gauge_color(PSP_HUD_GAUGES_RGBA(180, 180, 0, 50));

            out = gauge_corner(out, u, RING_Y, color, (x - size) * scaleX, (y + size) * scaleY);
            out = gauge_corner(out, u + 16, RING_Y + 16, color, (x + size) * scaleX, (y - size) * scaleY);
        }
        gauge_place(first, out, gauge_view(PSP_HUD_GAUGES_LEFT, 0, 0, 1),
                    gauge_view(PSP_HUD_GAUGES_LEFT, now->anchorX, now->anchorY, 0));
    }
    return out;
}

static PspGfxVertex* gauge_build_right(PspGfxVertex* out, const GaugeValues* now) {
    PspGfxVertex* first = out;
    int i;

    if (now->widgets & WIDGET_BOOST) {
        float cool = 1.0f - now->heat;

        if (cool > 0.01f) {
            out = gauge_rect(out, COOL_X, COOL_Y, 40, 5, 40, now->boostColor, 248.0f + 40.0f * now->heat, 30, cool, 0);
        }
        if (now->heat > 0.01f) {
            out = gauge_rect(out, HEAT_X, HEAT_Y, 40, 5, 40, now->boostColor, 249, 30, now->heat, 0);
        }
        out = gauge_icon(out, BOOST_X, BOOST_Y, 48, 9, 0xFFFFFFFFu, 246, 28);
    }
    if (now->widgets & WIDGET_MARINE_BOMBS) {
        out = gauge_icon(out, MARINE_X, MARINE_Y, 32, 9, 0xFFFFFFFFu, 251, 38);
    }
    if (now->widgets & WIDGET_BOMBS) {
        if (now->bombs >= 5) {
            out = gauge_icon(out, BOMB_X, BOMB_Y, 16, 16, now->bombColor, 250, 38);
            out = gauge_icon(out, CROSS_X, CROSS_Y, 16, 7, now->bombTextColor, 264, 40);
            out = gauge_number(out, 279, 39, now->bombs, now->bombTextColor);
        } else {
            for (i = now->bombs - 1; i >= 0; i--) {
                out = gauge_icon(out, BOMB_X, BOMB_Y, 16, 16, now->bombColor, 280 - i * 10, 38);
            }
        }
    }
    // Boost and bombs have their own anchor
    if (out != first && (now->anchorX != 294 || now->anchorY != 28)) {
        gauge_place(first, out, gauge_view(PSP_HUD_GAUGES_RIGHT, 294, 28, 0),
                    gauge_view(PSP_HUD_GAUGES_RIGHT, now->anchorX, now->anchorY, 0));
    }
    if (now->widgets & WIDGET_LIVES) {
        out = gauge_icon(out, LIFE_X + now->lifeIcon * LIFE_STEP, LIFE_Y, 16, 16, 0xFFFFFFFFu, 248, 11);
        out = gauge_icon(out, CROSS_X, CROSS_Y, 16, 7, 0xFFFFFFFFu, 264, 20);
        out = gauge_number(out, now->lives >= 10 ? 275 : 279, 19, now->lives, PSP_HUD_GAUGES_RGBA(255, 255, 0, 255));
    }
    return out;
}

void PspHudGauges_Draw(Gfx** list, PspHudGaugeGroup group, int anchorX, int anchorY) {
    GaugeGroup* gauges = &sGroups[group];
    GaugeValues* next = &gauges->next;

    if (!next->widgets) return;
    next->anchorX = anchorX;
    next->anchorY = anchorY;
    next->displayMode = PspDisplay_GetConfig()->mode;
    next->uiScaling = PspDisplay_IsUiScalingEnabled();
    if (__builtin_memcmp(next, &gauges->built, sizeof(*next)) != 0) {
        PspGfxVertex* first;
        PspGfxVertex* end;

        gauges->buffer = (gauges->buffer + 1) % BUFFER_COUNT;
        first = gauges->vertices[gauges->buffer];
        end = group == PSP_HUD_GAUGES_LEFT ? gauge_build_left(first, next) : gauge_build_right(first, next);
        gauges->vertexCount = end - first;
        PspGfxBackendGu_SealMeshData(first, sizeof(gauges->vertices[0]));
        gauges->built = *next;
    }
    if (gauges->vertexCount != 0) {
        (*list)->words.w0 = PSP_HUD_GAUGES_TAG | gauges->vertexCount;
        (*list)->words.w1 = (uintptr_t) gauges->vertices[gauges->buffer];
        (*list)++;
    }
    __builtin_memset(next, 0, sizeof(*next));
}

void PspHudGauges_Score(int score, int r, int g, int b) {
    GaugeValues* next = &sGroups[PSP_HUD_GAUGES_LEFT].next;

    next->widgets |= WIDGET_SCORE;
    next->score = score % 1000;
    next->scoreColor = gauge_color(PSP_HUD_GAUGES_RGBA(r, g, b, 255));
}

void PspHudGauges_Shield(float fill, float scale, int r, int g, int b) {
    GaugeValues* next = &sGroups[PSP_HUD_GAUGES_LEFT].next;

    next->widgets |= WIDGET_SHIELD;
    next->shieldFill = fill;
    next->shieldScale = scale;
    next->shieldColor = gauge_color(PSP_HUD_GAUGES_RGBA(r, g, b, 255));
}

void PspHudGauges_Rings(const int frames[3], float fovY, int wideFov) {
    GaugeValues* next = &sGroups[PSP_HUD_GAUGES_LEFT].next;

    next->widgets |= WIDGET_RINGS;
    __builtin_memcpy(next->rings, frames, sizeof(next->rings));
    next->fovY = fovY;
    next->wideFov = wideFov;
}

void PspHudGauges_Boost(float heat, int shade) {
    GaugeValues* next = &sGroups[PSP_HUD_GAUGES_RIGHT].next;

    next->widgets |= WIDGET_BOOST;
    next->heat = heat;
    next->boostColor = gauge_color(PSP_HUD_GAUGES_RGBA(shade, shade, shade, 255));
}

void PspHudGauges_Bombs(int count, u32 iconColor, u32 textColor) {
    GaugeValues* next = &sGroups[PSP_HUD_GAUGES_RIGHT].next;

    next->widgets |= WIDGET_BOMBS;
    next->bombs = count;
    next->bombColor = gauge_color(iconColor);
    next->bombTextColor = gauge_color(textColor);
}

void PspHudGauges_BlueMarineBombs(void) {
    sGroups[PSP_HUD_GAUGES_RIGHT].next.widgets |= WIDGET_MARINE_BOMBS;
}

void PspHudGauges_Lives(PspHudLifeIcon icon, int lives) {
    GaugeValues* next = &sGroups[PSP_HUD_GAUGES_RIGHT].next;

    next->widgets |= WIDGET_LIVES;
    next->lifeIcon = icon;
    next->lives = lives;
}
