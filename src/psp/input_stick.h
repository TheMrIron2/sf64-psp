#ifndef PSP_INPUT_STICK_H
#define PSP_INPUT_STICK_H

#include "PR/ultratypes.h"

static inline float PspInput_NormalizeAxis(u8 raw) {
    int centered = (int) raw - 128;
    return centered * (centered < 0 ? 1.0f / 128.0f : 1.0f / 127.0f);
}

static inline void PspInput_MapStick(u8 lx, u8 ly, s8* stickX, s8* stickY) {
    const float cardinal = 84.0f;
    const float diagonal = 68.0f;
    float x = PspInput_NormalizeAxis(lx);
    float y = -PspInput_NormalizeAxis(ly);
    float absX = x < 0.0f ? -x : x;
    float absY = y < 0.0f ? -y : y;
    float major = absX > absY ? absX : absY;
    float minor = absX > absY ? absY : absX;
    float scale;

    if (major == 0.0f) {
        *stickX = *stickY = 0;
        return;
    }

    // scale both axes by the distance to the n64 gate along this direction
    scale = cardinal * diagonal * major / (diagonal * major + (cardinal - diagonal) * minor);
    *stickX = (s8) (x * scale + (x < 0.0f ? -0.5f : 0.5f));
    *stickY = (s8) (y * scale + (y < 0.0f ? -0.5f : 0.5f));
}

#endif
