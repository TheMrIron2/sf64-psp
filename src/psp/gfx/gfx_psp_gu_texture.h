#ifndef PSP_GFX_GU_TEXTURE_H
#define PSP_GFX_GU_TEXTURE_H

#include <stdint.h>
#include "src/psp/gfx/gfx_psp_backend.h"

int PspGfxGuTexture_Init(void);
void PspGfxGuTexture_BeginFrame(void);
void PspGfxGuTexture_Shutdown(void);
int PspGfxGuTexture_Supported(const PspGfxTextureRequest* request);
int PspGfxGuTexture_Find(const PspGfxTextureRequest* request, PspGfxTextureResult* result);
int PspGfxGuTexture_Create(const PspGfxTextureRequest* request, PspGfxTextureResult* result);
void PspGfxGuTexture_InvalidateRgba16(const u16* pixels);
// Pixels must remain resident for the lifetime of the graphics device
static inline PspGfxTextureHandle PspGfxGuTexture_Resident(const void* pixels, u32 width, u32 height, u32 psm) {
    PspGfxTextureHandle handle = {{~0U, (u32)(uintptr_t)pixels, (width << 16) | height, psm}};
    return handle;
}

// copy swizzled 5551 pixels to vram and return the source itself when there is no room
PspGfxTextureHandle PspGfxGuTexture_Place(PspGfxTextureHandle current, const void* pixels, u32 width, u32 height);
PspGfxTextureHandle PspGfxGuTexture_PlacePsm(PspGfxTextureHandle current, const void* pixels, u32 width, u32 height,
                                             int psm);
int PspGfxGuTexture_Resolve(PspGfxTextureHandle handle, const void** pixels, u32* width, u32* height,
                            int* psm, const void** clut);
int PspGfxGuTexture_IsHandleValid(PspGfxTextureHandle handle);
u32 PspGfxGuTexture_GetEvictEpoch(void);

#endif
