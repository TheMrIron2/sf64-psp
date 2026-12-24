#include <n64psp/display.h>

#include "src/psp/gfx/gfx_psp_backend.h"
#include "src/psp/gfx/gfx_psp_backend_impl.h"
#include "src/psp/gfx/gfx_psp_backend_gu.h"
#include "src/psp/display.h"
#include "src/psp/gfx/gfx_psp_gu_device.h"

typedef struct {
    unsigned int* start;
    unsigned int* current;
    int parent_context;
} PspGfxGuBackendList;

extern PspGfxGuBackendList* gu_list;

u32* gPspGfxGuModelWords;

static inline u32 psp_gfx_gu_f24_word(u32 bits, u32 expAdd) {
    return (bits & 0x7F800000U) ? ((bits >> 8) + expAdd) : (bits >> 8);
}

static inline void psp_gfx_gu_write_model_inline(const float* modelview, int compact) {
    const u32* src = (const u32*) modelview;
    u32* dst = (u32*) gu_list->current;
    u32 expAdd = compact ? (15U << 15) : 0;

    dst[0] = 0x3A000000U;
    dst[1] = 0x3B000000U | psp_gfx_gu_f24_word(src[0], expAdd);
    dst[2] = 0x3B000000U | psp_gfx_gu_f24_word(src[1], expAdd);
    dst[3] = 0x3B000000U | psp_gfx_gu_f24_word(src[2], expAdd);
    dst[4] = 0x3B000000U | psp_gfx_gu_f24_word(src[4], expAdd);
    dst[5] = 0x3B000000U | psp_gfx_gu_f24_word(src[5], expAdd);
    dst[6] = 0x3B000000U | psp_gfx_gu_f24_word(src[6], expAdd);
    dst[7] = 0x3B000000U | psp_gfx_gu_f24_word(src[8], expAdd);
    dst[8] = 0x3B000000U | psp_gfx_gu_f24_word(src[9], expAdd);
    dst[9] = 0x3B000000U | psp_gfx_gu_f24_word(src[10], expAdd);
    dst[10] = 0x3B000000U | (src[12] >> 8);
    dst[11] = 0x3B000000U | (src[13] >> 8);
    dst[12] = 0x3B000000U | (src[14] >> 8);
    gu_list->current = (unsigned int*) (dst + 13);
    gPspGfxGuModelWords = dst + 1;
}
#include "src/psp/gfx/gfx_psp_gu_texture.h"
#include "src/psp/profiler.h"
#include "macros.h"

#include <math.h>
#include <pspkernel.h>
#include <pspgu.h>
#include <string.h>

#define PSP_GFX_GU_N64_WIDTH 320.0f
#define PSP_GFX_GU_N64_HEIGHT 240.0f
#define PSP_GFX_GU_LIST_DRAW_RESERVE 4096U
#define PSP_GFX_GU_DEPTH_FUNC GU_GEQUAL
#define PSP_GFX_GU_RESERVATION_SLOTS 64
#define PSP_GFX_GU_ALPHA_HALF 127
#define PSP_GFX_GU_FIXED_ONE 0x00FFFFFFU
#define PSP_GFX_GU_REPLAY_CACHE_DRAWS 128
#define PSP_GFX_GU_REPLAY_CACHE_VERTICES 8192

typedef struct {
    u32 color;
    float x;
    float y;
    float z;
} PspGfxGuColorVertex;

typedef char PspGfxGuColorVertexSizeCheck[(sizeof(PspGfxGuColorVertex) == 16) ? 1 : -1];

typedef struct {
    float u;
    float v;
    u32 color;
    float x;
    float y;
    float z;
} PspGfxGuTextureVertex;

typedef char PspGfxGuTextureVertexSizeCheck[(sizeof(PspGfxGuTextureVertex) == 24) ? 1 : -1];

typedef struct {
    PspGfxVertex* vertices;
    u32 capacity;
    u32 token;
    u32 frame;
    int active;
} PspGfxGuReservation;

static const ScePspFMatrix4 sPspGfxGuIdentityMatrix __attribute__((aligned(16))) = {
    { 1.0f, 0.0f, 0.0f, 0.0f },
    { 0.0f, 1.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 1.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 1.0f },
};

static PspGfxGuReservation sPspGfxGuReservations[PSP_GFX_GU_RESERVATION_SLOTS];
static u32 sPspGfxGuReservationFrame;
static u32 sPspGfxGuReservationToken;
static u32 sPspGfxGuReservationNextSlot;
static int sPspGfxGuReservationFrameActive;
static u32 sPspGfxGuListLimitBytes;
static s16 sPspGfxGuHudAnchorX;
static s16 sPspGfxGuHudAnchorY;
static float sPspGfxGuScissorUlx;
static float sPspGfxGuScissorUly;
static float sPspGfxGuScissorLrx;
static float sPspGfxGuScissorLry;
static int sPspGfxGuScissorEnabled;

typedef struct {
    int valid;
    int viewportValid;
    int viewportPolicyValid;
    PspGfxViewportPolicy viewportPolicy;
    int viewportOffsetX;
    int viewportOffsetY;
    int viewportX;
    int viewportY;
    int viewportWidth;
    int viewportHeight;
    int textureValid;
    int textureBound;
    int texturePsm;
    const void* textureClut;
    PspGfxTextureHandle texture;
    int textureFunction;
    u32 textureEnvColor;
    int textureWrapS;
    int textureWrapT;
    int texturePointFilter;
    int textureEnabled;
    int alphaTestEnabled;
    int alphaTestReference;
    int alphaTestReferenceValid;
    int blendEnabled;
    int blendPremultiplied;
    int blendFuncValid;
    int depthTestEnabled;
    int depthFunction;
    int depthFunctionValid;
    int depthWrite;
    int fogValid;
    int fogParamsValid;
    int fogEnabled;
    u32 fogColor;
    float fogColorF[4];
    float fogStart;
    float fogEnd;
    int lightingEnabled;
#if PSP_GFX_BACKEND_GU
    int meshLightingValid;
    u32 meshLightingSerial;
    PspGfxGuMeshLighting meshLighting;
    int meshStateValid;
    int meshCullFront;
    int meshCullBack;
    int meshFogEnabled;
#endif
    int cullEnabled;
    int frontFaceValid;
    int frontFace;
    int clipPlanesEnabled;
    int shadeModel;
    int texUvCustom;
    float texScaleS;
    float texScaleT;
    float texOffsetS;
    float texOffsetT;
    int matrixValid;
    int projectionIdentity;
    const float* projectionMatrix;
    u32 projectionSerial;
    int viewModelIdentity;
} PspGfxGuStateCache;

static PspGfxGuStateCache sPspGfxGuState;

typedef enum {
    PSP_GFX_GU_REPLAY_TRIANGLES,
    PSP_GFX_GU_REPLAY_SPRITES,
    PSP_GFX_GU_REPLAY_SOLID_RECT,
    PSP_GFX_GU_REPLAY_FOG,
} PspGfxGuReplayType;

typedef struct {
    PspGfxGuReplayType type;
    u32 first;
    u32 count;
    PspGfxDrawState state;
    float fogColor[4];
    float projection[16];
    PspGfxFogDrawState fogState;
    float fogProjection[16];
    float ulx;
    float uly;
    float lrx;
    float lry;
    u32 color;
    int blend;
    PspGfxViewportPolicy viewport;
    float scissorUlx;
    float scissorUly;
    float scissorLrx;
    float scissorLry;
    int scissorEnabled;
    s16 hudAnchorX;
    s16 hudAnchorY;
} PspGfxGuReplayPacket;

static PspGfxGuReplayPacket sPspGfxGuReplayPackets[PSP_GFX_GU_REPLAY_CACHE_DRAWS];
static PspGfxVertex sPspGfxGuReplayVertices[PSP_GFX_GU_REPLAY_CACHE_VERTICES] __attribute__((aligned(16)));
static PspGfxFogVertex sPspGfxGuReplayFogVertices[PSP_GFX_GU_REPLAY_CACHE_VERTICES] __attribute__((aligned(16)));
static u32 sPspGfxGuReplayPacketCount;
static u32 sPspGfxGuReplayVertexCount;
static u32 sPspGfxGuReplayFogVertexCount;
static int sPspGfxGuReplayCapturing;
static int sPspGfxGuReplayReady;
static int sPspGfxGuReplayCaptureFailed;
static int sPspGfxGuReplayActive;

static void psp_gfx_gu_replay_clear(void) {
    sPspGfxGuReplayCapturing = 0;
    sPspGfxGuReplayReady = 0;
    sPspGfxGuReplayPacketCount = 0;
    sPspGfxGuReplayVertexCount = 0;
    sPspGfxGuReplayFogVertexCount = 0;
    sPspGfxGuReplayCaptureFailed = 0;
}

static void psp_gfx_gu_replay_capture_failed(void) {
    sPspGfxGuReplayCaptureFailed = 1;
    sPspGfxGuReplayReady = 0;
}

static void psp_gfx_gu_replay_note_draw_failure(void) {
    if (sPspGfxGuReplayCapturing && !sPspGfxGuReplayActive) {
        psp_gfx_gu_replay_capture_failed();
    }
}

static void psp_gfx_gu_replay_context(PspGfxGuReplayPacket* packet) {
    packet->scissorUlx = sPspGfxGuScissorUlx;
    packet->scissorUly = sPspGfxGuScissorUly;
    packet->scissorLrx = sPspGfxGuScissorLrx;
    packet->scissorLry = sPspGfxGuScissorLry;
    packet->scissorEnabled = sPspGfxGuScissorEnabled;
    packet->hudAnchorX = sPspGfxGuHudAnchorX;
    packet->hudAnchorY = sPspGfxGuHudAnchorY;
}

static void psp_gfx_gu_replay_draw_state(PspGfxGuReplayPacket* packet, const PspGfxDrawState* state) {
    packet->state = *state;
    if (state->fogColor != NULL) {
        memcpy(packet->fogColor, state->fogColor, sizeof(packet->fogColor));
        packet->state.fogColor = packet->fogColor;
    } else {
        packet->state.fogColor = NULL;
    }
    if (state->projectionMatrix != NULL) {
        memcpy(packet->projection, state->projectionMatrix, sizeof(packet->projection));
        packet->state.projectionMatrix = packet->projection;
    } else {
        packet->state.projectionMatrix = NULL;
    }
}

static void psp_gfx_gu_state_invalidate(void) {
    memset(&sPspGfxGuState, 0, sizeof(sPspGfxGuState));
}

static void psp_gfx_gu_set_capability(int capability, int enabled, int* cached) {
    if (sPspGfxGuState.valid && (*cached == enabled)) {
        return;
    }
    if (enabled) {
        sceGuEnable(capability);
    } else {
        sceGuDisable(capability);
    }
    *cached = enabled;
}

static void psp_gfx_gu_replay_capture_colored(const PspGfxVertex* vertices, u32 vertexCount,
                                               const PspGfxDrawState* state, PspGfxGuReplayType type) {
    PspGfxGuReplayPacket* packet;

    if (!sPspGfxGuReplayCapturing || sPspGfxGuReplayActive) {
        return;
    }
    if ((sPspGfxGuReplayPacketCount >= PSP_GFX_GU_REPLAY_CACHE_DRAWS) ||
        (vertexCount > (PSP_GFX_GU_REPLAY_CACHE_VERTICES - sPspGfxGuReplayVertexCount))) {
        psp_gfx_gu_replay_capture_failed();
        return;
    }
    packet = &sPspGfxGuReplayPackets[sPspGfxGuReplayPacketCount++];
    packet->type = type;
    packet->first = sPspGfxGuReplayVertexCount;
    packet->count = vertexCount;
    psp_gfx_gu_replay_draw_state(packet, state);
    psp_gfx_gu_replay_context(packet);
    memcpy(&sPspGfxGuReplayVertices[sPspGfxGuReplayVertexCount], vertices,
           vertexCount * sizeof(*vertices));
    sPspGfxGuReplayVertexCount += vertexCount;
}

static void psp_gfx_gu_replay_capture_fog(const PspGfxFogVertex* vertices, u32 vertexCount,
                                           const PspGfxFogDrawState* state) {
    PspGfxGuReplayPacket* packet;

    if (!sPspGfxGuReplayCapturing || sPspGfxGuReplayActive) {
        return;
    }
    if ((sPspGfxGuReplayPacketCount >= PSP_GFX_GU_REPLAY_CACHE_DRAWS) ||
        (vertexCount > (PSP_GFX_GU_REPLAY_CACHE_VERTICES - sPspGfxGuReplayFogVertexCount))) {
        psp_gfx_gu_replay_capture_failed();
        return;
    }
    packet = &sPspGfxGuReplayPackets[sPspGfxGuReplayPacketCount++];
    packet->type = PSP_GFX_GU_REPLAY_FOG;
    packet->first = sPspGfxGuReplayFogVertexCount;
    packet->count = vertexCount;
    packet->fogState = *state;
    if (state->projectionMatrix != NULL) {
        memcpy(packet->fogProjection, state->projectionMatrix, sizeof(packet->fogProjection));
        packet->fogState.projectionMatrix = packet->fogProjection;
    } else {
        packet->fogState.projectionMatrix = NULL;
    }
    psp_gfx_gu_replay_context(packet);
    memcpy(&sPspGfxGuReplayFogVertices[sPspGfxGuReplayFogVertexCount], vertices,
           vertexCount * sizeof(*vertices));
    sPspGfxGuReplayFogVertexCount += vertexCount;
}

static int psp_gfx_gu_replay_textures_valid(void) {
    u32 i;

    for (i = 0; i < sPspGfxGuReplayPacketCount; i++) {
        const PspGfxGuReplayPacket* packet = &sPspGfxGuReplayPackets[i];
        const void* pixels;
        u32 width;
        u32 height;
        int psm;

        if (((packet->type == PSP_GFX_GU_REPLAY_TRIANGLES) ||
             (packet->type == PSP_GFX_GU_REPLAY_SPRITES)) &&
            PspGfxTextureHandle_IsValid(packet->state.texture) &&
            !PspGfxGuTexture_Resolve(packet->state.texture, &pixels, &width, &height, &psm, NULL)) {
            return 0;
        }
    }
    return 1;
}

static void psp_gfx_gu_replay_restore_context(const PspGfxGuReplayPacket* packet) {
    PspGfxBackendGu_SetHudAnchor(packet->hudAnchorX, packet->hudAnchorY);
    if (packet->scissorEnabled) {
        PspGfxBackendGu_SetScissor(packet->scissorUlx, packet->scissorUly, packet->scissorLrx, packet->scissorLry);
    } else {
        PspGfxBackendGu_ClearScissor();
    }
}

static void psp_gfx_gu_apply_viewport(const n64psp_display_config* display, int x, int y, int width, int height) {
    int offsetX = 2048 - (display->framebuffer_width / 2);
    int offsetY = 2048 - (display->framebuffer_height / 2);
    int viewportX = offsetX + x + (width / 2);
    int viewportY = offsetY + y + (height / 2);

    if (!sPspGfxGuState.viewportValid || (sPspGfxGuState.viewportOffsetX != offsetX) ||
        (sPspGfxGuState.viewportOffsetY != offsetY)) {
        sceGuOffset(offsetX, offsetY);
        sPspGfxGuState.viewportOffsetX = offsetX;
        sPspGfxGuState.viewportOffsetY = offsetY;
    }
    if (!sPspGfxGuState.viewportValid || (sPspGfxGuState.viewportX != viewportX) ||
        (sPspGfxGuState.viewportY != viewportY) || (sPspGfxGuState.viewportWidth != width) ||
        (sPspGfxGuState.viewportHeight != height)) {
        sceGuViewport(viewportX, viewportY, width, height);
        sPspGfxGuState.viewportX = viewportX;
        sPspGfxGuState.viewportY = viewportY;
        sPspGfxGuState.viewportWidth = width;
        sPspGfxGuState.viewportHeight = height;
    }
    sPspGfxGuState.viewportValid = 1;
}

static int psp_gfx_gu_is_hud_anchor_viewport(PspGfxViewportPolicy policy) {
    return ((policy >= PSP_GFX_VIEWPORT_HUD_TOP_LEFT) && (policy <= PSP_GFX_VIEWPORT_HUD_TOP_CENTER)) ||
           (policy == PSP_GFX_VIEWPORT_HUD_SCALED_TOP_LEFT) ||
           (policy == PSP_GFX_VIEWPORT_HUD_SCALED_BOTTOM_RIGHT);
}

static PspGfxViewportPolicy psp_gfx_gu_effective_viewport(PspGfxViewportPolicy policy,
                                                           n64psp_display_mode mode) {
    if (policy == PSP_GFX_VIEWPORT_WIDE_UI ||
        (policy == PSP_GFX_VIEWPORT_CENTERED_UI && mode != N64PSP_DISPLAY_PSP_480X272))
        return PSP_GFX_VIEWPORT_FULL;
    return policy;
}

int PspGfxBackendGu_MeshViewportSupported(PspGfxViewportPolicy policy) {
    if (policy == PSP_GFX_VIEWPORT_FULL) return 1;
    return policy == PSP_GFX_VIEWPORT_CENTERED_UI &&
           psp_gfx_gu_effective_viewport(policy, PspDisplay_GetConfig()->mode) == PSP_GFX_VIEWPORT_FULL;
}

static int psp_gfx_gu_select_viewport(PspGfxViewportPolicy policy) {
    const n64psp_display_config* display;
    int x;
    int y;
    int width;
    int height;

    if (sPspGfxGuState.viewportValid && sPspGfxGuState.viewportPolicyValid &&
        (sPspGfxGuState.viewportPolicy == policy) && !psp_gfx_gu_is_hud_anchor_viewport(policy)) {
        return 1;
    }
    display = PspDisplay_GetConfig();
    sPspGfxGuState.viewportPolicy = policy;
    sPspGfxGuState.viewportPolicyValid = 1;

    policy = psp_gfx_gu_effective_viewport(policy, display->mode);

    if (policy == PSP_GFX_VIEWPORT_NATIVE_HUD) {
        x = ((int) display->framebuffer_width - 320) / 2;
        y = ((int) display->framebuffer_height - 240) / 2;
        width = 320;
        height = 240;
    } else if (psp_gfx_gu_is_hud_anchor_viewport(policy)) {
        int scaledWidth = display->ui_viewport_width;
        int scaledHeight = display->ui_viewport_height;
        int forceScaled = (policy == PSP_GFX_VIEWPORT_HUD_SCALED_TOP_LEFT) ||
                          (policy == PSP_GFX_VIEWPORT_HUD_SCALED_BOTTOM_RIGHT);
        int left = display->viewport_x;
        int top = display->viewport_y;
        int right = display->viewport_x + display->viewport_width;
        int bottom = display->viewport_y + display->viewport_height;

        width = (PspDisplay_IsUiScalingEnabled() || forceScaled) ? scaledWidth : 320;
        height = (PspDisplay_IsUiScalingEnabled() || forceScaled) ? scaledHeight : 240;
        x = (left + right - width) / 2;
        y = top;

        if (display->mode == N64PSP_DISPLAY_PSP_480X272) {
            left = top = 0;
            right = display->framebuffer_width;
            bottom = display->framebuffer_height;
        }
        if ((policy == PSP_GFX_VIEWPORT_HUD_TOP_LEFT) || (policy == PSP_GFX_VIEWPORT_HUD_BOTTOM_LEFT) ||
            (policy == PSP_GFX_VIEWPORT_HUD_SCALED_TOP_LEFT)) {
            x = left;
        }
        if ((policy == PSP_GFX_VIEWPORT_HUD_TOP_RIGHT) || (policy == PSP_GFX_VIEWPORT_HUD_BOTTOM_RIGHT) ||
            (policy == PSP_GFX_VIEWPORT_HUD_SCALED_BOTTOM_RIGHT)) {
            x = right - width;
        }
        if ((policy == PSP_GFX_VIEWPORT_HUD_BOTTOM_LEFT) || (policy == PSP_GFX_VIEWPORT_HUD_BOTTOM_RIGHT) ||
            (policy == PSP_GFX_VIEWPORT_HUD_SCALED_BOTTOM_RIGHT)) {
            y = bottom - height;
        }
        if (!PspDisplay_IsUiScalingEnabled() && !forceScaled) {
            float targetX;
            float targetY;

            if ((policy == PSP_GFX_VIEWPORT_HUD_TOP_LEFT) || (policy == PSP_GFX_VIEWPORT_HUD_BOTTOM_LEFT)) {
                targetX = left + sPspGfxGuHudAnchorX * ((float) scaledWidth / 320.0f);
            } else if ((policy == PSP_GFX_VIEWPORT_HUD_TOP_RIGHT) ||
                       (policy == PSP_GFX_VIEWPORT_HUD_BOTTOM_RIGHT)) {
                targetX = right - (320 - sPspGfxGuHudAnchorX) * ((float) scaledWidth / 320.0f);
            } else {
                targetX = (left + right) * 0.5f + (sPspGfxGuHudAnchorX - 160) * ((float) scaledWidth / 320.0f);
            }
            if ((policy == PSP_GFX_VIEWPORT_HUD_BOTTOM_LEFT) ||
                (policy == PSP_GFX_VIEWPORT_HUD_BOTTOM_RIGHT)) {
                targetY = bottom - (240 - sPspGfxGuHudAnchorY) * ((float) scaledHeight / 240.0f);
            } else {
                targetY = top + sPspGfxGuHudAnchorY * ((float) scaledHeight / 240.0f);
            }
            x = (int) roundf(targetX) - sPspGfxGuHudAnchorX;
            y = (int) roundf(targetY) - sPspGfxGuHudAnchorY;
        }
    } else if (policy == PSP_GFX_VIEWPORT_CENTERED_UI) {
        x = display->ui_viewport_x;
        y = display->ui_viewport_y;
        width = display->ui_viewport_width;
        height = display->ui_viewport_height;
    } else {
        x = display->viewport_x;
        y = display->viewport_y;
        width = display->viewport_width;
        height = display->viewport_height;
    }

    psp_gfx_gu_apply_viewport(display, x, y, width, height);
    return 1;
}

static u8 psp_gfx_gu_float_to_u8(float value) {
    if (value <= 0.0f) {
        return 0;
    }
    if (value >= 1.0f) {
        return 255;
    }
    return (u8) ((value * 255.0f) + 0.5f);
}

static u32 psp_gfx_gu_fog_color(const float* color) {
    return GU_RGBA(psp_gfx_gu_float_to_u8(color[0]), psp_gfx_gu_float_to_u8(color[1]),
                   psp_gfx_gu_float_to_u8(color[2]), psp_gfx_gu_float_to_u8(color[3]));
}

static void psp_gfx_gu_prepare_native_fog(const PspGfxDrawState* state) {
    int enabled = state->fog && !state->pretransformed && (state->fogColor != NULL) &&
                  (state->fogEnd > state->fogStart);

    if (enabled) {
        if (!sPspGfxGuState.fogParamsValid ||
            (sPspGfxGuState.fogStart != state->fogStart) || (sPspGfxGuState.fogEnd != state->fogEnd) ||
            (sPspGfxGuState.fogColorF[0] != state->fogColor[0]) ||
            (sPspGfxGuState.fogColorF[1] != state->fogColor[1]) ||
            (sPspGfxGuState.fogColorF[2] != state->fogColor[2]) ||
            (sPspGfxGuState.fogColorF[3] != state->fogColor[3])) {
            u32 color = psp_gfx_gu_fog_color(state->fogColor);

            if (!sPspGfxGuState.fogParamsValid ||
                (sPspGfxGuState.fogColor != color) || (sPspGfxGuState.fogStart != state->fogStart) ||
                (sPspGfxGuState.fogEnd != state->fogEnd)) {
                sceGuFog(state->fogStart, state->fogEnd, color);
            }
            sPspGfxGuState.fogColor = color;
            sPspGfxGuState.fogColorF[0] = state->fogColor[0];
            sPspGfxGuState.fogColorF[1] = state->fogColor[1];
            sPspGfxGuState.fogColorF[2] = state->fogColor[2];
            sPspGfxGuState.fogColorF[3] = state->fogColor[3];
            sPspGfxGuState.fogStart = state->fogStart;
            sPspGfxGuState.fogEnd = state->fogEnd;
            sPspGfxGuState.fogParamsValid = 1;
        }
    }
    psp_gfx_gu_set_capability(GU_FOG, enabled, &sPspGfxGuState.fogEnabled);
    sPspGfxGuState.fogValid = 1;
}

static void psp_gfx_gu_set_matrices(const PspGfxDrawState* state, const float* modelview, int compactModel) {
    int identity = state->pretransformed || (state->projectionMatrix == NULL);

    if (!sPspGfxGuState.matrixValid || (sPspGfxGuState.projectionIdentity != identity) ||
        (!identity && ((sPspGfxGuState.projectionMatrix != state->projectionMatrix) ||
                       (sPspGfxGuState.projectionSerial != state->projectionSerial)))) {
        if (identity) {
            sceGuSetMatrix(GU_PROJECTION, &sPspGfxGuIdentityMatrix);
        } else {
            sceGuSetMatrix(GU_PROJECTION, (const ScePspFMatrix4*) state->projectionMatrix);
        }
    }
    if (!sPspGfxGuState.matrixValid) {
        sceGuSetMatrix(GU_VIEW, &sPspGfxGuIdentityMatrix);
    }
    if (!sPspGfxGuState.matrixValid || (sPspGfxGuState.viewModelIdentity != (modelview == NULL))) {
        if (modelview != NULL && compactModel) {
            psp_gfx_gu_write_model_inline(modelview, 1);
        } else {
            sceGuSetMatrix(GU_MODEL, modelview != NULL ? (const ScePspFMatrix4*) modelview : &sPspGfxGuIdentityMatrix);
        }
    }
    sPspGfxGuState.projectionIdentity = identity;
    sPspGfxGuState.projectionMatrix = state->projectionMatrix;
    sPspGfxGuState.projectionSerial = state->projectionSerial;
    sPspGfxGuState.viewModelIdentity = modelview == NULL;
    sPspGfxGuState.matrixValid = 1;
}

static __attribute__((noinline)) void psp_gfx_gu_load_clut(const void* clut) {
    sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
    sceGuClutLoad(32, clut);
    sPspGfxGuState.textureClut = clut;
}

static int psp_gfx_gu_prepare_texture(const PspGfxDrawState* state) {
    const void* pixels;
    const void* textureClut;
    u32 width;
    u32 height;
    int texturePsm;
    int wrapS;
    int wrapT;
    int textureFunction;
    int pointFilter = state->pointFilter != 0;

    if (!PspGfxGuTexture_Resolve(state->texture, &pixels, &width, &height, &texturePsm, &textureClut)) {
        return 0;
    }

    wrapS = (state->wrapS == PSP_GFX_WRAP_CLAMP) ? GU_CLAMP : GU_REPEAT;
    wrapT = (state->wrapT == PSP_GFX_WRAP_CLAMP) ? GU_CLAMP : GU_REPEAT;
    if (state->textureEnv == PSP_GFX_TEX_BLEND) {
        textureFunction = GU_TFX_BLEND;
    } else if (state->textureEnv == PSP_GFX_TEX_MODULATE) {
        textureFunction = GU_TFX_MODULATE;
    } else {
        textureFunction = GU_TFX_REPLACE;
    }

    if ((textureClut != NULL) && (sPspGfxGuState.textureClut != textureClut)) {
        psp_gfx_gu_load_clut(textureClut);
    }
    if (!sPspGfxGuState.textureValid || (sPspGfxGuState.texturePsm != texturePsm)) {
        sceGuTexMode(texturePsm, 0, 0, 1);
        sPspGfxGuState.texturePsm = texturePsm;
    }
    if (!sPspGfxGuState.textureValid) {
        sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
        sceGuTexLevelMode(GU_TEXTURE_CONST, 0.0f);
        sceGuTexScale(1.0f, 1.0f);
        sceGuTexOffset(0.0f, 0.0f);
    }
    if (!sPspGfxGuState.textureValid || !sPspGfxGuState.textureBound ||
        !PspGfxTextureHandle_Equals(sPspGfxGuState.texture, state->texture)) {
        PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_TEXTURE_UPLOAD);
        sceGuTexImage(0, (int) width, (int) height, (int) width, pixels);
        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_TEXTURE_UPLOAD);
        sPspGfxGuState.texture = state->texture;
        sPspGfxGuState.textureBound = 1;
    }
    if (!sPspGfxGuState.textureValid || (sPspGfxGuState.textureFunction != textureFunction)) {
        sceGuTexFunc(textureFunction, GU_TCC_RGBA);
        sPspGfxGuState.textureFunction = textureFunction;
    }
    if (!sPspGfxGuState.textureValid || (sPspGfxGuState.textureEnvColor != state->textureEnvColor)) {
        sceGuTexEnvColor(state->textureEnvColor & 0x00FFFFFFU);
        sPspGfxGuState.textureEnvColor = state->textureEnvColor;
    }
    if (!sPspGfxGuState.textureValid || (sPspGfxGuState.textureWrapS != wrapS) ||
        (sPspGfxGuState.textureWrapT != wrapT)) {
        sceGuTexWrap(wrapS, wrapT);
        sPspGfxGuState.textureWrapS = wrapS;
        sPspGfxGuState.textureWrapT = wrapT;
    }
    if (!sPspGfxGuState.textureValid || (sPspGfxGuState.texturePointFilter != pointFilter)) {
        sceGuTexFilter(pointFilter ? GU_NEAREST : GU_LINEAR, pointFilter ? GU_NEAREST : GU_LINEAR);
        sPspGfxGuState.texturePointFilter = pointFilter;
    }
    sPspGfxGuState.textureValid = 1;
    return 1;
}

static void psp_gfx_gu_load_identity(void) {
    sceGuSetMatrix(GU_PROJECTION, &sPspGfxGuIdentityMatrix);
    sceGuSetMatrix(GU_VIEW, &sPspGfxGuIdentityMatrix);
    sceGuSetMatrix(GU_MODEL, &sPspGfxGuIdentityMatrix);
}

static __attribute__((noinline)) void psp_gfx_gu_on_hud_spill(void) {
    sPspGfxGuListLimitBytes = gPspGfxGuListBytes;
    psp_gfx_gu_state_invalidate();
}

static __attribute__((noinline)) int psp_gfx_gu_spill_and_check_list(u32 bytes) {
    int checkedListBytes;
    u32 listBytes;

    if (sPspGfxGuListLimitBytes == gPspGfxGuListBytes) {
        return 0;
    }
    PspGfxGuDevice_SpillHudSublist();
    checkedListBytes = sceGuCheckList();
    if (checkedListBytes < 0) {
        return 0;
    }
    listBytes = (u32) checkedListBytes;
    return (listBytes <= gPspGfxGuListBytes) &&
           (bytes <= (gPspGfxGuListBytes - listBytes)) &&
           (PSP_GFX_GU_LIST_DRAW_RESERVE <= (gPspGfxGuListBytes - listBytes - bytes));
}

static void* psp_gfx_gu_alloc_vertices(u32 vertexCount, u32 vertexSize) {
    u32 bytes;
    u32 listBytes;
    int checkedListBytes;
    void* vertices;

    if ((vertexCount == 0) || (vertexSize == 0) || (vertexCount > (0x7FFFFFFFU / vertexSize))) {
        return NULL;
    }

    bytes = vertexCount * vertexSize;
    checkedListBytes = sceGuCheckList();
    if (checkedListBytes < 0) {
        return NULL;
    }

    listBytes = (u32) checkedListBytes;
    if ((listBytes > sPspGfxGuListLimitBytes) ||
        (bytes > (sPspGfxGuListLimitBytes - listBytes)) ||
        (PSP_GFX_GU_LIST_DRAW_RESERVE > (sPspGfxGuListLimitBytes - listBytes - bytes))) {
        if (!psp_gfx_gu_spill_and_check_list(bytes)) {
            return NULL;
        }
    }

    // GU returns uncached inline storage
    vertices = sceGuGetMemory((int) bytes);
    if (vertices == NULL) {
        return NULL;
    }

    return vertices;
}

static void psp_gfx_gu_count_vertex_copy(u32 bytes) {
#if PROFILE_PHASES || PSP_LOG_ENABLED
    int checkedListBytes = sceGuCheckList();
    u32 highWater = (checkedListBytes > 0) ? (u32) checkedListBytes : 0;

    PspProfiler_CountVertexStream(0, 0, 1, bytes, 0, 0, 0, gPspGfxGuListBytes, highWater, 0, 0, 0, 0);
    (void) highWater;
#endif
    (void) bytes;
}

static void psp_gfx_gu_count_reserved_vertex_draw(u32 vertexCount) {
#if PROFILE_PHASES || PSP_LOG_ENABLED
    int checkedListBytes = sceGuCheckList();
    u32 highWater = (checkedListBytes > 0) ? (u32) checkedListBytes : 0;

    PspProfiler_CountVertexStream(1, vertexCount, 0, 0, 0, 0, 0, gPspGfxGuListBytes, highWater, 0, 0, 0, 0);
    (void) highWater;
#endif
    (void) vertexCount;
}

void PspGfxBackendGu_BeginFrame(void) {
    u32 i;

    psp_gfx_gu_state_invalidate();
    sPspGfxGuReservationFrame++;
    if (sPspGfxGuReservationFrame == 0) {
        sPspGfxGuReservationFrame = 1;
    }
    for (i = 0; i < PSP_GFX_GU_RESERVATION_SLOTS; i++) {
        sPspGfxGuReservations[i].active = 0;
    }
    sPspGfxGuReservationNextSlot = 0;
    sPspGfxGuReservationFrameActive = 1;
    sPspGfxGuListLimitBytes = gPspGfxGuListBytes;
    sPspGfxGuScissorEnabled = 0;
}

void PspGfxBackendGu_EndFrame(void) {
    u32 i;

    sPspGfxGuReservationFrameActive = 0;
    for (i = 0; i < PSP_GFX_GU_RESERVATION_SLOTS; i++) {
        sPspGfxGuReservations[i].active = 0;
    }
}

static void psp_gfx_gu_prepare_alpha_blend(const PspGfxDrawState* state, int textured) {
    int alphaTest = textured && state->alphaTest;
    int blend = textured && state->blend;

    if (alphaTest) {
        int reference = (state->alphaTest > 1) ? PSP_GFX_GU_ALPHA_HALF : 0;

        if (!sPspGfxGuState.alphaTestReferenceValid ||
            (sPspGfxGuState.alphaTestReference != reference)) {
            sceGuAlphaFunc(GU_GREATER, reference, 0xFF);
            sPspGfxGuState.alphaTestReference = reference;
            sPspGfxGuState.alphaTestReferenceValid = 1;
        }
        psp_gfx_gu_set_capability(GU_ALPHA_TEST, 1, &sPspGfxGuState.alphaTestEnabled);
    } else {
        psp_gfx_gu_set_capability(GU_ALPHA_TEST, 0, &sPspGfxGuState.alphaTestEnabled);
    }

    psp_gfx_gu_set_capability(GU_BLEND, blend, &sPspGfxGuState.blendEnabled);
    if (blend && (!sPspGfxGuState.blendFuncValid ||
                  (sPspGfxGuState.blendPremultiplied != state->premultiplied))) {
        if (state->premultiplied) {
            sceGuBlendFunc(GU_ADD, GU_FIX, GU_ONE_MINUS_SRC_ALPHA, PSP_GFX_GU_FIXED_ONE, 0);
        } else {
            sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
        }
        sPspGfxGuState.blendPremultiplied = state->premultiplied;
        sPspGfxGuState.blendFuncValid = 1;
    }
}

static int psp_gfx_gu_prepare_colored_draw_with_model(const PspGfxDrawState* state, const float* modelview,
                                                     int lighting) {
    int textured;

#if PSP_GFX_BACKEND_GU
    sPspGfxGuState.meshStateValid = 0;
#endif
    if ((state == NULL) || !psp_gfx_gu_select_viewport(state->viewport)) {
        return 0;
    }

    textured = PspGfxTextureHandle_IsValid(state->texture);
    if (textured && !psp_gfx_gu_prepare_texture(state)) {
        return 0;
    }
    if (sPspGfxGuState.texUvCustom) {
        sceGuTexScale(1.0f, 1.0f);
        sceGuTexOffset(0.0f, 0.0f);
        sPspGfxGuState.texUvCustom = 0;
    }

    psp_gfx_gu_set_matrices(state, modelview, 0);
    psp_gfx_gu_set_capability(GU_DEPTH_TEST, state->depthTest, &sPspGfxGuState.depthTestEnabled);
    if (state->depthTest && (!sPspGfxGuState.depthFunctionValid ||
                             (sPspGfxGuState.depthFunction != PSP_GFX_GU_DEPTH_FUNC))) {
        sceGuDepthFunc(PSP_GFX_GU_DEPTH_FUNC);
        sPspGfxGuState.depthFunction = PSP_GFX_GU_DEPTH_FUNC;
        sPspGfxGuState.depthFunctionValid = 1;
    }
    if (!sPspGfxGuState.valid || (sPspGfxGuState.depthWrite != state->depthWrite)) {
        sceGuDepthMask(state->depthWrite ? GU_FALSE : GU_TRUE);
        sPspGfxGuState.depthWrite = state->depthWrite;
    }
    psp_gfx_gu_set_capability(GU_TEXTURE_2D, textured, &sPspGfxGuState.textureEnabled);
    psp_gfx_gu_prepare_alpha_blend(state, textured);
    psp_gfx_gu_prepare_native_fog(state);
    psp_gfx_gu_set_capability(GU_LIGHTING, lighting, &sPspGfxGuState.lightingEnabled);
    if (modelview == NULL) psp_gfx_gu_set_capability(GU_CULL_FACE, 0, &sPspGfxGuState.cullEnabled);
    psp_gfx_gu_set_capability(GU_CLIP_PLANES, 1, &sPspGfxGuState.clipPlanesEnabled);
    if (!sPspGfxGuState.valid || (sPspGfxGuState.shadeModel != GU_SMOOTH)) {
        sceGuShadeModel(GU_SMOOTH);
        sPspGfxGuState.shadeModel = GU_SMOOTH;
    }
    sPspGfxGuState.valid = 1;
    return 1;
}

static int psp_gfx_gu_prepare_colored_draw(const PspGfxDrawState* state) {
    return psp_gfx_gu_prepare_colored_draw_with_model(state, NULL, 0);
}

u32 PspGfxBackendGu_TextureDebugId(PspGfxTextureHandle handle) {
    return handle.opaque[0];
}

u32 PspGfxBackendGu_TextureDebugGeneration(PspGfxTextureHandle handle) {
    return handle.opaque[3];
}

int PspGfxBackendGu_TextureSupported(const PspGfxTextureRequest* request) {
    return PspGfxGuTexture_Supported(request);
}

int PspGfxBackendGu_FindTexture(const PspGfxTextureRequest* request, PspGfxTextureResult* result) {
    return PspGfxGuTexture_Find(request, result);
}

int PspGfxBackendGu_CreateTexture(const PspGfxTextureRequest* request, PspGfxTextureResult* result) {
    return PspGfxGuTexture_Create(request, result);
}

void PspGfxBackendGu_InvalidateRgba16Texture(const u16* pixels) {
    PspGfxGuTexture_InvalidateRgba16(pixels);
}

void PspGfxBackendGu_SetScissor(float ulx, float uly, float lrx, float lry) {
    const n64psp_display_config* display = PspDisplay_GetConfig();
    float scaleX = (float) display->viewport_width / PSP_GFX_GU_N64_WIDTH;
    float scaleY = (float) display->viewport_height / PSP_GFX_GU_N64_HEIGHT;
    int x0;
    int y0;
    int x1;
    int y1;

    if ((ulx == SCREEN_MARGIN) && (uly == SCREEN_MARGIN) &&
        (lrx == SCREEN_WIDTH - SCREEN_MARGIN) && (lry == SCREEN_HEIGHT - SCREEN_MARGIN)) {
        ulx = uly = 0.0f;
        lrx = PSP_GFX_GU_N64_WIDTH;
        lry = PSP_GFX_GU_N64_HEIGHT;
    }

    if (ulx < 0.0f) ulx = 0.0f;
    if (uly < 0.0f) uly = 0.0f;
    if (lrx > PSP_GFX_GU_N64_WIDTH) lrx = PSP_GFX_GU_N64_WIDTH;
    if (lry > PSP_GFX_GU_N64_HEIGHT) lry = PSP_GFX_GU_N64_HEIGHT;
    if ((lrx <= ulx) || (lry <= uly)) return;

    sPspGfxGuScissorUlx = ulx;
    sPspGfxGuScissorUly = uly;
    sPspGfxGuScissorLrx = lrx;
    sPspGfxGuScissorLry = lry;
    sPspGfxGuScissorEnabled = 1;

    x0 = display->viewport_x + (int) (ulx * scaleX);
    y0 = display->viewport_y + (int) (uly * scaleY);
    x1 = display->viewport_x + (int) ((lrx * scaleX) + 0.5f);
    y1 = display->viewport_y + (int) ((lry * scaleY) + 0.5f);
    if (sPspGfxGuListLimitBytes != gPspGfxGuListBytes) {
        PspGfxGuDevice_CheckHudCapacity(0);
    }
    sceGuScissor(x0, y0, x1 - x0, y1 - y0);
    sceGuEnable(GU_SCISSOR_TEST);
}

void PspGfxBackendGu_ClearScissor(void) {
    const n64psp_display_config* display = PspDisplay_GetConfig();

    sPspGfxGuScissorEnabled = 0;
    if (sPspGfxGuListLimitBytes != gPspGfxGuListBytes) {
        PspGfxGuDevice_CheckHudCapacity(0);
    }
    if (display->viewport_width != display->framebuffer_width ||
        display->viewport_height != display->framebuffer_height) {
        // keep world geometry out of the borders so 4:3 can use the guard band
        sceGuScissor(display->viewport_x, display->viewport_y, display->viewport_width, display->viewport_height);
        sceGuEnable(GU_SCISSOR_TEST);
        return;
    }
    sceGuDisable(GU_SCISSOR_TEST);
}

void PspGfxBackendGu_DrawTriangles(const PspGfxVertex* vertices, u32 vertexCount, const PspGfxDrawState* state) {
    void* guVertices;
    u32 drawFlags;
    u32 vertexSize;
    int textured;
    u32 i;
    u32 bytes;

    if ((vertices == NULL) || (vertexCount == 0) || ((vertexCount % 3) != 0) ||
        (state == NULL)) {
        return;
    }

    psp_gfx_gu_replay_capture_colored(vertices, vertexCount, state, PSP_GFX_GU_REPLAY_TRIANGLES);

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_STATE_SETUP);
    if (!psp_gfx_gu_prepare_colored_draw(state)) {
        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_STATE_SETUP);
        psp_gfx_gu_replay_note_draw_failure();
        return;
    }
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_STATE_SETUP);

    textured = PspGfxTextureHandle_IsValid(state->texture);
    vertexSize = textured ? sizeof(PspGfxGuTextureVertex) : sizeof(PspGfxGuColorVertex);
    drawFlags = GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D;
    if (textured) {
        drawFlags |= GU_TEXTURE_32BITF;
    }
    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);
    guVertices = psp_gfx_gu_alloc_vertices(vertexCount, vertexSize);
    if (guVertices == NULL) {
        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);
        psp_gfx_gu_replay_note_draw_failure();
        return;
    }

    for (i = 0; i < vertexCount; i++) {
        if (textured) {
            PspGfxGuTextureVertex* textureVertices = (PspGfxGuTextureVertex*) guVertices;

            textureVertices[i].u = vertices[i].u;
            textureVertices[i].v = vertices[i].v;
            textureVertices[i].color = vertices[i].color;
            textureVertices[i].x = vertices[i].x;
            textureVertices[i].y = vertices[i].y;
            textureVertices[i].z = vertices[i].z;
        } else {
            PspGfxGuColorVertex* colorVertices = (PspGfxGuColorVertex*) guVertices;

            colorVertices[i].color = vertices[i].color;
            colorVertices[i].x = vertices[i].x;
            colorVertices[i].y = vertices[i].y;
            colorVertices[i].z = vertices[i].z;
        }
    }

    bytes = vertexCount * vertexSize;
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_SUBMIT);
    sceGuDrawArray(GU_TRIANGLES, drawFlags, vertexCount, 0, guVertices);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_SUBMIT);
    PspProfiler_CountDrawCall(vertexCount);
    psp_gfx_gu_count_vertex_copy(bytes);
}

#if PSP_GFX_BACKEND_GU
int PspGfxBackendGu_MeshSideClipSupported(PspGfxViewportPolicy viewport) {
    // The viewport and scissor keep the guard band outside the displayed image
    return PspGfxBackendGu_MeshViewportSupported(viewport);
}

int PspGfxBackendGu_TerrainGuardLimits(PspGfxViewportPolicy policy, float side[2]) {
    const n64psp_display_config* display = PspDisplay_GetConfig();
    int centerX, centerY;

    if (psp_gfx_gu_effective_viewport(policy, display->mode) != PSP_GFX_VIEWPORT_FULL ||
        display->viewport_width <= 0 || display->viewport_height <= 0) return 0;
    centerX = 2048 - display->framebuffer_width / 2 + display->viewport_x + display->viewport_width / 2;
    centerY = 2048 - display->framebuffer_height / 2 + display->viewport_y + display->viewport_height / 2;

    // Leave room inside the GE screen range for projection rounding
    side[0] = (2016.0f - __builtin_fabsf((float)(centerX - 2048))) * 2.0f / display->viewport_width;
    side[1] = (2016.0f - __builtin_fabsf((float)(centerY - 2048))) * 2.0f / display->viewport_height;
    return side[0] > 1.0f && side[1] > 1.0f;
}

static __attribute__((noinline)) int psp_gfx_gu_spill_and_check_mesh(u32 count, u32 draws, u32 vertexSize) {
    int used;
    u32 available;

    if (sPspGfxGuListLimitBytes == gPspGfxGuListBytes) {
        return 0;
    }
    PspGfxGuDevice_SpillHudSublist();
    used = sceGuCheckList();
    if (!sPspGfxGuReservationFrameActive || used < 0 || (u32) used > gPspGfxGuListBytes) {
        return 0;
    }
    available = gPspGfxGuListBytes - (u32) used;
    if (count > available / vertexSize) {
        return 0;
    }
    available -= count * vertexSize;
    if (available < PSP_GFX_GU_LIST_DRAW_RESERVE || draws > (available - PSP_GFX_GU_LIST_DRAW_RESERVE) / 1024U) {
        return 0;
    }
    sPspGfxGuState.viewModelIdentity = -1;
    return 1;
}

static int psp_gfx_gu_begin_mesh(u32 count, u32 draws, u32 vertexSize) {
    int used = sceGuCheckList();
    u32 limitBytes = sPspGfxGuListLimitBytes;
    u32 available;
    if (!sPspGfxGuReservationFrameActive || used < 0) return 0;
    if ((u32) used > limitBytes) return psp_gfx_gu_spill_and_check_mesh(count, draws, vertexSize);
    available = limitBytes - (u32) used;
    if (count > available / vertexSize) return psp_gfx_gu_spill_and_check_mesh(count, draws, vertexSize);
    available -= count * vertexSize;
    if (available < PSP_GFX_GU_LIST_DRAW_RESERVE || draws > (available - PSP_GFX_GU_LIST_DRAW_RESERVE) / 1024U) {
        return psp_gfx_gu_spill_and_check_mesh(count, draws, vertexSize);
    }
    sPspGfxGuState.viewModelIdentity = -1;
    return 1;
}

void* PspGfxBackendGu_AllocateMeshVertices(u32 count, u32 draws, u32 vertexSize) {
    if (!count || !vertexSize || !psp_gfx_gu_begin_mesh(count, draws, vertexSize)) return NULL;
    return sceGuGetMemory((int) (count * vertexSize));
}

// the caller has already reserved the space with its draws
void* PspGfxBackendGu_CopyVertices(const void* vertices, u32 bytes) {
    void* copy = sceGuGetMemory((int) bytes);

    if (copy) __builtin_memcpy(copy, vertices, bytes);
    return copy;
}

int PspGfxBackendGu_BeginStaticMesh(u32 draws) {
    return psp_gfx_gu_begin_mesh(0, draws, 1);
}

u32* PspGfxBackendGu_SetBone(u32 index, const float* matrix) {
    const u32* src = (const u32*) matrix;
    u32* dst = (u32*) gu_list->current;
    u32 row;

    *dst++ = 0x2A000000U | (index * 12);
    for (row = 0; row < 4; row++, src += 4, dst += 3) {
        dst[0] = 0x2B000000U | (src[0] >> 8);
        dst[1] = 0x2B000000U | (src[1] >> 8);
        dst[2] = 0x2B000000U | (src[2] >> 8);
    }
    gu_list->current = (unsigned int*) dst;
    return dst - 12;
}

u32* PspGfxBackendGu_BeginTexgen(const PspGfxDrawState* state, const float* matrix) {
    u32* words;

    // the first texture of a run resets the mapping so it has to be bound before
    if (!psp_gfx_gu_prepare_texture(state)) return NULL;
    sceGuTexProjMapMode(GU_NORMAL);
    sceGuTexMapMode(GU_TEXTURE_MATRIX, 0, 0);
    words = (u32*) gu_list->current;
    *words++ = 0x40000000U;
    PspGfxBackendGu_PatchMatrix(words, matrix, 0.0f, 0x41000000U);
    gu_list->current = (unsigned int*) (words + 12);
    return words;
}

void PspGfxBackendGu_EndTexgen(void) {
    sceGuTexMapMode(GU_TEXTURE_COORDS, 0, 0);
}

void PspGfxBackendGu_WriteWord(u32 word) {
    *gu_list->current++ = word;
}

u32* PspGfxBackendGu_ListPosition(void) {
    return (u32*) gu_list->current;
}

void PspGfxBackendGu_BeginRun(void) {
    psp_gfx_gu_state_invalidate();
    sceGuTexScale(1.0f, 1.0f);
    sceGuTexOffset(0.0f, 0.0f);
}

void PspGfxBackendGu_PatchMatrix(u32* words, const float* matrix, float depthBias, u32 command) {
    const u32* src = (const u32*) matrix;
    u32 expAdd = (command & 1U) ? (15U << 15) : 0;
    union {
        float f;
        u32 u;
    } z = { matrix[14] + depthBias };

    command &= ~1U;
    words[0] = command | psp_gfx_gu_f24_word(src[0], expAdd);
    words[1] = command | psp_gfx_gu_f24_word(src[1], expAdd);
    words[2] = command | psp_gfx_gu_f24_word(src[2], expAdd);
    words[3] = command | psp_gfx_gu_f24_word(src[4], expAdd);
    words[4] = command | psp_gfx_gu_f24_word(src[5], expAdd);
    words[5] = command | psp_gfx_gu_f24_word(src[6], expAdd);
    words[6] = command | psp_gfx_gu_f24_word(src[8], expAdd);
    words[7] = command | psp_gfx_gu_f24_word(src[9], expAdd);
    words[8] = command | psp_gfx_gu_f24_word(src[10], expAdd);
    words[9] = command | (src[12] >> 8);
    words[10] = command | (src[13] >> 8);
    words[11] = command | (z.u >> 8);
}

void PspGfxBackendGu_CallRun(const u32* list, u32* end) {
    *end = 0x0B000000U;
    PspGfxGuDevice_CallSublist((const void*) ((uintptr_t) list & ~0x40000000U));
    PspGfxBackendGu_BeginRun();
}

void PspGfxBackendGu_DrawPersistentSprites(const PspGfxVertex* vertices, u32 vertexCount,
                                           const PspGfxDrawState* state) {
    if (!PspGfxBackendGu_BeginStaticMesh(1) || !psp_gfx_gu_prepare_colored_draw(state)) return;
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
                   (int) vertexCount, 0, vertices);
    PspProfiler_CountDrawCall(vertexCount);
}

void PspGfxBackendGu_SealMeshData(const void* data, u32 bytes) {
    sceKernelDcacheWritebackRange(data, bytes);
}

static __attribute__((noinline)) void psp_gfx_gu_set_mesh_lighting(const PspGfxGuMeshLighting* lighting) {
    static const int channels[] = { GU_LIGHT0, GU_LIGHT1, GU_LIGHT2, GU_LIGHT3 };
    int components = lighting->powered ? GU_POWERED_DIFFUSE : GU_AMBIENT_AND_DIFFUSE;
    PspGfxGuMeshLighting* old = &sPspGfxGuState.meshLighting;
    u32 i;

    if (sPspGfxGuState.meshLightingValid &&
        ((lighting->serial != 0 && sPspGfxGuState.meshLightingSerial == lighting->serial) ||
         memcmp(&sPspGfxGuState.meshLighting, lighting, sizeof(*lighting)) == 0)) return;
    // limbs often differ in one light only
    if (sPspGfxGuState.meshLightingValid && old->count == lighting->count && old->powered == lighting->powered) {
        if (old->ambient != lighting->ambient) sceGuAmbient(lighting->ambient);
        for (i = 0; i < lighting->count; i++) {
            const PspGfxGuMeshLight* light = &lighting->lights[i];

            if (old->lights[i].x != light->x || old->lights[i].y != light->y || old->lights[i].z != light->z) {
                ScePspFVector3 direction = { light->x, light->y, light->z };

                sceGuLight(i, GU_DIRECTIONAL, components, &direction);
            }
            if (old->lights[i].diffuse != light->diffuse) sceGuLightColor(i, GU_DIFFUSE, light->diffuse);
        }
        *old = *lighting;
        sPspGfxGuState.meshLightingSerial = lighting->serial;
        return;
    }
    sceGuLightMode(GU_SINGLE_COLOR);
    sceGuColorMaterial(GU_AMBIENT);
    sceGuModelColor(0, 0xFFFFFFFFU, 0xFFFFFFU, 0);
    sceGuAmbient(lighting->ambient);
    if (lighting->powered) sceGuSpecular(0.5f);
    for (i = 0; i < ARRAY_COUNT(channels); i++) {
        if (i < lighting->count) {
            const PspGfxGuMeshLight* light = &lighting->lights[i];
            ScePspFVector3 direction = { light->x, light->y, light->z };
            sceGuLight(i, GU_DIRECTIONAL, components, &direction);
            sceGuLightColor(i, GU_AMBIENT, 0);
            sceGuLightColor(i, GU_DIFFUSE, light->diffuse);
            sceGuEnable(channels[i]);
        } else {
            sceGuDisable(channels[i]);
        }
    }
    sPspGfxGuState.meshLighting = *lighting;
    sPspGfxGuState.meshLightingSerial = lighting->serial;
    sPspGfxGuState.meshLightingValid = 1;
}

void PspGfxBackendGu_DrawMesh(const void* vertices, const u16* indices, u32 count,
                             const PspGfxDrawState* state, const float* modelview, int cullFront, int cullBack,
                             const PspGfxGuMeshLighting* lighting, const PspGfxGuMeshUv* uv) {
    int flags = GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_INDEX_16BIT | GU_TRANSFORM_3D;
    if (!vertices || !indices || !count || count % 3 || !modelview || !state || (cullFront && cullBack)) return;
    if (sPspGfxGuReplayCapturing) psp_gfx_gu_replay_capture_failed();
    if (!psp_gfx_gu_prepare_colored_draw_with_model(state, modelview, lighting != NULL)) return;
    if (lighting) {
        psp_gfx_gu_set_mesh_lighting(lighting);
        flags |= GU_NORMAL_8BIT;
    }
    psp_gfx_gu_set_capability(GU_CULL_FACE, cullFront || cullBack, &sPspGfxGuState.cullEnabled);
    if (cullFront || cullBack) {
        int frontFace = cullBack ? GU_CCW : GU_CW;
        if (!sPspGfxGuState.frontFaceValid || (sPspGfxGuState.frontFace != frontFace)) {
            sceGuFrontFace(frontFace);
            sPspGfxGuState.frontFace = frontFace;
            sPspGfxGuState.frontFaceValid = 1;
        }
    }
    if (uv) {
        sceGuTexScale(uv->scaleS, uv->scaleT);
        sceGuTexOffset(uv->offsetS, uv->offsetT);
    }
    sceGuDrawArray(GU_TRIANGLES, flags, count, indices, vertices);
    if (uv) {
        sceGuTexScale(1.0f, 1.0f);
        sceGuTexOffset(0.0f, 0.0f);
    }
    PspProfiler_CountDrawCall(count);
    psp_gfx_gu_count_reserved_vertex_draw(count);
}

static __attribute__((noinline)) int psp_gfx_gu_begin_mesh_draw_slow(const PspGfxDrawState* state,
                                                                     const float* modelview, int cullFront,
                                                                     int cullBack,
                                                                     const PspGfxGuMeshLighting* lighting) {
    int frontFace;

    if (!(sPspGfxGuState.viewportValid && sPspGfxGuState.viewportPolicyValid &&
          (sPspGfxGuState.viewportPolicy == state->viewport) &&
          (state->viewport == PSP_GFX_VIEWPORT_FULL))) {
        if (!psp_gfx_gu_select_viewport(state->viewport)) return 0;
    }

    if (sPspGfxGuState.matrixValid && !state->pretransformed && !sPspGfxGuState.projectionIdentity &&
        sPspGfxGuState.projectionMatrix == state->projectionMatrix &&
        sPspGfxGuState.projectionSerial == state->projectionSerial) {
        psp_gfx_gu_write_model_inline(modelview, state->compactModel);
        sPspGfxGuState.viewModelIdentity = 0;
    } else {
        sPspGfxGuState.viewModelIdentity = -1;
        psp_gfx_gu_set_matrices(state, modelview, state->compactModel);
        gPspGfxGuModelWords = (u32*) gu_list->current - 12;
    }
    psp_gfx_gu_set_capability(GU_DEPTH_TEST, state->depthTest, &sPspGfxGuState.depthTestEnabled);
    if (state->depthTest && (!sPspGfxGuState.depthFunctionValid ||
                             (sPspGfxGuState.depthFunction != PSP_GFX_GU_DEPTH_FUNC))) {
        sceGuDepthFunc(PSP_GFX_GU_DEPTH_FUNC);
        sPspGfxGuState.depthFunction = PSP_GFX_GU_DEPTH_FUNC;
        sPspGfxGuState.depthFunctionValid = 1;
    }
    if (!sPspGfxGuState.valid || (sPspGfxGuState.depthWrite != state->depthWrite)) {
        sceGuDepthMask(state->depthWrite ? GU_FALSE : GU_TRUE);
        sPspGfxGuState.depthWrite = state->depthWrite;
    }
    psp_gfx_gu_prepare_native_fog(state);
    psp_gfx_gu_set_capability(GU_LIGHTING, lighting != NULL, &sPspGfxGuState.lightingEnabled);
    if (lighting) {
        psp_gfx_gu_set_mesh_lighting(lighting);
    }
    psp_gfx_gu_set_capability(GU_CULL_FACE, cullFront || cullBack, &sPspGfxGuState.cullEnabled);
    if (cullFront || cullBack) {
        frontFace = cullBack ? GU_CCW : GU_CW;
        if (!sPspGfxGuState.frontFaceValid || (sPspGfxGuState.frontFace != frontFace)) {
            sceGuFrontFace(frontFace);
            sPspGfxGuState.frontFace = frontFace;
            sPspGfxGuState.frontFaceValid = 1;
        }
    }
    psp_gfx_gu_set_capability(GU_CLIP_PLANES, 1, &sPspGfxGuState.clipPlanesEnabled);
    if (!sPspGfxGuState.valid || (sPspGfxGuState.shadeModel != GU_SMOOTH)) {
        sceGuShadeModel(GU_SMOOTH);
        sPspGfxGuState.shadeModel = GU_SMOOTH;
    }
    // the span sets these later so after a reset they are still unknown
    if (!sPspGfxGuState.valid) {
        sPspGfxGuState.textureEnabled = sPspGfxGuState.alphaTestEnabled = sPspGfxGuState.blendEnabled = -1;
    }
    sPspGfxGuState.valid = 1;
    sPspGfxGuState.meshCullFront = cullFront;
    sPspGfxGuState.meshCullBack = cullBack;
    sPspGfxGuState.meshFogEnabled = sPspGfxGuState.fogEnabled;
    sPspGfxGuState.meshStateValid = !state->pretransformed && (state->projectionMatrix != NULL) &&
                                    (state->viewport == PSP_GFX_VIEWPORT_FULL);
    return 1;
}

int PspGfxBackendGu_BeginMeshDraw(const PspGfxDrawState* state, const float* modelview, int cullFront, int cullBack,
                                  const PspGfxGuMeshLighting* lighting) {
    if (!modelview || !state || (cullFront && cullBack)) return 0;
    if (sPspGfxGuReplayCapturing) psp_gfx_gu_replay_capture_failed();
    // Skip redundant GU state checks across consecutive retained mesh draws
    if (sPspGfxGuState.meshStateValid && !state->pretransformed &&
        state->viewport == PSP_GFX_VIEWPORT_FULL &&
        sPspGfxGuState.projectionMatrix == state->projectionMatrix &&
        sPspGfxGuState.projectionSerial == state->projectionSerial &&
        sPspGfxGuState.depthTestEnabled == state->depthTest &&
        sPspGfxGuState.depthWrite == state->depthWrite &&
        sPspGfxGuState.lightingEnabled == (lighting != NULL) &&
        sPspGfxGuState.meshCullFront == cullFront &&
        sPspGfxGuState.meshCullBack == cullBack) {
        int fogEnabled = state->fog && (state->fogColor != NULL) && (state->fogEnd > state->fogStart);

        if (fogEnabled == sPspGfxGuState.meshFogEnabled &&
            (!fogEnabled || (sPspGfxGuState.fogStart == state->fogStart &&
                             sPspGfxGuState.fogEnd == state->fogEnd &&
                             sPspGfxGuState.fogColorF[0] == state->fogColor[0] &&
                             sPspGfxGuState.fogColorF[1] == state->fogColor[1] &&
                             sPspGfxGuState.fogColorF[2] == state->fogColor[2] &&
                             sPspGfxGuState.fogColorF[3] == state->fogColor[3]))) {
            psp_gfx_gu_write_model_inline(modelview, state->compactModel);
            if (lighting && (!sPspGfxGuState.meshLightingValid || !lighting->serial ||
                             sPspGfxGuState.meshLightingSerial != lighting->serial)) {
                psp_gfx_gu_set_mesh_lighting(lighting);
            }
            return 1;
        }
    }
    return psp_gfx_gu_begin_mesh_draw_slow(state, modelview, cullFront, cullBack, lighting);
}

void PspGfxBackendGu_DrawMeshSpan(const void* vertices, const u16* indices, u32 count, int flags,
                                  const PspGfxDrawState* state, const PspGfxGuMeshUv* uv, int hasColor, u32 color) {
    int textured;

    if (!vertices || (!indices && (flags & GU_INDEX_16BIT)) || !count || (count % 3) != 0) return;
    textured = PspGfxTextureHandle_IsValid(state->texture);
    if (textured && !psp_gfx_gu_prepare_texture(state)) return;
    psp_gfx_gu_set_capability(GU_TEXTURE_2D, textured, &sPspGfxGuState.textureEnabled);
    psp_gfx_gu_prepare_alpha_blend(state, textured);
    if (uv) {
        if (!sPspGfxGuState.texUvCustom || (sPspGfxGuState.texScaleS != uv->scaleS) ||
            (sPspGfxGuState.texScaleT != uv->scaleT)) {
            sceGuTexScale(uv->scaleS, uv->scaleT);
            sPspGfxGuState.texScaleS = uv->scaleS;
            sPspGfxGuState.texScaleT = uv->scaleT;
        }
        if (!sPspGfxGuState.texUvCustom || (sPspGfxGuState.texOffsetS != uv->offsetS) ||
            (sPspGfxGuState.texOffsetT != uv->offsetT)) {
            sceGuTexOffset(uv->offsetS, uv->offsetT);
            sPspGfxGuState.texOffsetS = uv->offsetS;
            sPspGfxGuState.texOffsetT = uv->offsetT;
        }
        sPspGfxGuState.texUvCustom = 1;
    } else if (sPspGfxGuState.texUvCustom) {
        sceGuTexScale(1.0f, 1.0f);
        sceGuTexOffset(0.0f, 0.0f);
        sPspGfxGuState.texUvCustom = 0;
    }
    if (hasColor) {
        // the full colour call also replaces the diffuse colour of every lit mesh drawn later
        sceGuAmbientColor(color);
    }
    sceGuDrawArray(GU_TRIANGLES, flags, count, indices, vertices);
    PspProfiler_CountDrawCall(count);
    psp_gfx_gu_count_reserved_vertex_draw(count);
}

int PspGfxBackendGu_BeginTerrain(const PspGfxDrawState* state, const PspGfxGuMeshLighting* lighting,
                                 const PspGfxGuMeshUv* uv) {
    if (sPspGfxGuReplayCapturing) psp_gfx_gu_replay_capture_failed();
    if (!psp_gfx_gu_prepare_colored_draw_with_model(state, &sPspGfxGuIdentityMatrix.x.x, 1)) return 0;
    psp_gfx_gu_set_mesh_lighting(lighting);
    psp_gfx_gu_set_capability(GU_CULL_FACE, 1, &sPspGfxGuState.cullEnabled);
    if (!sPspGfxGuState.frontFaceValid || (sPspGfxGuState.frontFace != GU_CW)) {
        sceGuFrontFace(GU_CW);
        sPspGfxGuState.frontFace = GU_CW;
        sPspGfxGuState.frontFaceValid = 1;
    }
    sceGuTexScale(uv->scaleS, uv->scaleT);
    sceGuTexOffset(uv->offsetS, uv->offsetT);
    return 1;
}

void PspGfxBackendGu_DrawTerrainStrip(const void* vertices, const u16* indices, u32 count, const float* modelview) {
    int flags = GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_NORMAL_8BIT | GU_VERTEX_32BITF | GU_TRANSFORM_3D;

    if (modelview) sceGuSetMatrix(GU_MODEL, (const ScePspFMatrix4*)modelview);
    if (indices) flags |= GU_INDEX_16BIT;
    sceGuDrawArray(GU_TRIANGLE_STRIP, flags, count, indices, vertices);
    PspProfiler_CountDrawCall(count);
    psp_gfx_gu_count_reserved_vertex_draw(count);
}

void PspGfxBackendGu_DrawTerrainTriangles(const void* vertices, const u16* indices, u32 count, const float* modelview,
                                          int cullBack) {
    int flags = GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_NORMAL_8BIT | GU_VERTEX_32BITF | GU_INDEX_16BIT |
                GU_TRANSFORM_3D;

    psp_gfx_gu_set_capability(GU_CULL_FACE, cullBack, &sPspGfxGuState.cullEnabled);
    if (cullBack && (!sPspGfxGuState.frontFaceValid || (sPspGfxGuState.frontFace != GU_CCW))) {
        sceGuFrontFace(GU_CCW);
        sPspGfxGuState.frontFace = GU_CCW;
        sPspGfxGuState.frontFaceValid = 1;
    }
    if (modelview) sceGuSetMatrix(GU_MODEL, (const ScePspFMatrix4*) modelview);
    sceGuDrawArray(GU_TRIANGLES, flags, count, indices, vertices);
    PspProfiler_CountDrawCall(count);
    psp_gfx_gu_count_reserved_vertex_draw(count);
}

void PspGfxBackendGu_EndTerrain(void) {
    sceGuTexScale(1.0f, 1.0f);
    sceGuTexOffset(0.0f, 0.0f);
}

int PspGfxBackendGu_BeginHudSublist(void) {
    if (sPspGfxGuReplayCapturing || sPspGfxGuReplayActive) {
        return 0;
    }
    if (!PspGfxGuDevice_BeginHudSublist(psp_gfx_gu_on_hud_spill)) {
        return 0;
    }
    sPspGfxGuListLimitBytes = PspGfxGuDevice_ActiveListBytes();
    // Reset GU state cache so the recorded sublist is self contained
    psp_gfx_gu_state_invalidate();
    sceGuTexScale(1.0f, 1.0f);
    sceGuTexOffset(0.0f, 0.0f);
    if (sPspGfxGuScissorEnabled) {
        PspGfxBackendGu_SetScissor(sPspGfxGuScissorUlx, sPspGfxGuScissorUly, sPspGfxGuScissorLrx, sPspGfxGuScissorLry);
    } else {
        PspGfxBackendGu_ClearScissor();
    }
    return 1;
}

int PspGfxBackendGu_EndHudSublist(void) {
    int ok = PspGfxGuDevice_EndHudSublist();

    sPspGfxGuListLimitBytes = gPspGfxGuListBytes;
    psp_gfx_gu_state_invalidate();
    return ok;
}

void PspGfxBackendGu_AbortHudSublist(void) {
    PspGfxGuDevice_AbortHudSublist();
    sPspGfxGuListLimitBytes = gPspGfxGuListBytes;
    psp_gfx_gu_state_invalidate();
}

void PspGfxBackendGu_ReplayHudSublist(void) {
    PspGfxGuDevice_ReplayHudSublist();
    psp_gfx_gu_state_invalidate();
}
#endif

int PspGfxBackendGu_ReserveVertices(u32 vertexCapacity, PspGfxVertexReservation* reservation) {
    PspGfxGuReservation* guReservation = NULL;
    PspGfxVertex* vertices;
    u32 i;
    u32 token;

    if (reservation != NULL) {
        reservation->vertices = NULL;
        reservation->token.opaque = 0;
        reservation->capacity = 0;
    }
    if (!sPspGfxGuReservationFrameActive || (reservation == NULL) || (vertexCapacity == 0) ||
        (vertexCapacity > (0x7FFFFFFFU / sizeof(PspGfxVertex)))) {
        return 0;
    }
    for (i = 0; i < PSP_GFX_GU_RESERVATION_SLOTS; i++) {
        u32 slot = (sPspGfxGuReservationNextSlot + i) & (PSP_GFX_GU_RESERVATION_SLOTS - 1);

        if (!sPspGfxGuReservations[slot].active) {
            guReservation = &sPspGfxGuReservations[slot];
            sPspGfxGuReservationNextSlot = (slot + 1) & (PSP_GFX_GU_RESERVATION_SLOTS - 1);
            break;
        }
    }
    if (guReservation == NULL) {
        return 0;
    }
    vertices = (PspGfxVertex*) psp_gfx_gu_alloc_vertices(vertexCapacity, sizeof(PspGfxVertex));
    if (vertices == NULL) {
        return 0;
    }
    sPspGfxGuReservationToken++;
    if ((sPspGfxGuReservationToken & 0x03FFFFFFU) == 0) {
        sPspGfxGuReservationToken = 1;
    }
    token = (sPspGfxGuReservationToken << 6) | (u32) (guReservation - sPspGfxGuReservations);
    guReservation->vertices = vertices;
    guReservation->capacity = vertexCapacity;
    guReservation->token = token;
    guReservation->frame = sPspGfxGuReservationFrame;
    guReservation->active = 1;
    reservation->vertices = vertices;
    reservation->token.opaque = token;
    reservation->capacity = vertexCapacity;
    return 1;
}

void PspGfxBackendGu_DrawReservedTriangles(const PspGfxVertexReservation* reservation, u32 vertexCount,
                                         const PspGfxDrawState* state) {
    PspGfxGuReservation* guReservation;
    u32 slot;

    if (!sPspGfxGuReservationFrameActive || (reservation == NULL) || (state == NULL) ||
        (reservation->vertices == NULL) ||
        (reservation->token.opaque == 0) || (vertexCount == 0) || ((vertexCount % 3) != 0) ||
        (vertexCount > reservation->capacity)) {
        return;
    }
    slot = reservation->token.opaque & (PSP_GFX_GU_RESERVATION_SLOTS - 1);
    guReservation = &sPspGfxGuReservations[slot];
    if (!guReservation->active ||
        (guReservation->token != reservation->token.opaque) ||
        (guReservation->frame != sPspGfxGuReservationFrame) ||
        (guReservation->vertices != reservation->vertices) ||
        (guReservation->capacity != reservation->capacity)) {
        return;
    }

    psp_gfx_gu_replay_capture_colored(reservation->vertices, vertexCount, state, PSP_GFX_GU_REPLAY_TRIANGLES);

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_STATE_SETUP);
    if (!psp_gfx_gu_prepare_colored_draw(state)) {
        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_STATE_SETUP);
        psp_gfx_gu_replay_note_draw_failure();
        return;
    }
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_STATE_SETUP);

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_SUBMIT);
    sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
                   vertexCount, 0, guReservation->vertices);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_SUBMIT);
    PspProfiler_CountDrawCall(vertexCount);
    psp_gfx_gu_count_reserved_vertex_draw(vertexCount);
    guReservation->active = 0;
}

void PspGfxBackendGu_DrawFogTriangles(const PspGfxFogVertex* vertices, u32 vertexCount,
                                    const PspGfxFogDrawState* state) {
    PspGfxGuColorVertex* guVertices;
    u32 bytes;
    u32 i;

    if ((vertices == NULL) || (vertexCount == 0) || ((vertexCount % 3) != 0) || (state == NULL)) {
        return;
    }

    psp_gfx_gu_replay_capture_fog(vertices, vertexCount, state);

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_STATE_SETUP);
    psp_gfx_gu_state_invalidate();
    if (!psp_gfx_gu_select_viewport(state->viewport)) {
        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_STATE_SETUP);
        psp_gfx_gu_replay_note_draw_failure();
        return;
    }
    if (state->pretransformed || (state->projectionMatrix == NULL)) {
        psp_gfx_gu_load_identity();
    } else {
        sceGuSetMatrix(GU_PROJECTION, (const ScePspFMatrix4*) state->projectionMatrix);
        sceGuSetMatrix(GU_VIEW, &sPspGfxGuIdentityMatrix);
        sceGuSetMatrix(GU_MODEL, &sPspGfxGuIdentityMatrix);
    }
    if (state->depthTest) {
        sceGuEnable(GU_DEPTH_TEST);
        sceGuDepthFunc(GU_EQUAL);
    } else {
        sceGuDisable(GU_DEPTH_TEST);
    }
    sceGuDepthMask(GU_TRUE);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuDisable(GU_ALPHA_TEST);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuDisable(GU_FOG);
    sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_CULL_FACE);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuShadeModel(GU_SMOOTH);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_STATE_SETUP);

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);
    guVertices = (PspGfxGuColorVertex*) psp_gfx_gu_alloc_vertices(vertexCount, sizeof(PspGfxFogVertex));
    if (guVertices == NULL) {
        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);
        psp_gfx_gu_replay_note_draw_failure();
        return;
    }
    for (i = 0; i < vertexCount; i++) {
        guVertices[i].color = vertices[i].color;
        guVertices[i].x = vertices[i].x;
        guVertices[i].y = vertices[i].y;
        guVertices[i].z = vertices[i].z;
    }
    bytes = vertexCount * sizeof(PspGfxFogVertex);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_SUBMIT);
    sceGuDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
                   vertexCount, 0, guVertices);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_SUBMIT);
    PspProfiler_CountDrawCall(vertexCount);
    psp_gfx_gu_count_vertex_copy(bytes);
}

void PspGfxBackendGu_DrawSprites(const PspGfxVertex* vertices, u32 vertexCount, const PspGfxDrawState* state) {
    void* guVertices;
    u32 drawFlags;
    u32 vertexSize;
    int textured;
    u32 i;
    u32 bytes;

    if ((vertices == NULL) || (vertexCount == 0) || ((vertexCount % 2) != 0) || (state == NULL)) {
        return;
    }

    psp_gfx_gu_replay_capture_colored(vertices, vertexCount, state, PSP_GFX_GU_REPLAY_SPRITES);

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_STATE_SETUP);
    if (!psp_gfx_gu_prepare_colored_draw(state)) {
        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_STATE_SETUP);
        psp_gfx_gu_replay_note_draw_failure();
        return;
    }
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_STATE_SETUP);

    textured = PspGfxTextureHandle_IsValid(state->texture);
    vertexSize = textured ? sizeof(PspGfxGuTextureVertex) : sizeof(PspGfxGuColorVertex);
    drawFlags = GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D;
    if (textured) {
        drawFlags |= GU_TEXTURE_32BITF;
    }
    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);
    guVertices = psp_gfx_gu_alloc_vertices(vertexCount, vertexSize);
    if (guVertices == NULL) {
        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);
        psp_gfx_gu_replay_note_draw_failure();
        return;
    }

    for (i = 0; i < vertexCount; i++) {
        if (textured) {
            PspGfxGuTextureVertex* textureVertices = (PspGfxGuTextureVertex*) guVertices;

            textureVertices[i].u = vertices[i].u;
            textureVertices[i].v = vertices[i].v;
            textureVertices[i].color = vertices[i].color;
            textureVertices[i].x = vertices[i].x;
            textureVertices[i].y = vertices[i].y;
            textureVertices[i].z = vertices[i].z;
        } else {
            PspGfxGuColorVertex* colorVertices = (PspGfxGuColorVertex*) guVertices;

            colorVertices[i].color = vertices[i].color;
            colorVertices[i].x = vertices[i].x;
            colorVertices[i].y = vertices[i].y;
            colorVertices[i].z = vertices[i].z;
        }
    }

    bytes = vertexCount * vertexSize;
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_SUBMIT);
    sceGuDrawArray(GU_SPRITES, drawFlags, vertexCount, 0, guVertices);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_SUBMIT);
    PspProfiler_CountDrawCall(vertexCount);
    psp_gfx_gu_count_vertex_copy(bytes);
}

void PspGfxBackendGu_DrawSolidRect(float ulx, float uly, float lrx, float lry, u32 color, int blend,
                                 PspGfxViewportPolicy viewport) {
    PspGfxGuColorVertex source[6] __attribute__((aligned(16)));
    PspGfxGuColorVertex* vertices;
    int i;

    if ((lrx <= ulx) || (lry <= uly)) {
        return;
    }
    psp_gfx_gu_state_invalidate();
    if (!psp_gfx_gu_select_viewport(viewport)) {
        return;
    }

    if (sPspGfxGuReplayCapturing && !sPspGfxGuReplayActive) {
        PspGfxGuReplayPacket* packet;

        if (sPspGfxGuReplayPacketCount >= PSP_GFX_GU_REPLAY_CACHE_DRAWS) {
            psp_gfx_gu_replay_capture_failed();
        } else {
            packet = &sPspGfxGuReplayPackets[sPspGfxGuReplayPacketCount++];
            packet->type = PSP_GFX_GU_REPLAY_SOLID_RECT;
            packet->ulx = ulx;
            packet->uly = uly;
            packet->lrx = lrx;
            packet->lry = lry;
            packet->color = color;
            packet->blend = blend;
            packet->viewport = viewport;
            psp_gfx_gu_replay_context(packet);
        }
    }

    source[0] = (PspGfxGuColorVertex) { color, (ulx / 160.0f) - 1.0f, 1.0f - (uly / 120.0f), 0.0f };
    source[1] = (PspGfxGuColorVertex) { color, (lrx / 160.0f) - 1.0f, 1.0f - (uly / 120.0f), 0.0f };
    source[2] = (PspGfxGuColorVertex) { color, (lrx / 160.0f) - 1.0f, 1.0f - (lry / 120.0f), 0.0f };
    source[3] = source[0];
    source[4] = source[2];
    source[5] = (PspGfxGuColorVertex) { color, (ulx / 160.0f) - 1.0f, 1.0f - (lry / 120.0f), 0.0f };

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_STATE_SETUP);
    psp_gfx_gu_load_identity();
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDepthMask(GU_TRUE);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuDisable(GU_ALPHA_TEST);
    if (blend) {
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    } else {
        sceGuDisable(GU_BLEND);
    }
    sceGuDisable(GU_FOG);
    sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_CULL_FACE);
    sceGuDisable(GU_CLIP_PLANES);
    sceGuShadeModel(GU_SMOOTH);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_STATE_SETUP);

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);
    vertices = psp_gfx_gu_alloc_vertices(6, sizeof(PspGfxGuColorVertex));
    if (vertices == NULL) {
        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);
        psp_gfx_gu_replay_note_draw_failure();
        return;
    }
    for (i = 0; i < 6; i++) {
        vertices[i] = source[i];
    }
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_SUBMIT);
    sceGuDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D, 6, 0, vertices);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_SUBMIT);
    PspProfiler_CountDrawCall(6);
    psp_gfx_gu_count_vertex_copy(6 * sizeof(PspGfxGuColorVertex));
}

void PspGfxBackendGu_SetHudAnchor(s16 x, s16 y) {
    sPspGfxGuHudAnchorX = x;
    sPspGfxGuHudAnchorY = y;
}

void PspGfxBackendGu_BeginReplayCache(void) {
    psp_gfx_gu_replay_clear();
    sPspGfxGuReplayCapturing = 1;
}

void PspGfxBackendGu_EndReplayCache(void) {
    sPspGfxGuReplayCapturing = 0;
    sPspGfxGuReplayReady = !sPspGfxGuReplayCaptureFailed && (sPspGfxGuReplayPacketCount != 0);
}

int PspGfxBackendGu_ReplayCacheReady(void) {
    if (sPspGfxGuReplayReady && !psp_gfx_gu_replay_textures_valid()) {
        PspGfxBackendGu_ReplayCacheInvalidate();
    }
    return sPspGfxGuReplayReady;
}

void PspGfxBackendGu_ReplayCacheInvalidate(void) {
    psp_gfx_gu_replay_clear();
}

void PspGfxBackendGu_ReplayCache(void) {
    u32 i;

    if (!PspGfxBackendGu_ReplayCacheReady()) {
        return;
    }
    sPspGfxGuReplayActive = 1;
    for (i = 0; i < sPspGfxGuReplayPacketCount; i++) {
        const PspGfxGuReplayPacket* packet = &sPspGfxGuReplayPackets[i];

        psp_gfx_gu_replay_restore_context(packet);
        switch (packet->type) {
            case PSP_GFX_GU_REPLAY_TRIANGLES:
                PspGfxBackendGu_DrawTriangles(&sPspGfxGuReplayVertices[packet->first], packet->count, &packet->state);
                break;
            case PSP_GFX_GU_REPLAY_SPRITES:
                PspGfxBackendGu_DrawSprites(&sPspGfxGuReplayVertices[packet->first], packet->count, &packet->state);
                break;
            case PSP_GFX_GU_REPLAY_SOLID_RECT:
                PspGfxBackendGu_DrawSolidRect(packet->ulx, packet->uly, packet->lrx, packet->lry, packet->color,
                                            packet->blend, packet->viewport);
                break;
            case PSP_GFX_GU_REPLAY_FOG:
                PspGfxBackendGu_DrawFogTriangles(&sPspGfxGuReplayFogVertices[packet->first], packet->count,
                                               &packet->fogState);
                break;
        }
    }
    sPspGfxGuReplayActive = 0;
}
