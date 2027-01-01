#ifndef PSP_GFX_GU_DEVICE_H
#define PSP_GFX_GU_DEVICE_H

#include "PR/ultratypes.h"

int PspGfxGuDevice_Init(void);
int PspGfxGuDevice_IsReady(void);
int PspGfxGuDevice_CanKeepList(void);
int PspGfxGuDevice_BeginFrame(int keepList);
extern u32 gPspGfxGuListBytes;
int PspGfxGuDevice_Submit(void);
int PspGfxGuDevice_CanAppendOverlay(u32 bytes);
int PspGfxGuDevice_Present(void);
void PspGfxGuDevice_SetFarClip(const float* projection, int enabled);
void PspGfxGuDevice_Shutdown(void);
void* PspGfxGuDevice_GetOverlayFrameBuffer(int* stride, int* pixelFormat);
int PspGfxGuDevice_GetTextureEdramArena(void** base, u32* bytes);
u32 PspGfxGuDevice_ActiveListBytes(void);
int PspGfxGuDevice_CheckHudCapacity(u32 reserveBytes);
void PspGfxGuDevice_SpillHudSublist(void);
int PspGfxGuDevice_BeginHudSublist(void (*onSpill)(void));
int PspGfxGuDevice_EndHudSublist(void);
void PspGfxGuDevice_AbortHudSublist(void);
void PspGfxGuDevice_ReplayHudSublist(void);
int PspGfxGuDevice_BeginSublist(u32* cachedBase, u32 maxWords, void (*onSpill)(void));
int PspGfxGuDevice_EndSublist(u32* outWordsWritten);
void PspGfxGuDevice_CallSublist(const void* cachedBase);
int PspGfxGuDevice_IsSublistCapturing(void);
u32 PspGfxGuDevice_LastSpillWords(void);
u32* PspGfxGuDevice_WriteModelMatrix(const float* modelview);
void PspGfxGuDevice_PatchModelMatrix(u32* words, const float* modelview, float depthBiasZ);

#endif
