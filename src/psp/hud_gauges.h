#ifndef PSP_HUD_GAUGES_H
#define PSP_HUD_GAUGES_H

#include "PR/ultratypes.h"
#include "PR/gbi.h"

#define PSP_HUD_GAUGES_TAG 0x004D0000u
#define PSP_HUD_GAUGES_MATCH(w0) (((w0) & 0xFFFF0000u) == PSP_HUD_GAUGES_TAG)

typedef enum {
    PSP_HUD_GAUGES_LEFT,
    PSP_HUD_GAUGES_RIGHT,
    PSP_HUD_GAUGES_GROUPS,
} PspHudGaugeGroup;

typedef enum {
    PSP_HUD_LIFE_ARWING,
    PSP_HUD_LIFE_LANDMASTER,
    PSP_HUD_LIFE_BLUE_MARINE,
} PspHudLifeIcon;

// widgets collect here until their group is drawn
void PspHudGauges_Init(void);
int PspHudGauges_Available(void);
void PspHudGauges_Score(int score, int r, int g, int b);
void PspHudGauges_Shield(float fill, float scale, int r, int g, int b);
void PspHudGauges_Rings(const int frames[3], float fovY, int wideFov);
void PspHudGauges_Boost(float heat, int shade);
void PspHudGauges_Bombs(int count, u32 iconColor, u32 textColor);
void PspHudGauges_BlueMarineBombs(void);
void PspHudGauges_Lives(PspHudLifeIcon icon, int lives);
void PspHudGauges_Draw(Gfx** list, PspHudGaugeGroup group, int anchorX, int anchorY);
const void* PspHudGauges_Atlas(u32* width, u32* height);

#define PSP_HUD_GAUGES_RGBA(r, g, b, a) \
    (((u32) (r) & 255) | (((u32) (g) & 255) << 8) | (((u32) (b) & 255) << 16) | (((u32) (a) & 255) << 24))

#endif
