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
#define PSP_GU_REQUIRED_VRAM (PSP_GU_FRAMEBUFFER_BYTES * 4)
#define PSP_GU_EDRAM_ALIGNMENT 64U
#define PSP_GU_UNCACHED_ALIAS 0x40000000U
#define PSP_GU_LIST_WORDS 262144
#ifndef PSP_GU_HUD_SUBLIST_WORDS
#define PSP_GU_HUD_SUBLIST_WORDS 24576
#endif
#define PSP_GU_HUD_SUBLIST_GUARD 512
#define PSP_GU_DEPTH_NEAR 65535
#define PSP_GU_DEPTH_FAR 0
#define PSP_GU_VIEWPORT_Z_SCALE 0x44
#define PSP_GU_CLEAR_COLOR GU_RGBA(0, 0, 0, 255)

static const ScePspIMatrix4 sPspGuDitherMatrix = {
    { -2,  1, -1,  2 },
    {  2, -1,  1, -2 },
    { -1,  2, -2,  1 },
    {  1, -2,  2, -1 },
};

static unsigned int sGuList[PSP_GU_LIST_WORDS] __attribute__((aligned(64)));
// a replay writes after the fresh list because it calls runs from it
static u32 sFreshWords = PSP_GU_LIST_WORDS;
static int sKeepsList;
u32 gPspGfxGuListBytes = sizeof(sGuList);
// counts draws so a run can tell mesh draws from the rest
u32 gPspGfxGuDraws;
static unsigned int* sHudSublist;
static unsigned int* sSublistBase;
static u32 sSublistWords;
static unsigned int* sHudSavedStart;
static unsigned int* sHudSavedCurrent;
static int sHudSavedContext;
static int sHudCapturing;
static int sHudOverflow;
static u32 sSublistLastSpillWords;
static void (*sHudOnSpill)(void);
static unsigned int sDrawBufferOffset;
static unsigned int sDisplayBufferOffset;
static unsigned int sSpareBufferOffset;
static unsigned int sDisplayRequestVi;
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
    gPspGfxGuDraws++;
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

    if (gu_curr_context == GU_DIRECT) {
        if (!gu_object_stack_depth && (--sDrawsUntilPublication == 0)) {
            sceGeListUpdateStallAddr(ge_list_executed[0], gu_list->current);
            sDrawsUntilPublication = 8;
        }
    } else if (sHudCapturing) {
        PspGfxGuDevice_CheckHudCapacity(0);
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
    sFreshWords = PSP_GU_LIST_WORDS;
    sDrawBufferOffset = 0;
    sDisplayBufferOffset = 0;
    sSpareBufferOffset = 0;
    sDisplayRequestVi = 0;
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

static int psp_gfx_gu_wait_for_display(void* expected) {
    int waits;
    int stride;
    int format;
    void* current;

    for (waits = 0; waits <= 2; waits++) {
        PspPlatform_ClearVblank();
        if (sceDisplayGetFrameBuf(&current, &stride, &format, PSP_DISPLAY_SETBUF_IMMEDIATE) < 0) return 0;
        if (current == expected && stride == PSP_GU_FRAMEBUFFER_WIDTH && format == PSP_DISPLAY_PIXEL_FORMAT_565 &&
            sceDisplayGetVcount() != sDisplayRequestVi) {
            return 1;
        }
        if (waits == 2) break;
        if (waits == 1) {
            // Restore a request lost across a display takeover
            sDisplayRequestVi = sceDisplayGetVcount();
            if (sceDisplaySetFrameBuf(expected, PSP_GU_FRAMEBUFFER_WIDTH, PSP_DISPLAY_PIXEL_FORMAT_565,
                                      PSP_DISPLAY_SETBUF_NEXTFRAME) < 0) return 0;
        }
        PspPlatform_WaitVblank();
    }
    return 0;
}

static int psp_gfx_gu_queue_frame(void) {
    uintptr_t base = (uintptr_t) sceGeEdramGetAddr();
    unsigned int previous = sDisplayBufferOffset;

    // Keep the scanned buffer and the queued buffer out of the next draw
    if (!psp_gfx_gu_wait_for_display((void*) (base + previous))) return 0;
    sDisplayRequestVi = sceDisplayGetVcount();
    if (sceDisplaySetFrameBuf((void*) (base + sDrawBufferOffset), PSP_GU_FRAMEBUFFER_WIDTH,
                              PSP_DISPLAY_PIXEL_FORMAT_565, PSP_DISPLAY_SETBUF_NEXTFRAME) < 0) return 0;
    sDisplayBufferOffset = sDrawBufferOffset;
    sDrawBufferOffset = sSpareBufferOffset;
    sSpareBufferOffset = previous;
    return 1;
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
    sSpareBufferOffset = PSP_GU_FRAMEBUFFER_BYTES * 3;
    sTextureEdramBase = (void*) (((uintptr_t) sceGeEdramGetAddr() + PSP_GU_REQUIRED_VRAM) |
                                 PSP_GU_UNCACHED_ALIAS);
    sTextureEdramBytes = (vramSize - PSP_GU_REQUIRED_VRAM) & ~(PSP_GU_EDRAM_ALIGNMENT - 1U);

    if (sceGuInit() < 0) {
        psp_gfx_gu_device_log_failure("[gu] sceGuInit failed");
        psp_gfx_gu_device_reset_state();
        return 0;
    }
    sGuInitialized = 1;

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
    sceGuEnable(GU_DITHER);
    sceGuDisable(GU_CULL_FACE);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuDisable(GU_ALPHA_TEST);
    sceGuDisable(GU_BLEND);
    sceGuDisable(GU_FOG);
    sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_CLIP_PLANES);
    sceGuSetDither(&sPspGuDitherMatrix);
    sceGuEnable(GU_DITHER);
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

    sDisplayRequestVi = sceDisplayGetVcount();
    sceGuDisplay(GU_DISPLAY_ON);
    if (!psp_gfx_gu_wait_for_display((void*) ((uintptr_t) sceGeEdramGetAddr() + sDisplayBufferOffset))) {
        psp_gfx_gu_device_log_failure("[gu] initial vblank wait failed");
        goto fail;
    }

    sReady = 1;
    return 1;

fail:
    PspGfxGuDevice_Shutdown();
    return 0;
}

int PspGfxGuDevice_IsReady(void) {
    return sReady;
}

int PspGfxGuDevice_CanKeepList(void) {
    // a replay never needs more room than the fresh list did
    return sFreshWords <= PSP_GU_LIST_WORDS / 2;
}

int PspGfxGuDevice_BeginFrame(int keepList) {
    const n64psp_display_config* display;
    u32 first = keepList ? sFreshWords : 0;

    if (!sReady || sFrameActive) {
        return 0;
    }

    sDrawsUntilPublication = 1;
    sKeepsList = keepList;
    gPspGfxGuListBytes = sizeof(sGuList) - first * sizeof(sGuList[0]);
    if (sceGuStart(GU_DIRECT, sGuList + first) < 0) {
        psp_gfx_gu_device_log_failure("[gu] frame list start failed");
        return 0;
    }

    sceGuDrawBufferList(GU_PSM_5650, (void*) sDrawBufferOffset, PSP_GU_FRAMEBUFFER_WIDTH);
    sFrameActive = 1;
    sFrameSubmitted = 0;
    display = PspDisplay_GetConfig();
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuScissor(0, 0, display->framebuffer_width, display->framebuffer_height);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuDepthRange(PSP_GU_DEPTH_NEAR, PSP_GU_DEPTH_FAR);
    sceGuEnable(GU_DITHER);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuDisable(GU_ALPHA_TEST);
    sceGuDisable(GU_BLEND);
    sceGuDisable(GU_FOG);
    sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_CULL_FACE);
    sceGuDisable(GU_CLIP_PLANES);
    sceGuSetDither(&sPspGuDitherMatrix);
    sceGuEnable(GU_DITHER);
    sceGuDepthMask(GU_TRUE);
    sceGuPixelMask(0);
    sceGuClearDepth(PSP_GU_DEPTH_FAR);
    sceGuClear(GU_DEPTH_BUFFER_BIT);
    sceGuClearColor(PSP_GU_CLEAR_COLOR);
    psp_gfx_gu_device_clear_display_borders(display);
    sceGuScissor(display->viewport_x, display->viewport_y, display->viewport_width, display->viewport_height);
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

    if (!sKeepsList) {
        int used = sceGuCheckList();

        // leave space for the finish commands and keep the next list on its own cache line
        sFreshWords = used < 0 ? PSP_GU_LIST_WORDS : ((u32) used / sizeof(sGuList[0]) + 47U) & ~15U;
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

    sFrameSubmitted = 0;
    return psp_gfx_gu_queue_frame();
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
    return used >= 0 && (u32)used <= gPspGfxGuListBytes && bytes <= gPspGfxGuListBytes - (u32)used;
}

u32 PspGfxGuDevice_ActiveListBytes(void) {
    if (!sHudCapturing) {
        return gPspGfxGuListBytes;
    }
    return sSublistWords > PSP_GU_HUD_SUBLIST_GUARD
               ? (u32) ((sSublistWords - PSP_GU_HUD_SUBLIST_GUARD) * sizeof(unsigned int))
               : 0U;
}

__attribute__((noinline)) void PspGfxGuDevice_SpillHudSublist(void) {
    unsigned int* base;
    unsigned int* cached;
    int hasCommands;
    void (*onSpill)(void);

    if (!sHudCapturing) {
        return;
    }
    cached = sSublistBase;
    base = (unsigned int*) ((uintptr_t) cached | PSP_GU_UNCACHED_ALIAS);
    hasCommands = (gu_list->current > base);
    if (hasCommands) {
        *gu_list->current++ = 0x0B000000U;
    }
    sSublistLastSpillWords = (u32) (gu_list->current - base);
    gu_list->start = sHudSavedStart;
    gu_list->current = sHudSavedCurrent;
    gu_curr_context = sHudSavedContext;
    sHudCapturing = 0;
    sHudOverflow = 1;
    sSublistBase = NULL;
    sSublistWords = 0;
    onSpill = sHudOnSpill;
    sHudOnSpill = NULL;
    if (hasCommands) {
        sceGuCallList(cached);
        sDrawsUntilPublication = 1;
    }
    if (onSpill != NULL) {
        onSpill();
    }
}

__attribute__((noinline)) int PspGfxGuDevice_CheckHudCapacity(u32 reserveBytes) {
    unsigned int* base;
    unsigned int* limit;
    u32 reserveWords;

    if (!sHudCapturing) {
        return 1;
    }
    base = (unsigned int*) ((uintptr_t) sSublistBase | PSP_GU_UNCACHED_ALIAS);
    reserveWords = (reserveBytes + 3U) >> 2;
    if (reserveWords < PSP_GU_HUD_SUBLIST_GUARD) {
        reserveWords = PSP_GU_HUD_SUBLIST_GUARD;
    }
    if (reserveWords >= sSublistWords) {
        PspGfxGuDevice_SpillHudSublist();
        return 0;
    }
    limit = base + sSublistWords - reserveWords;
    if (gu_list->current >= limit) {
        PspGfxGuDevice_SpillHudSublist();
        return 0;
    }
    return 1;
}

int PspGfxGuDevice_BeginSublist(u32* cachedBase, u32 maxWords, void (*onSpill)(void)) {
    unsigned int* base;

    if (!sReady || !sFrameActive || sHudCapturing || (gu_curr_context != GU_DIRECT) ||
        (cachedBase == NULL) || (maxWords <= PSP_GU_HUD_SUBLIST_GUARD + 16)) {
        return 0;
    }
    sSublistBase = (unsigned int*) cachedBase;
    sSublistWords = maxWords;
    sHudSavedStart = gu_list->start;
    sHudSavedCurrent = gu_list->current;
    sHudSavedContext = gu_curr_context;
    sHudOnSpill = onSpill;
    base = (unsigned int*) ((uintptr_t) cachedBase | PSP_GU_UNCACHED_ALIAS);
    gu_list->start = base;
    gu_list->current = base;
    gu_curr_context = GU_CALL;
    sHudCapturing = 1;
    sHudOverflow = 0;
    sSublistLastSpillWords = 0;
    return 1;
}

int PspGfxGuDevice_EndSublist(u32* outWordsWritten) {
    unsigned int* cached = sSublistBase;
    unsigned int* base = (unsigned int*) ((uintptr_t) cached | PSP_GU_UNCACHED_ALIAS);
    unsigned int* limit = base + sSublistWords - 1;
    u32 words = 0;
    int valid;

    if (!sHudCapturing) {
        if (outWordsWritten) *outWordsWritten = 0;
        return 0;
    }
    valid = !sHudOverflow && (gu_list->current > base) && (gu_list->current < limit);
    if (valid) {
        *gu_list->current++ = 0x0B000000U;
        words = (u32) (gu_list->current - base);
    }
    gu_list->start = sHudSavedStart;
    gu_list->current = sHudSavedCurrent;
    gu_curr_context = sHudSavedContext;
    sHudCapturing = 0;
    sSublistBase = NULL;
    sSublistWords = 0;
    sHudOnSpill = NULL;
    if (valid) {
        sceGuCallList(cached);
        sDrawsUntilPublication = 1;
    }
    if (outWordsWritten) *outWordsWritten = words;
    return valid;
}

void PspGfxGuDevice_CallSublist(const void* cachedBase) {
    if (!sReady || !sFrameActive || sHudCapturing || (cachedBase == NULL)) {
        return;
    }
    sceGuCallList(cachedBase);
    sDrawsUntilPublication = 1;
}

int PspGfxGuDevice_IsSublistCapturing(void) {
    return sHudCapturing;
}

u32 PspGfxGuDevice_LastSpillWords(void) {
    return sSublistLastSpillWords;
}

u32* PspGfxGuDevice_WriteModelMatrix(const float* modelview) {
    const u32* src = (const u32*) modelview;
    u32* dst = (u32*) gu_list->current;
    u32* words = dst + 1;

    dst[0] = 0x3A000000U;
    dst[1] = 0x3B000000U | (src[0] >> 8);
    dst[2] = 0x3B000000U | (src[1] >> 8);
    dst[3] = 0x3B000000U | (src[2] >> 8);
    dst[4] = 0x3B000000U | (src[4] >> 8);
    dst[5] = 0x3B000000U | (src[5] >> 8);
    dst[6] = 0x3B000000U | (src[6] >> 8);
    dst[7] = 0x3B000000U | (src[8] >> 8);
    dst[8] = 0x3B000000U | (src[9] >> 8);
    dst[9] = 0x3B000000U | (src[10] >> 8);
    dst[10] = 0x3B000000U | (src[12] >> 8);
    dst[11] = 0x3B000000U | (src[13] >> 8);
    dst[12] = 0x3B000000U | (src[14] >> 8);
    gu_list->current = (unsigned int*) (dst + 13);
    return words;
}

void PspGfxGuDevice_PatchModelMatrix(u32* words, const float* modelview, float depthBiasZ) {
    const u32* src = (const u32*) modelview;
    u32 w11;

    words[0] = 0x3B000000U | (src[0] >> 8);
    words[1] = 0x3B000000U | (src[1] >> 8);
    words[2] = 0x3B000000U | (src[2] >> 8);
    words[3] = 0x3B000000U | (src[4] >> 8);
    words[4] = 0x3B000000U | (src[5] >> 8);
    words[5] = 0x3B000000U | (src[6] >> 8);
    words[6] = 0x3B000000U | (src[8] >> 8);
    words[7] = 0x3B000000U | (src[9] >> 8);
    words[8] = 0x3B000000U | (src[10] >> 8);
    words[9] = 0x3B000000U | (src[12] >> 8);
    words[10] = 0x3B000000U | (src[13] >> 8);
    if (depthBiasZ != 0.0f) {
        union {
            float f;
            u32 u;
        } z;
        z.f = modelview[14] + depthBiasZ;
        w11 = 0x3B000000U | (z.u >> 8);
    } else {
        w11 = 0x3B000000U | (src[14] >> 8);
    }
    words[11] = w11;
}

int PspGfxGuDevice_BeginHudSublist(void (*onSpill)(void)) {
    if (sHudSublist == NULL) {
        sHudSublist = (unsigned int*) memalign(64, PSP_GU_HUD_SUBLIST_WORDS * sizeof(unsigned int));
        if (sHudSublist == NULL) {
            return 0;
        }
    }
    return PspGfxGuDevice_BeginSublist((u32*) sHudSublist, PSP_GU_HUD_SUBLIST_WORDS, onSpill);
}

int PspGfxGuDevice_EndHudSublist(void) {
    return PspGfxGuDevice_EndSublist(NULL);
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
    sSublistBase = NULL;
    sSublistWords = 0;
    sHudOnSpill = NULL;
}

void PspGfxGuDevice_ReplayHudSublist(void) {
    if (!sReady || !sFrameActive || sHudCapturing || (sHudSublist == NULL)) {
        return;
    }
    sceGuCallList(sHudSublist);
    sDrawsUntilPublication = 1;
}

// Reverse clip Z and its viewport scale together so depth tests stay unchanged
void PspGfxGuDevice_SetFarClip(const float* projection, int enabled) {
    const float scale = (PSP_GU_DEPTH_NEAR + PSP_GU_DEPTH_FAR) / 2 - PSP_GU_DEPTH_NEAR;
    float reversed[16] __attribute__((aligned(16)));
    u32 i;

    if (enabled) {
        __builtin_memcpy(reversed, projection, sizeof(reversed));
        for (i = 2; i < 16; i += 4) reversed[i] = -reversed[i];
        projection = reversed;
    }
    sceGuSetMatrix(GU_PROJECTION, (const ScePspFMatrix4*) projection);
    sceGuSendCommandf(PSP_GU_VIEWPORT_Z_SCALE, enabled ? -scale : scale);
}
