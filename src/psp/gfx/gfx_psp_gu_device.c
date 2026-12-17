#include <n64psp/display.h>

#include "src/psp/gfx/gfx_psp_gu_device.h"

#include "src/psp/display.h"
#include "src/psp/platform.h"
#include "src/psp/profiler.h"

#include <malloc.h>
#include <pspdisplay.h>
#include <pspge.h>
#include <pspgu.h>
#include <stddef.h>
#include <stdint.h>

#define PSP_GU_SCREEN_WIDTH 480
#define PSP_GU_SCREEN_HEIGHT 272
#define PSP_GU_FRAMEBUFFER_WIDTH 512
#define PSP_GU_BYTES_PER_PIXEL 2
#define PSP_GU_FRAMEBUFFER_BYTES (PSP_GU_FRAMEBUFFER_WIDTH * PSP_GU_SCREEN_HEIGHT * PSP_GU_BYTES_PER_PIXEL)
#define PSP_GU_REQUIRED_VRAM (PSP_GU_FRAMEBUFFER_BYTES * 3)
#define PSP_GU_EDRAM_ALIGNMENT 64U
#define PSP_GU_UNCACHED_ALIAS 0x40000000U
#define PSP_GU_LIST_WORDS 262144
#define PSP_GU_HUD_SUBLIST_WORDS 24576
#define PSP_GU_HUD_SUBLIST_GUARD 512
#define PSP_GU_DEPTH_NEAR 65535
#define PSP_GU_DEPTH_FAR 0
#define PSP_GU_CLEAR_COLOR GU_RGBA(0, 0, 0, 255)

static unsigned int sGuList[PSP_GU_LIST_WORDS] __attribute__((aligned(64)));
static unsigned int* sHudSublist;
static unsigned int* sHudSavedStart;
static unsigned int* sHudSavedCurrent;
static int sHudSavedContext;
static int sHudCapturing;
static int sHudOverflow;
static unsigned int sDrawBufferOffset;
static unsigned int sDisplayBufferOffset;
static unsigned int sDepthBufferOffset;
static void* sTextureEdramBase;
static unsigned int sTextureEdramBytes;
static int sGuInitialized;
static int sReady;
static int sFrameActive;
static int sFrameSubmitted;

// PSPSDK allocation path by Jesper Svennevid under PSPSDK-LICENSE
typedef struct {
    unsigned int* start;
    unsigned int* current;
    int parent_context;
} PspGfxGuSdkDisplayList;

typedef char PspGfxGuSdkListSizeCheck[(sizeof(PspGfxGuSdkDisplayList) == 12) ? 1 : -1];
typedef char PspGfxGuSdkListCursorCheck[(offsetof(PspGfxGuSdkDisplayList, current) == 4) ? 1 : -1];
typedef char PspGfxGuSdkListParentCheck[(offsetof(PspGfxGuSdkDisplayList, parent_context) == 8) ? 1 : -1];

extern PspGfxGuSdkDisplayList* gu_list;
extern int gu_curr_context;
extern int gu_object_stack_depth;
extern int ge_list_executed[2];

static u32 sDrawsUntilPublication = 1;

static inline void psp_gfx_gu_draw_command(u32 command, u32 argument) {
    *gu_list->current++ = (command << 24) | (argument & 0xFFFFFFU);
}

// Publish the first draw immediately then every eight draws
#ifdef WORLD_HUD_CAPTURE
#include "experiments/native-bolse/hud-capture.h"
#endif

void sceGuDrawArray(int prim, int vtype, int count, const void* indices, const void* vertices) {
#ifdef WORLD_HUD_CAPTURE
    gHudCapture.gePrimitives += gHudCaptureEnabled;
#endif
    if (vtype) {
        psp_gfx_gu_draw_command(0x12, vtype);
    }
    if (indices) {
        psp_gfx_gu_draw_command(0x10, ((uintptr_t) indices >> 8) & 0xF0000U);
        psp_gfx_gu_draw_command(0x02, (uintptr_t) indices);
    }
    if (vertices) {
        psp_gfx_gu_draw_command(0x10, ((uintptr_t) vertices >> 8) & 0xF0000U);
        psp_gfx_gu_draw_command(0x01, (uintptr_t) vertices);
    }
    psp_gfx_gu_draw_command(0x04, ((u32) prim << 16) | (u32) count);

    if ((gu_curr_context == GU_DIRECT) && !gu_object_stack_depth && (--sDrawsUntilPublication == 0)) {
        sceGeListUpdateStallAddr(ge_list_executed[0], gu_list->current);
        sDrawsUntilPublication = 8;
    }
}

// Draw and finish publish the list after inline data is ready
void* sceGuGetMemory(int size) {
    unsigned int* orig_ptr;
    unsigned int* new_ptr;
    int lo;
    int hi;

    size += 3;
    size += ((unsigned int) (size >> 31)) >> 30;
    size = (size >> 2) << 2;

    orig_ptr = gu_list->current;
    new_ptr = (unsigned int*) ((uintptr_t) orig_ptr + size + 8);
    lo = (8 << 24) | ((uintptr_t) new_ptr & 0xFFFFFF);
    hi = (16 << 24) | (((uintptr_t) new_ptr >> 8) & 0xF0000);
    orig_ptr[0] = hi;
    orig_ptr[1] = lo;
    gu_list->current = new_ptr;

    return orig_ptr + 2;
}

static void psp_gfx_gu_device_log_failure(const char* line) {
    PspPlatform_LogLine(line);
}

static void psp_gfx_gu_device_reset_state(void) {
    sDrawBufferOffset = 0;
    sDisplayBufferOffset = 0;
    sDepthBufferOffset = 0;
    sTextureEdramBase = NULL;
    sTextureEdramBytes = 0;
    sGuInitialized = 0;
    sReady = 0;
    sFrameActive = 0;
    sFrameSubmitted = 0;
}

static void psp_gfx_gu_device_set_viewport(const n64psp_display_config* display) {
    sceGuOffset(2048 - (display->framebuffer_width / 2), 2048 - (display->framebuffer_height / 2));
    sceGuViewport(2048 - (display->framebuffer_width / 2) + display->viewport_x +
                      (display->viewport_width / 2),
                  2048 - (display->framebuffer_height / 2) + display->viewport_y +
                      (display->viewport_height / 2),
                  display->viewport_width, display->viewport_height);
}

static void psp_gfx_gu_device_clear_color_rect(int x, int y, int width, int height) {
    if ((width <= 0) || (height <= 0)) {
        return;
    }
    sceGuScissor(x, y, width, height);
    sceGuClear(GU_COLOR_BUFFER_BIT);
}

static void psp_gfx_gu_device_clear_display_borders(const n64psp_display_config* display) {
    int right = display->viewport_x + display->viewport_width;
    int bottom = display->viewport_y + display->viewport_height;

    if ((display->viewport_x == 0) && (display->viewport_y == 0) &&
        (right == display->framebuffer_width) && (bottom == display->framebuffer_height)) {
        return;
    }

    if (display->viewport_x > 0) {
        psp_gfx_gu_device_clear_color_rect(0, 0, display->viewport_x, display->framebuffer_height);
    }
    if (right < display->framebuffer_width) {
        psp_gfx_gu_device_clear_color_rect(right, 0, display->framebuffer_width - right,
                                           display->framebuffer_height);
    }
    if (display->viewport_y > 0) {
        psp_gfx_gu_device_clear_color_rect(display->viewport_x, 0, display->viewport_width,
                                           display->viewport_y);
    }
    if (bottom < display->framebuffer_height) {
        psp_gfx_gu_device_clear_color_rect(display->viewport_x, bottom, display->viewport_width,
                                           display->framebuffer_height - bottom);
    }
}

int PspGfxGuDevice_Init(void) {
    unsigned int vramSize;
    int listResult;
    int syncResult;

    if (sReady) {
        return 1;
    }

    vramSize = sceGeEdramGetSize();
    if (vramSize < PSP_GU_REQUIRED_VRAM) {
        psp_gfx_gu_device_log_failure("[gu] insufficient VRAM for framebuffer setup");
        PspPlatform_LogValue("[gu] VRAM bytes", vramSize);
        PspPlatform_LogValue("[gu] VRAM required", PSP_GU_REQUIRED_VRAM);
        return 0;
    }

    sDrawBufferOffset = 0;
    sDisplayBufferOffset = PSP_GU_FRAMEBUFFER_BYTES;
    sDepthBufferOffset = PSP_GU_FRAMEBUFFER_BYTES * 2;
    sTextureEdramBase = (void*) (((uintptr_t) sceGeEdramGetAddr() + PSP_GU_REQUIRED_VRAM) |
                                 PSP_GU_UNCACHED_ALIAS);
    sTextureEdramBytes = (vramSize - PSP_GU_REQUIRED_VRAM) & ~(PSP_GU_EDRAM_ALIGNMENT - 1U);

    if (sceGuInit() < 0) {
        psp_gfx_gu_device_log_failure("[gu] sceGuInit failed");
        psp_gfx_gu_device_reset_state();
        return 0;
    }
    sGuInitialized = 1;
    guSwapBuffersBehaviour(PSP_DISPLAY_SETBUF_IMMEDIATE);

    if (sceGuStart(GU_DIRECT, sGuList) < 0) {
        psp_gfx_gu_device_log_failure("[gu] setup list start failed");
        goto fail;
    }

    sceGuDrawBuffer(GU_PSM_5650, (void*) sDrawBufferOffset, PSP_GU_FRAMEBUFFER_WIDTH);
    sceGuDispBuffer(PSP_GU_SCREEN_WIDTH, PSP_GU_SCREEN_HEIGHT, (void*) sDisplayBufferOffset,
                    PSP_GU_FRAMEBUFFER_WIDTH);
    sceGuDepthBuffer((void*) sDepthBufferOffset, PSP_GU_FRAMEBUFFER_WIDTH);
    sceGuOffset(2048 - (PSP_GU_SCREEN_WIDTH / 2), 2048 - (PSP_GU_SCREEN_HEIGHT / 2));
    sceGuViewport(2048, 2048, PSP_GU_SCREEN_WIDTH, PSP_GU_SCREEN_HEIGHT);
    sceGuScissor(0, 0, PSP_GU_SCREEN_WIDTH, PSP_GU_SCREEN_HEIGHT);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuDepthRange(PSP_GU_DEPTH_NEAR, PSP_GU_DEPTH_FAR);
    sceGuDisable(GU_CULL_FACE);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuDisable(GU_ALPHA_TEST);
    sceGuDisable(GU_BLEND);
    sceGuDisable(GU_FOG);
    sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_CLIP_PLANES);
    sceGuDepthMask(GU_TRUE);
    sceGuPixelMask(0);

    listResult = sceGuFinish();
    if (listResult < 0) {
        psp_gfx_gu_device_log_failure("[gu] setup list finish failed");
        goto fail;
    }

    syncResult = sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
    if (syncResult < 0) {
        psp_gfx_gu_device_log_failure("[gu] setup list sync failed");
        goto fail;
    }

    if (sceDisplayWaitVblankStart() < 0) {
        psp_gfx_gu_device_log_failure("[gu] initial vblank wait failed");
        goto fail;
    }
    sceGuDisplay(GU_DISPLAY_ON);

    sReady = 1;
    return 1;

fail:
    PspGfxGuDevice_Shutdown();
    return 0;
}

int PspGfxGuDevice_IsReady(void) {
    return sReady;
}

int PspGfxGuDevice_BeginFrame(void) {
    const n64psp_display_config* display;

    if (!sReady || sFrameActive) {
        return 0;
    }

    sDrawsUntilPublication = 1;
    if (sceGuStart(GU_DIRECT, sGuList) < 0) {
        psp_gfx_gu_device_log_failure("[gu] frame list start failed");
        return 0;
    }

    sFrameActive = 1;
    sFrameSubmitted = 0;
    display = PspDisplay_GetConfig();
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuScissor(0, 0, display->framebuffer_width, display->framebuffer_height);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuDepthRange(PSP_GU_DEPTH_NEAR, PSP_GU_DEPTH_FAR);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuDisable(GU_ALPHA_TEST);
    sceGuDisable(GU_BLEND);
    sceGuDisable(GU_FOG);
    sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_CULL_FACE);
    sceGuDisable(GU_CLIP_PLANES);
    sceGuDepthMask(GU_TRUE);
    sceGuPixelMask(0);
    sceGuClearDepth(PSP_GU_DEPTH_FAR);
    sceGuClear(GU_DEPTH_BUFFER_BIT);
    sceGuClearColor(PSP_GU_CLEAR_COLOR);
    psp_gfx_gu_device_clear_display_borders(display);
    sceGuScissor(0, 0, display->framebuffer_width, display->framebuffer_height);
    psp_gfx_gu_device_set_viewport(display);
    return 1;
}

int PspGfxGuDevice_Submit(void) {
    int listResult;
    int syncResult;

    if (!sReady || !sFrameActive) {
        return 0;
    }
    if (sHudCapturing) {
        PspGfxGuDevice_AbortHudSublist();
    }

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_FINISH_SYNC);
    listResult = sceGuFinish();
    sFrameActive = 0;
    if (listResult < 0) {
        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_FINISH_SYNC);
        psp_gfx_gu_device_log_failure("[gu] frame list finish failed");
        return 0;
    }

    syncResult = sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_FINISH_SYNC);
    if (syncResult < 0) {
        psp_gfx_gu_device_log_failure("[gu] frame list sync failed");
        return 0;
    }

    PspProfiler_CountSync();
    sFrameSubmitted = 1;
    return 1;
}

int PspGfxGuDevice_Present(void) {
    if (!sReady || sFrameActive || !sFrameSubmitted) {
        return 0;
    }

    sDrawBufferOffset = (unsigned int) sceGuSwapBuffers();
    sFrameSubmitted = 0;
    return 1;
}

void PspGfxGuDevice_Shutdown(void) {
    if (sGuInitialized) {
        PspGfxGuDevice_AbortHudSublist();
        if (sFrameActive) {
            if (sceGuFinish() >= 0) {
                sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
            }
            sFrameActive = 0;
        }
        sceGuDisplay(GU_DISPLAY_OFF);
        sceGuTerm();
    }

    psp_gfx_gu_device_reset_state();
}

void* PspGfxGuDevice_GetOverlayFrameBuffer(int* stride, int* pixelFormat) {
    if (!sReady || sFrameActive || !sFrameSubmitted) {
        return (void*) 0;
    }

    if (stride != NULL) {
        *stride = PSP_GU_FRAMEBUFFER_WIDTH;
    }
    if (pixelFormat != NULL) {
        *pixelFormat = GU_PSM_5650;
    }

    return (void*) ((uintptr_t) sceGeEdramGetAddr() + (uintptr_t) sDrawBufferOffset);
}

int PspGfxGuDevice_GetTextureEdramArena(void** base, u32* bytes) {
    if ((base == NULL) || (bytes == NULL) || !sGuInitialized) {
        return 0;
    }
    *base = sTextureEdramBase;
    *bytes = sTextureEdramBytes;
    return (sTextureEdramBase != NULL) && (sTextureEdramBytes != 0);
}

int PspGfxGuDevice_CanAppendOverlay(u32 bytes) {
    int used;
    if (!sReady || !sFrameActive) return 0;
    used = sceGuCheckList();
    return used >= 0 && (u32)used <= sizeof(sGuList) && bytes <= sizeof(sGuList) - (u32)used;
}

u32 PspGfxGuDevice_ActiveListBytes(void) {
    return sHudCapturing ? (u32) ((PSP_GU_HUD_SUBLIST_WORDS - PSP_GU_HUD_SUBLIST_GUARD) * sizeof(unsigned int))
                         : (u32) sizeof(sGuList);
}

__attribute__((noinline)) void PspGfxGuDevice_MarkHudOverflow(void) {
    if (sHudCapturing) {
        sHudOverflow = 1;
    }
}

int PspGfxGuDevice_BeginHudSublist(void) {
    unsigned int* base;

    if (!sReady || !sFrameActive || sHudCapturing || (gu_curr_context != GU_DIRECT)) {
        return 0;
    }
    if (sHudSublist == NULL) {
        sHudSublist = (unsigned int*) memalign(64, PSP_GU_HUD_SUBLIST_WORDS * sizeof(unsigned int));
        if (sHudSublist == NULL) {
            return 0;
        }
    }
    sHudSavedStart = gu_list->start;
    sHudSavedCurrent = gu_list->current;
    sHudSavedContext = gu_curr_context;
    base = (unsigned int*) ((uintptr_t) sHudSublist | PSP_GU_UNCACHED_ALIAS);
    gu_list->start = base;
    gu_list->current = base;
    gu_curr_context = GU_CALL;
    sHudCapturing = 1;
    sHudOverflow = 0;
    return 1;
}

int PspGfxGuDevice_EndHudSublist(void) {
    unsigned int* base = (unsigned int*) ((uintptr_t) sHudSublist | PSP_GU_UNCACHED_ALIAS);
    unsigned int* limit = base + PSP_GU_HUD_SUBLIST_WORDS - PSP_GU_HUD_SUBLIST_GUARD;
    int valid;

    if (!sHudCapturing) {
        return 0;
    }
    valid = !sHudOverflow && (gu_list->current > base) && (gu_list->current < limit);
    if (valid) {
        *gu_list->current++ = 0x0B000000U;
    }
    gu_list->start = sHudSavedStart;
    gu_list->current = sHudSavedCurrent;
    gu_curr_context = sHudSavedContext;
    sHudCapturing = 0;
    if (valid) {
        sceGuCallList(sHudSublist);
        sDrawsUntilPublication = 1;
    }
    return valid;
}

__attribute__((noinline)) void PspGfxGuDevice_AbortHudSublist(void) {
    if (!sHudCapturing) {
        return;
    }
    gu_list->start = sHudSavedStart;
    gu_list->current = sHudSavedCurrent;
    gu_curr_context = sHudSavedContext;
    sHudCapturing = 0;
    sHudOverflow = 1;
}

void PspGfxGuDevice_ReplayHudSublist(void) {
    if (!sReady || !sFrameActive || sHudCapturing || (sHudSublist == NULL)) {
        return;
    }
    sceGuCallList(sHudSublist);
    sDrawsUntilPublication = 1;
}
