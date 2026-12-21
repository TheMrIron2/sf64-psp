#include "experiments/frame-pacing/trace.h"
#include "experiments/native-hud/rect.h"
#include "src/psp/renderer.h"

static bool HudNative_Record(Gfx** out, const void* pixels, const u16* palette, u32 kind,
                             u32 width, u32 height, f32 x, f32 y, f32 sx, f32 sy,
                             f32 drawWidth, f32 drawHeight) {
    if (!(Pace_ActorOptions() & (1u << 20)) || !PspRenderer_UsesGu() ||
        gCamCount != 1 || gVersusMode || gGameState != GSTATE_PLAY ||
        width == 0 || width > 128 || height == 0 || height > 64 || sx < 0.04f || sy < 0.04f) {
        return false;
    }

    s32 x0 = (s32)(x * 4.0f);
    s32 y0 = (s32)(y * 4.0f);
    s32 x1 = (s32)((x + drawWidth * sx) * 4.0f);
    s32 y1 = (s32)((y + drawHeight * sy) * 4.0f);

    if (x0 < 0 || y0 < 0 || x1 >= 2048 || y1 >= 2048 || x1 <= x0 || y1 <= y0) {
        return false;
    }

    s32 dx = (s32)(1.0f / sx * 1024.0f);
    s32 dy = (s32)(1.0f / sy * 1024.0f);
    if (kind == HUD_RECT_IA8_MIRROR) dx = -dx;

    Gfx* record = *out;
    record[0].words.w0 = HUD_RECT_TAG | (kind << 14) | ((width - 1) << 6) | (height - 1);
    record[0].words.w1 = (uintptr_t)pixels;
    record[1].words.w0 = (x0 << 12) | y0;
    record[1].words.w1 = (x1 << 12) | y1;
    record[2].words.w0 = ((u32)(u16)dx << 16) | (u16)dy;
    record[2].words.w1 = (uintptr_t)palette;
    *out += HUD_RECT_COMMANDS;
    return true;
}

#define HUD_NATIVE_IA(name, kind) \
    static void HudNative_##name(Gfx** out, u8* pixels, u32 w, u32 h, f32 x, f32 y, f32 sx, f32 sy) { \
        if (!HudNative_Record(out, pixels, NULL, kind, w, h, x, y, sx, sy, w, h)) { \
            Lib_TextureRect_##name(out, pixels, w, h, x, y, sx, sy); \
        } \
    }

#define HUD_NATIVE_CI(name, kind) \
    static void HudNative_##name(Gfx** out, u8* pixels, u16* palette, u32 w, u32 h, f32 x, f32 y, f32 sx, f32 sy) { \
        if (!HudNative_Record(out, pixels, palette, kind, w, h, x, y, sx, sy, w, h)) { \
            Lib_TextureRect_##name(out, pixels, palette, w, h, x, y, sx, sy); \
        } \
    }

#ifdef HUD_NATIVE_GAUGES
HUD_NATIVE_IA(IA8, HUD_RECT_IA8)
HUD_NATIVE_IA(IA8_MirX, HUD_RECT_IA8_MIRROR)
HUD_NATIVE_CI(CI8, HUD_RECT_CI8)
#endif
HUD_NATIVE_CI(CI4, HUD_RECT_CI4)

#undef HUD_NATIVE_IA
#undef HUD_NATIVE_CI
