#include "src/psp/gfx/gfx_psp_device.h"

#include "src/psp/gfx/gfx_psp_backend_gu.h"
#include "src/psp/gfx/gfx_psp_dl.h"
#include "src/psp/gfx/gfx_psp_gu_device.h"
#include "src/psp/gfx/gfx_psp_gu_texture.h"
#include "src/psp/gfx/gfx_psp_titania.h"
#include "src/psp/hud_gauges.h"

int PspGfxDeviceGu_Init(void) {
    if (!PspGfxGuDevice_Init()) {
        return 0;
    }
    if (!PspGfxGuTexture_Init()) {
        PspGfxGuDevice_Shutdown();
        return 0;
    }
    PspGfxGu_InitFireSmokeAtlas();
    PspGfxDl_InitRadioAtlas();
    PspHudGauges_Init();
    return 1;
}

int PspGfxDeviceGu_IsReady(void) {
    return PspGfxGuDevice_IsReady();
}

int PspGfxDeviceGu_BeginFrame(void) {
    int reuse = PspGfxDl_BeginReplayRuns();

    if (!PspGfxGuDevice_BeginFrame(reuse)) {
        return 0;
    }
    PspGfxBackendGu_BeginFrame();
    // the same texture frame keeps everything the reused list samples
    if (!reuse) PspGfxGuTexture_BeginFrame();
    return 1;
}

int PspGfxDeviceGu_Submit(void) {
    int result = PspGfxGuDevice_Submit();

    PspGfxBackendGu_EndFrame();
    return result;
}

int PspGfxDeviceGu_Present(void) {
    return PspGfxGuDevice_Present();
}

void PspGfxDeviceGu_Shutdown(void) {
    PspGfxGuDevice_Shutdown();
    PspGfxGuTexture_Shutdown();
}

void* PspGfxDeviceGu_GetOverlayFrameBuffer(int* stride, int* pixelFormat) {
    return PspGfxGuDevice_GetOverlayFrameBuffer(stride, pixelFormat);
}
