#ifndef PSP_GFX_GU_DEVICE_H
#define PSP_GFX_GU_DEVICE_H

#include "PR/ultratypes.h"

int PspGfxGuDevice_Init(void);
int PspGfxGuDevice_IsReady(void);
int PspGfxGuDevice_BeginFrame(void);
int PspGfxGuDevice_Submit(void);
int PspGfxGuDevice_CanAppendOverlay(u32 bytes);
int PspGfxGuDevice_Present(void);
void PspGfxGuDevice_Shutdown(void);
void* PspGfxGuDevice_GetOverlayFrameBuffer(int* stride, int* pixelFormat);
int PspGfxGuDevice_GetTextureEdramArena(void** base, u32* bytes);
u32 PspGfxGuDevice_ActiveListBytes(void);
void PspGfxGuDevice_MarkHudOverflow(void);
int PspGfxGuDevice_BeginHudSublist(void);
int PspGfxGuDevice_EndHudSublist(void);
void PspGfxGuDevice_AbortHudSublist(void);
void PspGfxGuDevice_ReplayHudSublist(void);

#endif
