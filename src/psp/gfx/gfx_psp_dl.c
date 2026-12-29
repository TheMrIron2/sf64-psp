#include "src/psp/gfx/gfx_psp_dl.h"
#include "src/psp/frame_interpolation.h"

#include "buffers.h"
#include "macros.h"
#include "sf64thread.h"
#include "src/psp/gfx/gfx_psp_backend.h"
#include "src/psp/gfx/gfx_psp_color.h"
#include "src/psp/gfx/gfx_psp_seams.h"
#include "src/psp/display.h"
#include "src/psp/gu_census.h"
#include "src/psp/hw_counter_profile.h"
#include "src/psp/platform.h"
#include "src/psp/profiler.h"
#include "src/psp/renderer.h"
#include "src/psp/gfx/gfx_psp_aquas_particles.h"
#include "src/psp/renderer_starfield.h"
#include "src/psp/settings.h"
#include "src/psp/zoness_water_cull.h"

#if PROFILE_COMPONENTS
#include "src/psp/render_component.h"
#endif

#include <malloc.h>
#include <stdint.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#if PSP_GFX_BACKEND_GU
#include <stdlib.h>
#include <pspgu.h>
#include "src/psp/gfx/gfx_psp_gu_texture.h"
#include "src/psp/hud_gauges.h"
#endif
#if PROFILE_HW_COUNTERS
#include <pspthreadman.h>
#endif

#ifdef WORLD_HUD_CAPTURE
#include <pspkernel.h>
#include "experiments/native-bolse/hud-capture.h"
#define HUD_COUNT(field) (gHudCapture.field += gHudCaptureEnabled)
#define HUD_START() (gHudDetailed ? sceKernelGetSystemTimeLow() : 0)
#define HUD_TIME(field, start) do { \
    if (start) gHudCapture.field += sceKernelGetSystemTimeLow() - (start); \
} while (0)
#define HUD_STATE(call) do { unsigned start = HUD_START(); call; HUD_TIME(stateUs, start); } while (0)
#else
#define HUD_COUNT(field) ((void) 0)
#define HUD_START() 0
#define HUD_TIME(field, start) ((void) (start))
#define HUD_STATE(call) call
#endif

static int sPspGfxDlBackgroundFeedbackPrimed = 0;
static u32 sPspGfxDlBackgroundFeedbackSeedColor = 0xFF000000u;

extern u16 aTrBackdropBottomTex[];
extern u16 aTrBackdropTopTex[];

#include <n64psp/display.h>
#include <n64psp/hud.h>
#include <n64psp/viewport.h>
#include <n64psp/math.h>
#include <n64psp/fog.h>
#include <n64psp/lighting.h>
#include <n64psp/tnl.h>

#ifndef PSP_LOG_ENABLED
#define PSP_LOG_ENABLED 0
#endif

#ifndef PSP_RENDERER_DIAGNOSTICS
#define PSP_RENDERER_DIAGNOSTICS 0
#endif

#ifndef PSP_ORIGINAL_FOG
#define PSP_ORIGINAL_FOG 0
#endif

static const u8 sPspGfxDlPresentedFogAlpha[32] = {
    0, 4, 8, 12, 16, 21, 25, 30,
    34, 39, 44, 48, 53, 59, 64, 69,
    75, 80, 86, 92, 99, 105, 112, 120,
    128, 136, 145, 154, 165, 177, 191, 210,
};

#if PSP_ORIGINAL_FOG
static u8 psp_gfx_dl_present_fog_alpha(u8 alpha) {
    return sPspGfxDlPresentedFogAlpha[alpha >> 3];
}
#endif

#if PSP_RENDERER_DIAGNOSTICS
#include "assets/ast_map.h"

extern Gfx gMapVenomCloudRuntimeDL[];
#endif

#ifndef PROFILE_TRIVIAL_REJECTS
#define PROFILE_TRIVIAL_REJECTS 0
#endif
#ifndef PROFILE_POOL_LOOKUP
#define PROFILE_POOL_LOOKUP 0
#endif




// Open batch pool, see docs/psp_counter_findings.md finding 9
// Keeps one open batch per texture material so a texture change no longer forces
// a draw, only the non material state changes do
// Measured 2026-07-28: title 177 -> 89 draws per frame, 24.2 -> 22.0 ms
#ifndef PSP_BATCH_POOL_SLOTS
#define PSP_BATCH_POOL_SLOTS 64
#endif
#ifndef PSP_BATCH_POOL_VERTICES
#define PSP_BATCH_POOL_VERTICES 192
#endif

#if PSP_LOG_ENABLED || PSP_RENDERER_DIAGNOSTICS || PROFILE_PHASES
#define PSP_GFX_DL_HOT_STATS 1
#else
#define PSP_GFX_DL_HOT_STATS 0
#endif

#define PSP_GFX_DL_MAX_DEPTH 8
#define PSP_GFX_DL_MAX_COMMANDS 16384 // 8192 hit cmd limit
#define PSP_GFX_DL_MAX_NESTED_COMMANDS 4096
#define PSP_GFX_DL_MAX_VERTICES 64
#define PSP_GFX_DL_BATCH_VERTICES 3072
#define PSP_GFX_DL_MTX_STACK_DEPTH 4
#define PSP_GFX_DL_CLIP_PLANES 6
#define PSP_GFX_DL_MAX_CLIP_VERTICES 12
/* One spare snapshot allows acquisition before overwritten vertices release theirs */
#define PSP_GFX_DL_PROJECTION_SNAPSHOTS (PSP_GFX_DL_MAX_VERTICES + 1)
#define PSP_GFX_DL_NO_PROJECTION_SNAPSHOT PSP_GFX_DL_PROJECTION_SNAPSHOTS
#define PSP_GFX_DL_PERSPECTIVE_W_RATIO 1.5f
#define PSP_GFX_DL_PERSPECTIVE_MAX_DEPTH 5
#define PSP_GFX_DL_DEPTH_BIAS_NDC 0.0005f
#define PSP_GFX_DL_DEPTH_BIAS_VIEW 0.5f
#define PSP_GFX_DL_TERRAIN_DEPTH_BIAS_NDC 0.00002f
#define PSP_GFX_DL_TERRAIN_DEPTH_BIAS_VIEW 32.0f

#if PSP_RENDERER_DIAGNOSTICS
#define PSP_GFX_DL_TRACE_MAX_RECORDS 320

typedef struct {
    int valid;
    u32 distance;
    s16 objectX;
    s16 objectY;
    s16 objectZ;
    float modelview[4][4];
    float projection[4][4];
    float view[4];
    float clip[4];
    s16 fogMul;
    s16 fogOffset;
    u8 fogAlpha;
} PspGfxDlFogTransformSample;
#endif

#define PSP_GFX_OP_F3D_SPNOOP 0x00
#define PSP_GFX_OP_F3D_MTX 0x01
#define PSP_GFX_OP_PORT_MTXF PSP_RENDERER_DL_OP_MTXF
#define PSP_GFX_OP_PORT_INVALIDATE_RGBA16 PSP_RENDERER_DL_OP_INVALIDATE_RGBA16
#define PSP_GFX_OP_F3D_MOVEMEM 0x03
#define PSP_GFX_OP_F3D_VTX 0x04
#define PSP_GFX_OP_F3D_DL 0x06
#define PSP_GFX_OP_F3D_TRI1 0xbf
#define PSP_GFX_OP_F3D_CULLDL 0xbe
#define PSP_GFX_OP_F3D_POPMTX 0xbd
#define PSP_GFX_OP_F3D_MOVEWORD 0xbc
#define PSP_GFX_OP_F3D_TEXTURE 0xbb
#define PSP_GFX_OP_F3D_SETOTHERMODE_H 0xba
#define PSP_GFX_OP_F3D_SETOTHERMODE_L 0xb9
#define PSP_GFX_OP_F3D_ENDDL 0xb8
#define PSP_GFX_OP_F3D_SETGEOMETRYMODE 0xb7
#define PSP_GFX_OP_F3D_CLEARGEOMETRYMODE 0xb6
#define PSP_GFX_OP_F3D_RDPHALF_1 0xb4
#define PSP_GFX_OP_F3D_RDPHALF_2 0xb3
#define PSP_GFX_OP_F3D_MODIFYVTX 0xb2
#define PSP_GFX_OP_F3D_TRI2 0xb1

typedef char PspGfxDlPackedVertexSizeCheck[
    (sizeof(Vtx) == sizeof(n64psp_packed_vertex)) ? 1 : -1
];
typedef char PspGfxDlPackedVertexAttributeOffsetCheck[
    (offsetof(Vtx_t, cn) == offsetof(n64psp_packed_vertex, attribute)) ? 1 : -1
];

typedef struct {
    float p22;
    float p23;
    float p32;
    float p33;
} PspGfxDlFogProjection;

typedef struct {
    float matrix[4][4];
    PspGfxDlFogProjection fogProjection;
    u32 serial;
    u32 refCount;
} PspGfxDlProjectionSnapshot;

typedef union {
    u32 raw;
    struct {
        u8 valid;
        u8 fogAlpha;
        u16 reserved;
    } fields;
} PspGfxDlVertexState;

typedef char PspGfxDlVertexStateSizeCheck[
    (sizeof(PspGfxDlVertexState) == 4) ? 1 : -1
];

typedef struct {
    float x;
    float y;
    float z;
    float viewX;
    float viewY;
    float viewZ;
    float viewW;
    float clipX;
    float clipY;
    float clipZ;
    float clipW;
    const float (*projection)[4];
    u32 projectionSerial;
    u32 projectionSnapshot;
    u8 r;
    u8 g;
    u8 b;
    u8 a;
    s16 s;
    s16 t;
    u32 clipCode;
    PspGfxDlVertexState state;
} PspGfxDlVertex;

typedef char PspGfxDlVertexSizeCheck[
    (sizeof(PspGfxDlVertex) == 72) ? 1 : -1
];

typedef struct {
    float x;
    float y;
    float z;
    float w;
    float viewX;
    float viewY;
    float viewZ;
    float viewW;
    float r;
    float g;
    float b;
    float a;
    float u;
    float v;
    u8 generated;
    u8 fogAlpha;
    u16 reserved;
} PspGfxDlClipVertex;

typedef char PspGfxDlClipVertexSizeCheck[
    (sizeof(PspGfxDlClipVertex) == 60) ? 1 : -1
];

typedef struct {
    float x;
    float y;
    float z;
    float w;
} PspGfxDlVec4;

typedef struct {
    PspGfxDlVec4 view;
    PspGfxDlVec4 clip;
} PspGfxDlPositionPair;

typedef struct {
    u8 r;
    u8 g;
    u8 b;

    float x;
    float y;
    float z;
} PspGfxDlLight;

typedef enum {
    PSP_GFX_DL_COMBINE_UNKNOWN,
    PSP_GFX_DL_COMBINE_SHADE,
    PSP_GFX_DL_COMBINE_PRIMITIVE,
    PSP_GFX_DL_COMBINE_DECAL_RGB,
    PSP_GFX_DL_COMBINE_DECAL_RGBA,
    PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA,
    PSP_GFX_DL_COMBINE_MODULATE_SHADE_ALPHA,
    PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA,
    PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA,
    PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND,
} PspGfxDlCombineMode;

typedef enum {
    PSP_GFX_DL_UI_LAYOUT_AUTO,
    PSP_GFX_DL_UI_LAYOUT_WIDE,
    PSP_GFX_DL_UI_LAYOUT_SQUARE_TEXT,
    PSP_GFX_DL_UI_LAYOUT_NATIVE,
} PspGfxDlUiLayout;

typedef struct {
    PspGfxTextureEnv textureEnv;
    int alphaTest;
    int blend;
    int premultiplied;
    int pointFilter;
    int primitiveTextureEnvColor;
    int valid;
    int dirty;
} PspGfxDlMaterialClassification;

typedef struct {
    PspGfxTextureHandle texture;
    u32 textureEnvColor;
    // Mirror marks the coordinate dependent fallback
    PspGfxTextureWrap wrapS;
    PspGfxTextureWrap wrapT;
    PspGfxDlMaterialClassification classification;
    int valid;
    int dirty;
} PspGfxDlEffectiveMaterialState;

typedef struct {
    int depthTest;
    int depthWrite;
    int depthBias;
    int valid;
    int dirty;
} PspGfxDlEffectiveDepthState;

typedef struct {
    int fog;
    float color[4];
    float start;
    float end;
    int pretransformed;
    u32 projectionSerial;
    int valid;
    int dirty;
} PspGfxDlEffectiveFogState;

typedef struct {
    PspGfxDlStats stats;
    u32 taskIndex;
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
    const Gfx* worldCall;
    int worldRegion, worldLevel, worldSetup;
#endif
#if PROFILE_HW_COUNTERS
    u32 commandSource;
    u32 commandSourceStartUs;
    int commandSourceTimingActive;
    PspCommandSourceStats commandSources[PSP_COMMAND_SOURCE_COUNT];
    u32 waterTile;
    u32 waterDlDepth;
    u32 waterInputTriangles;
    u32 waterEmittedTriangles;
#endif
    n64psp_mat4f waterClipMatrix;
    u32 waterClipModelviewSerial;
    u32 waterClipProjectionSerial;
    int waterClipMatrixValid;
    u32 waterYMeshAddress;
    s16 waterMinY;
    s16 waterMaxY;
    int waterYBoundsValid;
    int waterXzStable;
#if PROFILE_HW_COUNTERS
    u32 effectType;
    u32 effectStartUs;
    u32 effectStartCommands;
    int effectTimingActive;
#endif
    u32 segments[16];
    PspGfxDlVertex vertices[PSP_GFX_DL_MAX_VERTICES];
    float modelview[4][4] __attribute__((aligned(16)));
    float projection[4][4] __attribute__((aligned(16)));
    /* The GE projection is depth adapted while N64 fog retains the original depth mapping */
    float fogProjection[4][4];
    PspGfxDlProjectionSnapshot projectionSnapshots[PSP_GFX_DL_PROJECTION_SNAPSHOTS];
    float modelviewStack[PSP_GFX_DL_MTX_STACK_DEPTH][4][4];
    float batchProjection[4][4];
    u32 batchCount;
    u32 modelviewStackDepth;
    u32 projectionSerial;
    u32 currentProjectionSnapshot;
    u32 batchProjectionSerial;
#if PROFILE_COMPONENTS
    u32 batchComponentMask;
#endif
    n64psp_tnl_matrices alignedMatrices;
    u32 modelviewSerial;
    u32 cachedModelviewSerial;
    u32 cachedProjectionSerial;
    int alignedMatricesValid;
    u32 matrixFlagsSeen;
#if PSP_GFX_BACKEND_GU && PROFILE_CENSUS
    // replay runs restore the fields below so the counters stay above them
    u32 censusQuadrantChainDraws, censusQuadrantMeshDraws, censusQuadrantHudReplays;
    u8 censusSawClippedQuadrant;
#endif
    float hudCanvasScaleX;
    float hudCanvasAnchorX;
    n64psp_hud_transform hudWidget;
    int hudWidgetActive;
    s16 viewportScaleX;
    s16 viewportScaleY;
    s16 viewportTransX;
    s16 viewportTransY;
#if PSP_GFX_BACKEND_GU
    u16 scissorLeft, scissorTop, scissorRight, scissorBottom;
    u8 clippedQuadrant;
#endif
    float minX;
    float minY;
    float minZ;
    float maxX;
    float maxY;
    float maxZ;
    const void* textureImage;
    const u16* texturePalette;
    u32 textureFormat;
    u32 textureSize;
    u32 texturePaletteIndex;
    s32 textureScaleS;
    s32 textureScaleT;
    float textureUvMulS;
    float textureUvMulT;
    float textureUvAddS;
    float textureUvAddT;
    int textureUvCoefficientsDirty;
    u32 textureWidth;
    u32 textureHeight;
    u32 textureUploadWidth;
    u32 textureUploadHeight;
    u32 textureUploadX;
    u32 textureUploadY;
    int textureMirrorFallback;
    u32 textureMirrorFeasibilityKey;
    s32 textureTileUls;
    s32 textureTileUlt;
    u32 textureCms;
    u32 textureCmt;
    u32 textureMaskS;
    u32 textureMaskT;
#if PSP_RENDERER_DIAGNOSTICS
    u32 textureShiftS;
    u32 textureShiftT;
#endif
    PspGfxTextureHandle texture;
    int textureUploadAttempted;
    PspGfxTextureHandle batchTexture;
    u32 geometryMode;
    u32 lightCount;
    PspGfxDlLight lights[7];
    u32 lightRawDirections[7];
    int lightingStateDirty;
    u32 groupedLightCount;
    u8 ambientR;
    u8 ambientG;
    u8 ambientB;
    u32 lightingVertexCount;
    float lightingRawMin;
    float lightingRawMax;
    u8 lightingMappedMin;
    u8 lightingMappedMax;
    int hasLightingRange;
    u8 primitiveR;
    u8 primitiveG;
    u8 primitiveB;
    u8 primitiveA;
    u8 environmentR;
    u8 environmentG;
    u8 environmentB;
    u8 environmentA;
#if PSP_RENDERER_DIAGNOSTICS
    u32 primitiveColorRaw;
    u32 environmentColorRaw;
    u32 fogColorRaw;
#endif
    u32 fillColor;
    const void* colorImage;
    u32 colorImageFormat;
    u32 colorImageSize;
    u32 colorImageWidth;
    int colorImageIsDisplay;
    PspGfxDlCombineMode combineMode;
#if PSP_RENDERER_DIAGNOSTICS
    u32 combineMux0;
    u32 combineMux1;
#endif
    PspGfxDlCombineMode batchCombineMode;
    PspGfxTextureEnv batchTextureEnv;
    u32 batchTextureEnvColor;
    u32 batchPrimitiveColor;
    u32 batchEnvironmentColor;
    PspGfxTextureWrap batchWrapS;
    PspGfxTextureWrap batchWrapT;
    int combineUsesTextureAlpha;
    int textureEnabled;
    int batchAlphaTest;
    int batchBlend;
    int batchPremultiplied;
    int batchSprites;
    int batchDepthTest;
    int batchDepthWrite;
    int batchDepthBias;
    int terrainDepthBias;
    int batchFog;
    int batchOriginalFog;
    int batchPointFilter;
    PspGfxVertexReservation batchReservation;
    int batchReserved;
    float batchFogColor[4];
    float batchFogStart;
    float batchFogEnd;
    int hasFogDepthRange;
    float fogRangeStart;
    float fogRangeEnd;
    float fogDepthMin;
    float fogDepthMax;
    int batchPretransformed;
    int batchScreenSpace;
    int batchTransformSet;
    PspGfxDlUiLayout uiLayout;
    PspGfxViewportPolicy viewportPolicy;
    u32 otherModeL;
    u32 otherModeH;
    u8 fogR;
    u8 fogG;
    u8 fogB;
    u8 fogA;
    s16 fogMul;
    s16 fogOffset;
    int hasModelview;
    int hasProjection;
    int hasVertexBounds;
    int hasClipSample;
    u32 clipSampleVertexCount;
    u32 clipSampleGeneratedCount;
    float clipLargestWRatio;
    float clipSampleMinW;
    float clipSampleMaxW;
    float clipSampleMinX;
    float clipSampleMaxX;
    float clipSampleMinY;
    float clipSampleMaxY;
    float clipSampleMinZ;
    float clipSampleMaxZ;
    float clipSampleMinU;
    float clipSampleMaxU;
    float clipSampleMinV;
    float clipSampleMaxV;
    PspGfxDlEffectiveMaterialState effectiveMaterial;
    PspGfxDlEffectiveDepthState effectiveDepth;
    PspGfxDlEffectiveFogState effectiveFog;
#if PROFILE_TRIVIAL_REJECTS
    int trivialRejectDiagnosticActive;
#endif
#if PSP_RENDERER_DIAGNOSTICS
    int traceActive;
    u32 traceDrawIndex;
    u32 traceRecordCount;
    u32 traceDroppedCount;
    u32 fogInterpolationSampleCount;
    PspGfxDlFogTransformSample fogTransformSamples[3];
    u32 traceLastStateHash;
    int traceHasStateHash;
    u32 vtxCommandCount;
    u32 vtxBatchSizeHistogram[PSP_GFX_DL_MAX_VERTICES + 1];
    u32 vtxLightCountHistogram[8];
    u32 litVertexCount;
    u32 unlitVertexCount;
#endif
} PspGfxDlContext;

static PspGfxDlContext sPspGfxDlContext;

// commands with effects outside the list and the saved state end a replay run
#if PSP_GFX_BACKEND_GU
// kept on one cache line because every matrix load touches it
static struct {
    const Gfx* first;
    const Mtx* matrix;
    u32* list;
    u32 drawsAtStart, meshDraws;
    const Gfx* savedNext;
    u32* savedList;
    u16 savedPatch, patch, patchCount, count;
    u16 region, sinceSaved, copies, texgens;
    u8 mode, mixed, open, ready, likely, saved;
} sRun __attribute__((aligned(64)));
#define RUNS_MIXED() (sRun.mixed = 1)
#else
#define RUNS_MIXED() ((void) 0)
#endif

#if PSP_GFX_BACKEND_GU
static PspGfxGuMeshLighting sPspGfxDlRetainedLighting;
static int sPspGfxDlRetainedLightingValid;
static int sPspGfxDlDeferredSlotsActive;
static void psp_gfx_dl_deferred_clear(PspGfxDlContext* ctx, u32 first, u32 count);
static void psp_gfx_dl_deferred_check_tri(PspGfxDlContext* ctx, u8 a, u8 b, u8 c);
static void psp_gfx_dl_deferred_check_tri2(PspGfxDlContext* ctx, u8 a0, u8 b0, u8 c0, u8 a1, u8 b1, u8 c1);
static void psp_gfx_dl_deferred_reset(void);
#endif

#if PSP_RENDERER_DIAGNOSTICS
static volatile int sPspGfxDlTraceArmed;

// SF64 material corpus capture; measures how finite the effective material set is
// Storage is file static so it accumulates across tasks rather than per-task reset
#define PSP_GFX_DL_MATERIAL_CORPUS_ENTRIES 96
#define PSP_GFX_DL_MATERIAL_CORPUS_NONE 0xFFFFFFFFU

// geometry-mode bits this renderer actually consults
#define PSP_GFX_DL_MATERIAL_GEOMETRY_MASK \
    (G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH | G_CULL_BOTH | G_FOG | G_LIGHTING | G_TEXTURE_GEN)

typedef struct {
    u32 key;
    u32 combineMode;
    u32 otherModeH;
    u32 otherModeL;
    u32 geometryMode;
    u32 textureFormat;
    u32 textureSize;
    u32 applyCount;
    u32 triangleCount;
    u8 textured;
    u8 textureEnv;
    u8 wrapS;
    u8 wrapT;
    u8 alphaTest;
    u8 blend;
    u8 premultiplied;
    u8 pointFilter;
    u8 depthTest;
    u8 depthWrite;
    u8 fog;
} PspGfxDlMaterialCorpusEntry;

static PspGfxDlMaterialCorpusEntry sPspGfxDlMaterialCorpus[PSP_GFX_DL_MATERIAL_CORPUS_ENTRIES];
static u32 sPspGfxDlMaterialCorpusCount;
static u32 sPspGfxDlMaterialCorpusOverflow;
static u32 sPspGfxDlMaterialCorpusCurrent = PSP_GFX_DL_MATERIAL_CORPUS_NONE;
static u32 sPspGfxDlMaterialCorpusTriangles;
static u32 sPspGfxDlMaterialCorpusUnattributed;

#define PSP_GFX_DL_MATERIAL_CLASS_SEEN_ENTRIES 256
#define PSP_GFX_DL_MATERIAL_CLASS_CACHE_WAYS 4

typedef struct {
    u32 key;
    u32 signature;
    u32 lastSequence;
    u8 valid;
} PspGfxDlMaterialClassSeenEntry;

typedef struct {
    u32 key;
    u8 valid;
} PspGfxDlMaterialClassCacheEntry;

typedef struct {
    PspGfxDlMaterialClassCacheEntry entries[PSP_GFX_DL_MATERIAL_CLASS_CACHE_WAYS];
    u8 nextWay;
} PspGfxDlMaterialClassCacheSet;

typedef struct {
    u32 dirtyResolves;
    u32 immediateHits;
    u32 uniqueKeys;
    u32 seenOverflow;
    u32 signatureMismatches;
    u32 firstMismatchKey;
    u32 firstMismatchExpected;
    u32 firstMismatchActual;
    u32 sequence;
    u32 reuseDistance[6];
    u32 direct16Hits;
    u32 direct16Misses;
    u32 assoc16Hits;
    u32 assoc16Misses;
    u32 direct32Hits;
    u32 direct32Misses;
    u32 assoc32Hits;
    u32 assoc32Misses;
    u32 assoc128Hits;
    u32 assoc128Misses;
    u32 lastKey;
    int lastValid;
} PspGfxDlMaterialClassStats;

typedef struct {
    u32 mux0;
    u32 mux1;
    u8 valid;
} PspGfxDlCombineCacheEntry;

typedef struct {
    PspGfxDlCombineCacheEntry entries[PSP_GFX_DL_MATERIAL_CLASS_CACHE_WAYS];
    u8 nextWay;
} PspGfxDlCombineCacheSet;

typedef struct {
    u32 commands;
    u32 immediateHits;
    u32 uniqueKeys;
    u32 seenOverflow;
    u32 direct32Hits;
    u32 direct32Misses;
    u32 assoc32Hits;
    u32 assoc32Misses;
    u32 lastMux0;
    u32 lastMux1;
    int lastValid;
} PspGfxDlCombineCacheStats;

static PspGfxDlMaterialClassSeenEntry
    sPspGfxDlMaterialClassSeen[PSP_GFX_DL_MATERIAL_CLASS_SEEN_ENTRIES];
static PspGfxDlMaterialClassCacheEntry sPspGfxDlMaterialClassDirect16[16];
static PspGfxDlMaterialClassCacheEntry sPspGfxDlMaterialClassDirect32[32];
static PspGfxDlMaterialClassCacheSet sPspGfxDlMaterialClassAssoc16[4];
static PspGfxDlMaterialClassCacheSet sPspGfxDlMaterialClassAssoc32[8];
static PspGfxDlMaterialClassCacheSet sPspGfxDlMaterialClassAssoc128[32];
static PspGfxDlMaterialClassStats sPspGfxDlMaterialClassStats;

static PspGfxDlCombineCacheEntry sPspGfxDlCombineSeen[PSP_GFX_DL_MATERIAL_CLASS_SEEN_ENTRIES];
static PspGfxDlCombineCacheEntry sPspGfxDlCombineDirect32[32];
static PspGfxDlCombineCacheSet sPspGfxDlCombineAssoc32[8];
static PspGfxDlCombineCacheStats sPspGfxDlCombineCacheStats;
#endif

static PspGfxVertex
    sPspGfxDlBatch[PSP_GFX_DL_BATCH_VERTICES]
    __attribute__((aligned(16)));

// the append sites write through these, so the current target is either a pool
// slot or the standalone buffer used for geometry that must not be reordered
static PspGfxVertex* sPspGfxDlBatchCursor = sPspGfxDlBatch;
static u32 sPspGfxDlBatchCapacity = PSP_GFX_DL_BATCH_VERTICES;
#define PSP_GFX_DL_BATCH sPspGfxDlBatchCursor
#define PSP_GFX_DL_BATCH_CAP sPspGfxDlBatchCapacity

#if PSP_ORIGINAL_FOG
static u8 sPspGfxDlBatchFogAlpha[PSP_GFX_DL_BATCH_VERTICES] __attribute__((aligned(16)));
static u8* sPspGfxDlBatchFogAlphaCursor = sPspGfxDlBatchFogAlpha;
static PspGfxFogVertex sPspGfxDlFogBatch[PSP_GFX_DL_BATCH_VERTICES] __attribute__((aligned(16)));
#define PSP_GFX_DL_BATCH_FOG_ALPHA sPspGfxDlBatchFogAlphaCursor
#endif

static n64psp_vec4f
    sPspGfxDlTransformInput[PSP_GFX_DL_MAX_VERTICES]
    __attribute__((aligned(16), used));

static n64psp_vec4f_pair
    sPspGfxDlTransformOutput[PSP_GFX_DL_MAX_VERTICES]
    __attribute__((aligned(16), used));

static n64psp_snorm8x4
    sPspGfxDlLightingNormals[PSP_GFX_DL_MAX_VERTICES]
    __attribute__((aligned(16), used));

static n64psp_vec4f
    sPspGfxDlLightingOutput[PSP_GFX_DL_MAX_VERTICES]
    __attribute__((aligned(16)));

static n64psp_texcoord_s10_5
    sPspGfxDlTexgenOutput[PSP_GFX_DL_MAX_VERTICES]
    __attribute__((aligned(16)));

static n64psp_vec4f
    sPspGfxDlLightingAmbient
    __attribute__((aligned(16)));

static n64psp_directional_lightf
    sPspGfxDlLightingLights[7]
    __attribute__((aligned(16)));

static n64psp_directional_lightf
    sPspGfxDlGroupedLightingLights[2]
    __attribute__((aligned(16)));

static void psp_gfx_dl_mark_effective_material_dirty(PspGfxDlContext* ctx) {
    ctx->effectiveMaterial.dirty = 1;
}

static void psp_gfx_dl_mark_material_classification_dirty(PspGfxDlContext* ctx) {
    ctx->effectiveMaterial.classification.dirty = 1;
}

static void psp_gfx_dl_mark_effective_depth_dirty(PspGfxDlContext* ctx) {
    ctx->effectiveDepth.dirty = 1;
}

static void psp_gfx_dl_mark_effective_fog_dirty(PspGfxDlContext* ctx) {
    ctx->effectiveFog.dirty = 1;
}

static void psp_gfx_dl_mark_effective_state_dirty(PspGfxDlContext* ctx) {
    psp_gfx_dl_mark_effective_material_dirty(ctx);
    psp_gfx_dl_mark_effective_depth_dirty(ctx);
    psp_gfx_dl_mark_effective_fog_dirty(ctx);
}

#if PSP_LOG_ENABLED || PSP_RENDERER_DIAGNOSTICS
static int sLoggedFirstDrawableTask;
static int sLoggedFirstLightingTask;
static int sLoggedTexturedClipSample;
static u32 sLoggedRejectedDlTargets;
#endif

static int psp_gfx_dl_prepare_texture(PspGfxDlContext* ctx, int premultiply);
static int psp_gfx_dl_blend_enabled(PspGfxDlContext* ctx);
static int psp_gfx_dl_baked_env_blend_texture_enabled(const PspGfxDlContext* ctx);

// Calculated lighting always uses the shared square root transfer
// Combine inputs must not be transformed again downstream
static u8 psp_gfx_dl_remap_lighting(float value) {
    if (value <= 0.0f) {
        return 0;
    }
    if (value >= 255.0f) {
        return 255;
    }

    return gPspGfxColorTransferLut[(u32) value];
}

static u8 psp_gfx_dl_float_to_u8(float value) {
    if (value <= 0.0f) {
        return 0;
    }
    if (value >= 1.0f) {
        return 255;
    }

    return (u8) ((value * 255.0f) + 0.5f);
}

static u32 psp_gfx_dl_pack_rgba(float r, float g, float b, float a) {
    u32 red = psp_gfx_dl_float_to_u8(r);
    u32 green = psp_gfx_dl_float_to_u8(g);
    u32 blue = psp_gfx_dl_float_to_u8(b);
    u32 alpha = psp_gfx_dl_float_to_u8(a);

    return red |
           (green << 8) |
           (blue << 16) |
           (alpha << 24);
}

static u32 psp_gfx_dl_pack_rgba_u8(u32 r, u32 g, u32 b, u32 a, int premultiplied) {
    if (premultiplied) {
        r = ((r * a) + 127U) / 255U;
        g = ((g * a) + 127U) / 255U;
        b = ((b * a) + 127U) / 255U;
    }
    return r | (g << 8) | (b << 16) | (a << 24);
}

/* Fill-rectangle colours only; RGB carries the transfer policy, alpha raw. */
static u32 psp_gfx_dl_rgba5551_to_rgba8888(u16 color) {
    return psp_gfx_rgba5551_to_abgr8888(color);
}

static u32 psp_gfx_dl_primitive_color(const PspGfxDlContext* ctx) {
    return psp_gfx_dl_pack_rgba_u8(ctx->primitiveR, ctx->primitiveG, ctx->primitiveB, ctx->primitiveA, 0);
}

static u32 psp_gfx_dl_primitive_rgb_texture_env_color(const PspGfxDlContext* ctx) {
    return psp_gfx_dl_pack_rgba_u8(ctx->primitiveR, ctx->primitiveG, ctx->primitiveB, 255U, 0);
}

static u32 psp_gfx_dl_environment_color(const PspGfxDlContext* ctx) {
    return psp_gfx_dl_pack_rgba_u8(ctx->environmentR, ctx->environmentG, ctx->environmentB, ctx->environmentA, 0);
}

static void psp_gfx_dl_get_fog_projection(const float matrix[4][4],
                                          PspGfxDlFogProjection* projection) {
    projection->p22 = matrix[2][2];
    projection->p23 = matrix[2][3];
    projection->p32 = matrix[3][2];
    projection->p33 = matrix[3][3];
}

static float psp_gfx_dl_fog_distance(const PspGfxDlFogProjection* projection, float ndcZ) {
    float denominator = projection->p22 - (ndcZ * projection->p23);

    if ((denominator > -0.000001f) && (denominator < 0.000001f)) {
        return 0.0f;
    }
    return (projection->p32 - (ndcZ * projection->p33)) / denominator;
}

#if !PSP_ORIGINAL_FOG
typedef struct {
    float projection22;
    float projection23;
    float projection32;
    float projection33;
    float start;
    float end;
    s16 fogMul;
    s16 fogOffset;
    int valid;
    int success;
} PspGfxDlApproxFogFit;

static PspGfxDlApproxFogFit sPspGfxDlApproxFogFits[4];
static u32 sPspGfxDlNextApproxFogFit;

static int psp_gfx_dl_black_fog_minimax_feasible(const float distances[23], const float values[23],
                                                 float error, float* slope, float* intercept) {
    float slopeLow = 0.000001f;
    float slopeHigh = 1000000.0f;
    float interceptLow = -1000000.0f;
    float interceptHigh = 0.0f;
    u32 i;
    u32 j;

    for (i = 0; i < 23; i++) {
        float minimumSlope = (values[i] - error) / distances[i];

        if (minimumSlope > slopeLow) {
            slopeLow = minimumSlope;
        }
        for (j = i + 1; j < 23; j++) {
            float distanceSpan = distances[j] - distances[i];
            float valueSpan = values[j] - values[i];
            float pairLow;
            float pairHigh;

            if (distanceSpan <= 0.0f) {
                return 0;
            }
            pairLow = (valueSpan - (2.0f * error)) / distanceSpan;
            pairHigh = (valueSpan + (2.0f * error)) / distanceSpan;
            if (pairLow > slopeLow) {
                slopeLow = pairLow;
            }
            if (pairHigh < slopeHigh) {
                slopeHigh = pairHigh;
            }
        }
    }
    if (slopeHigh < slopeLow) {
        return 0;
    }
    *slope = (slopeLow + slopeHigh) * 0.5f;
    for (i = 0; i < 23; i++) {
        float sampleLow = values[i] - error - (*slope * distances[i]);
        float sampleHigh = values[i] + error - (*slope * distances[i]);

        if (sampleLow > interceptLow) {
            interceptLow = sampleLow;
        }
        if (sampleHigh < interceptHigh) {
            interceptHigh = sampleHigh;
        }
    }
    if (interceptHigh < interceptLow) {
        return 0;
    }
    *intercept = (interceptLow + interceptHigh) * 0.5f;
    return 1;
}

static int psp_gfx_dl_fit_black_fog_curve(const PspGfxDlFogProjection* projection, s16 fogMul,
                                          s16 fogOffset, float* start, float* end) {
    float distances[23];
    float values[23];
    float errorLow = 0.0f;
    float errorHigh = 1.0f;
    float slope = 0.0f;
    float intercept = 0.0f;
    u32 i;

    for (i = 0; i < 23; i++) {
        u32 q = i + 8U;
        float alpha = (float) ((q << 3) + 4U);
        float ndcZ = (alpha - (float) fogOffset) / (float) fogMul;

        distances[i] = psp_gfx_dl_fog_distance(projection, ndcZ);
        values[i] = (float) sPspGfxDlPresentedFogAlpha[q] / 255.0f;
    }
    for (i = 0; i < 24; i++) {
        float error = (errorLow + errorHigh) * 0.5f;

        if (psp_gfx_dl_black_fog_minimax_feasible(distances, values, error,
                                                   &slope, &intercept)) {
            errorHigh = error;
        } else {
            errorLow = error;
        }
    }
    if (!psp_gfx_dl_black_fog_minimax_feasible(distances, values, errorHigh,
                                                &slope, &intercept) ||
        (slope <= 0.000001f)) {
        return 0;
    }
    *start = -intercept / slope;
    *end = (1.0f - intercept) / slope;
    return (*start >= 0.0f) && (*end > *start);
}

static int psp_gfx_dl_get_black_fog_curve(const PspGfxDlFogProjection* projection, s16 fogMul,
                                          s16 fogOffset, float* start, float* end) {
    PspGfxDlApproxFogFit* fit;
    u32 i;

    for (i = 0; i < ARRAY_COUNT(sPspGfxDlApproxFogFits); i++) {
        fit = &sPspGfxDlApproxFogFits[i];
        if (fit->valid && (fit->fogMul == fogMul) && (fit->fogOffset == fogOffset) &&
            (fit->projection22 == projection->p22) && (fit->projection23 == projection->p23) &&
            (fit->projection32 == projection->p32) && (fit->projection33 == projection->p33)) {
            goto found;
        }
    }

    fit = &sPspGfxDlApproxFogFits[sPspGfxDlNextApproxFogFit];
    sPspGfxDlNextApproxFogFit = (sPspGfxDlNextApproxFogFit + 1) % ARRAY_COUNT(sPspGfxDlApproxFogFits);
    fit->projection22 = projection->p22;
    fit->projection23 = projection->p23;
    fit->projection32 = projection->p32;
    fit->projection33 = projection->p33;
    fit->fogMul = fogMul;
    fit->fogOffset = fogOffset;
    fit->valid = 1;
    // Rejected fits also repeat across draws
    fit->success = psp_gfx_dl_fit_black_fog_curve(projection, fogMul, fogOffset, &fit->start, &fit->end);

found:
    if (!fit->success) {
        return 0;
    }
    *start = fit->start;
    *end = fit->end;
    return 1;
}
#endif

static PspGfxTextureWrap psp_gfx_dl_texture_wrap(u32 mode, u32 mask) {
    if ((mode & G_TX_CLAMP) != 0) {
        return PSP_GFX_WRAP_CLAMP;
    }
    if (mask == G_TX_NOMASK) {
        return PSP_GFX_WRAP_CLAMP;
    }
    if ((mode & G_TX_MIRROR) != 0) {
        return PSP_GFX_WRAP_MIRROR;
    }
    return PSP_GFX_WRAP_REPEAT;
}

#define PSP_GFX_DL_ENCODED_MIRROR(ctx, mode, mask) \
    (!(ctx)->textureMirrorFallback && (((mode) & G_TX_MIRROR) != 0) && ((mask) != G_TX_NOMASK))

static PspGfxTextureWrap psp_gfx_dl_texture_draw_wrap(u32 mode, u32 mask, int needsWrap) {
    if (((mode & G_TX_MIRROR) != 0) && !needsWrap) {
        return PSP_GFX_WRAP_CLAMP;
    }
    return psp_gfx_dl_texture_wrap(mode, mask);
}

static PspGfxTextureWrap psp_gfx_dl_texture_material_wrap(const PspGfxDlContext* ctx, u32 mode, u32 mask) {
    if (PSP_GFX_DL_ENCODED_MIRROR(ctx, mode, mask)) {
        return PSP_GFX_WRAP_REPEAT;
    }
    return psp_gfx_dl_texture_wrap(mode, mask);
}

static PspGfxTextureWrap psp_gfx_dl_texture_fallback_wrap(const PspGfxDlVertex* const* vertices,
                                                         u32 count, u32 uploadSize, int tAxis) {
    u32 limit = uploadSize << 5;
    u32 i;

    for (i = 0; i < count; i++) {
        s16 coord = tAxis ? vertices[i]->t : vertices[i]->s;

        if ((u32) (s32) coord > limit) {
            return PSP_GFX_WRAP_MIRROR;
        }
    }
    return PSP_GFX_WRAP_CLAMP;
}

#if PROFILE_PHASES
static void psp_gfx_dl_profile_triangle_wrap(const PspGfxDlContext* ctx, u32 mode, u32 mask,
                                             PspGfxTextureWrap wrap) {
    if (!PSP_GFX_DL_ENCODED_MIRROR(ctx, mode, mask)) {
        if ((mode & G_TX_MIRROR) == 0) {
            PspProfiler_CountMirrorClassification(0, 1, 0, 0);
        } else {
            PspProfiler_CountMirrorClassification(1, 0, wrap == PSP_GFX_WRAP_CLAMP,
                                                  wrap == PSP_GFX_WRAP_MIRROR);
        }
    }
}

static void psp_gfx_dl_profile_mirror_texture(PspGfxDlContext* ctx, int clampS, int clampT,
                                               u32 triangles) {
    u32 mirrorS = (ctx->textureCms & G_TX_MIRROR) != 0;
    u32 mirrorT = (ctx->textureCmt & G_TX_MIRROR) != 0;
    u32 palette = (u32) ctx->texturePalette;

    if ((ctx->textureFormat == G_IM_FMT_CI) && (ctx->textureSize == G_IM_SIZ_4b)) {
        palette += ctx->texturePaletteIndex * 16U * sizeof(u16);
    }
    PspProfiler_RecordMirrorTexture((u32) ctx->textureImage, palette,
                                    PspGfxBackend_TextureDebugId(ctx->texture),
                                    PspGfxBackend_TextureDebugGeneration(ctx->texture),
                                    ctx->textureFormat, ctx->textureSize,
                                    ctx->textureWidth, ctx->textureHeight, ctx->textureUploadWidth,
                                    ctx->textureUploadHeight, mirrorS, mirrorT, mirrorS && clampS,
                                    mirrorS && !clampS, mirrorT && clampT, mirrorT && !clampT,
                                    triangles);
}
#endif

static float psp_gfx_dl_normalize_s10_5_scaled(s16 coord, u32 uploadSize, u32 uploadOffset, s32 tileOrigin,
                                               s32 scale) {
    float scaledCoord = ((float) coord * (float) scale) / 65536.0f;

    if (uploadSize == 0) {
        return 0.0f;
    }
    return (scaledCoord - ((float) tileOrigin * 8.0f) + ((float) uploadOffset * 32.0f)) /
           (32.0f * (float) uploadSize);
}

static float psp_gfx_dl_normalize_s10_5_s(const PspGfxDlContext* ctx, s16 coord, u32 uploadSize, s32 tileOrigin) {
    return psp_gfx_dl_normalize_s10_5_scaled(coord, uploadSize, ctx->textureUploadX, tileOrigin,
                                             ctx->textureScaleS);
}

static float psp_gfx_dl_normalize_s10_5_t(const PspGfxDlContext* ctx, s16 coord, u32 uploadSize, s32 tileOrigin) {
    return psp_gfx_dl_normalize_s10_5_scaled(coord, uploadSize, ctx->textureUploadY, tileOrigin,
                                             ctx->textureScaleT);
}

static void psp_gfx_dl_update_texture_uv_coefficients(PspGfxDlContext* ctx) {
    float inverseSize;

    if (!ctx->textureUvCoefficientsDirty) {
        return;
    }
    if (ctx->textureUploadWidth != 0) {
        inverseSize = 1.0f / (32.0f * (float) ctx->textureUploadWidth);
        ctx->textureUvMulS = ((float) ctx->textureScaleS / 65536.0f) * inverseSize;
        ctx->textureUvAddS = (-(float) ctx->textureTileUls * 8.0f +
                              (float) ctx->textureUploadX * 32.0f) * inverseSize;
    } else {
        ctx->textureUvMulS = 0.0f;
        ctx->textureUvAddS = 0.0f;
    }
    if (ctx->textureUploadHeight != 0) {
        inverseSize = 1.0f / (32.0f * (float) ctx->textureUploadHeight);
        ctx->textureUvMulT = ((float) ctx->textureScaleT / 65536.0f) * inverseSize;
        ctx->textureUvAddT = (-(float) ctx->textureTileUlt * 8.0f +
                              (float) ctx->textureUploadY * 32.0f) * inverseSize;
    } else {
        ctx->textureUvMulT = 0.0f;
        ctx->textureUvAddT = 0.0f;
    }
    ctx->textureUvCoefficientsDirty = 0;
}

static float psp_gfx_dl_normalize_texel_coord(float coord, u32 uploadSize, u32 uploadOffset, s32 tileOrigin) {
    float result;

    if (uploadSize == 0) {
        result = 0.0f;
    } else {
        result = (coord - ((float) tileOrigin * 0.25f) + (float) uploadOffset) / (float) uploadSize;
    }
    return result;
}

static void psp_gfx_dl_apply_depth_bias(PspGfxDlContext* ctx, float* z) {
    if (ctx->terrainDepthBias) {
        if (ctx->batchPretransformed) {
            *z -= PSP_GFX_DL_TERRAIN_DEPTH_BIAS_NDC;
        } else {
            *z += PSP_GFX_DL_TERRAIN_DEPTH_BIAS_VIEW;
        }
    } else if (!ctx->batchDepthBias) {
        return;
    } else if (ctx->batchPretransformed) {
        *z -= PSP_GFX_DL_DEPTH_BIAS_NDC;
    } else {
        *z += PSP_GFX_DL_DEPTH_BIAS_VIEW;
    }
}

static int psp_gfx_dl_rgba16_coverage_alpha_enabled(PspGfxDlContext* ctx) {
    return ctx->combineUsesTextureAlpha && psp_gfx_dl_blend_enabled(ctx) &&
           ((ctx->otherModeL & CVG_DST_SAVE) == CVG_DST_SAVE) &&
           ((ctx->otherModeL & 3U) == G_AC_NONE) &&
           (ctx->textureFormat == G_IM_FMT_RGBA) && (ctx->textureSize == G_IM_SIZ_16b);
}

static int psp_gfx_dl_soft_coverage_material(PspGfxDlContext* ctx) {
    return ctx->combineUsesTextureAlpha && psp_gfx_dl_blend_enabled(ctx) &&
           ((ctx->otherModeL & CVG_DST_SAVE) == CVG_DST_SAVE) &&
           ((ctx->otherModeL & 3U) == G_AC_NONE);
}

static int psp_gfx_dl_soft_coverage_texture_enabled(PspGfxDlContext* ctx) {
    return psp_gfx_dl_soft_coverage_material(ctx) && (ctx->textureFormat == G_IM_FMT_IA) &&
           ((ctx->textureSize == G_IM_SIZ_8b) || (ctx->textureSize == G_IM_SIZ_16b));
}

static int psp_gfx_dl_alpha_test_enabled(PspGfxDlContext* ctx) {
    if (psp_gfx_dl_rgba16_coverage_alpha_enabled(ctx)) {
        if (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA) {
            return 1;
        }
        return ((ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA) &&
                ((ctx->otherModeH & (3U << G_MDSFT_CYCLETYPE)) == G_CYC_1CYCLE)) ? 0 : 2;
    }
    if (psp_gfx_dl_soft_coverage_texture_enabled(ctx)) {
        return 1;
    }
    return ctx->combineUsesTextureAlpha &&
           (((ctx->otherModeL & 3U) != G_AC_NONE) || ((ctx->otherModeL & CVG_X_ALPHA) != 0));
}

static int psp_gfx_dl_is_training_backdrop_texture(const void* image) {
    return (image == aTrBackdropBottomTex) || (image == aTrBackdropTopTex);
}

static int psp_gfx_dl_effective_point_filter(PspGfxDlContext* ctx) {
    u32 filter = ctx->otherModeH & (3U << G_MDSFT_TEXTFILT);
    int trainingBackdrop = psp_gfx_dl_is_training_backdrop_texture(ctx->textureImage);

    return (filter == G_TF_POINT) ||
           (trainingBackdrop && psp_gfx_dl_rgba16_coverage_alpha_enabled(ctx));
}

static int psp_gfx_dl_blend_enabled(PspGfxDlContext* ctx) {
    return ctx->combineUsesTextureAlpha && ((ctx->otherModeL & FORCE_BL) != 0);
}

static u32 psp_gfx_dl_material_class_other_mode_l(u32 otherModeL) {
    u32 value = (u32) ((otherModeL & 3U) != G_AC_NONE);

    value |= (u32) ((otherModeL & CVG_DST_SAVE) == CVG_DST_SAVE) << 1;
    value |= (u32) ((otherModeL & CVG_X_ALPHA) != 0) << 2;
    value |= (u32) ((otherModeL & FORCE_BL) != 0) << 3;
    return value;
}

static u32 psp_gfx_dl_material_class_other_mode_h(u32 otherModeH) {
    u32 value = (u32) ((otherModeH & (3U << G_MDSFT_CYCLETYPE)) == G_CYC_1CYCLE);

    value |= (u32) ((otherModeH & (3U << G_MDSFT_TEXTFILT)) == G_TF_POINT) << 1;
    return value;
}

static int psp_gfx_dl_depth_bias_enabled(PspGfxDlContext* ctx) {
    return ((ctx->geometryMode & G_ZBUFFER) != 0) &&
           ((ctx->otherModeL & Z_CMP) != 0) &&
           ((ctx->otherModeL & Z_UPD) == 0) &&
           ((ctx->otherModeL & FORCE_BL) != 0) &&
           ((ctx->otherModeL & CVG_DST_SAVE) == CVG_DST_SAVE) &&
           ((ctx->otherModeL & ZMODE_DEC) == ZMODE_XLU);
}

static int psp_gfx_dl_premultiplied_blend_enabled(PspGfxDlContext* ctx) {
    if (ctx->combineMode == PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND) {
        return 0;
    }
    return psp_gfx_dl_blend_enabled(ctx) && ((ctx->otherModeL & CVG_DST_SAVE) == CVG_DST_SAVE) &&
           (ctx->textureFormat == G_IM_FMT_RGBA) &&
           ((ctx->textureSize == G_IM_SIZ_16b) || (ctx->textureSize == G_IM_SIZ_32b));
}

static int psp_gfx_dl_baked_env_blend_texture_enabled(const PspGfxDlContext* ctx) {
    if (ctx->combineMode != PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND) {
        return 0;
    }
    return ((ctx->textureFormat == G_IM_FMT_RGBA) && (ctx->textureSize == G_IM_SIZ_32b)) ||
           ((ctx->textureFormat == G_IM_FMT_IA) && (ctx->textureSize == G_IM_SIZ_8b));
}

static PspGfxTextureEnv psp_gfx_dl_texture_env_for_combine(const PspGfxDlContext* ctx) {
    if (psp_gfx_dl_baked_env_blend_texture_enabled(ctx)) {
        return PSP_GFX_TEX_MODULATE;
    }
    if (ctx->combineMode == PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND) {
        return PSP_GFX_TEX_BLEND;
    }
    if ((ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA) ||
        (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_ALPHA) ||
        (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA) ||
        (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA)) {
        return PSP_GFX_TEX_MODULATE;
    }
    return PSP_GFX_TEX_REPLACE;
}

#if PSP_RENDERER_DIAGNOSTICS
static u32 psp_gfx_dl_material_class_key(const PspGfxDlContext* ctx) {
    u32 key = (u32) ctx->combineMode & 0xFU;
    int trainingBackdrop = psp_gfx_dl_is_training_backdrop_texture(ctx->textureImage);

    key |= (u32) (ctx->combineUsesTextureAlpha != 0) << 4;
    key |= (ctx->textureFormat & 0x7U) << 5;
    key |= (ctx->textureSize & 0x3U) << 8;
    key |= (u32) ((ctx->otherModeL & 3U) != G_AC_NONE) << 10;
    key |= (u32) ((ctx->otherModeL & CVG_DST_SAVE) == CVG_DST_SAVE) << 11;
    key |= (u32) ((ctx->otherModeL & CVG_X_ALPHA) != 0) << 12;
    key |= (u32) ((ctx->otherModeL & FORCE_BL) != 0) << 13;
    key |= (u32) ((ctx->otherModeH & (3U << G_MDSFT_CYCLETYPE)) == G_CYC_1CYCLE) << 14;
    key |= (u32) ((ctx->otherModeH & (3U << G_MDSFT_TEXTFILT)) == G_TF_POINT) << 15;
    key |= (u32) trainingBackdrop << 16;
    return key;
}

static u32 psp_gfx_dl_material_class_signature(const PspGfxDlContext* ctx) {
    const PspGfxDlEffectiveMaterialState* material = &ctx->effectiveMaterial;
    const PspGfxDlMaterialClassification* classification = &material->classification;
    int bakedEnvBlend = psp_gfx_dl_baked_env_blend_texture_enabled(ctx);
    int primitiveEnvColor =
        !bakedEnvBlend && (ctx->combineMode == PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND);
    u32 signature = (u32) classification->textureEnv & 0x3U;

    signature |= ((u32) classification->alphaTest & 0x3U) << 2;
    signature |= (u32) (classification->blend != 0) << 4;
    signature |= (u32) (classification->premultiplied != 0) << 5;
    signature |= (u32) (classification->pointFilter != 0) << 6;
    signature |= (u32) bakedEnvBlend << 7;
    signature |= (u32) primitiveEnvColor << 8;
    return signature;
}

static u32 psp_gfx_dl_material_class_hash(u32 key) {
    return key ^ (key >> 5) ^ (key >> 10) ^ (key >> 15);
}

static int psp_gfx_dl_material_class_direct_note(PspGfxDlMaterialClassCacheEntry* entries,
                                                 u32 entryCount, u32 key) {
    PspGfxDlMaterialClassCacheEntry* entry =
        &entries[psp_gfx_dl_material_class_hash(key) & (entryCount - 1U)];
    int hit = entry->valid && (entry->key == key);

    if (!hit) {
        entry->key = key;
        entry->valid = 1;
    }
    return hit;
}

static int psp_gfx_dl_material_class_assoc_note(PspGfxDlMaterialClassCacheSet* sets,
                                                u32 setCount, u32 key) {
    PspGfxDlMaterialClassCacheSet* set =
        &sets[psp_gfx_dl_material_class_hash(key) & (setCount - 1U)];
    PspGfxDlMaterialClassCacheEntry* entry;
    u32 way;

    for (way = 0; way < PSP_GFX_DL_MATERIAL_CLASS_CACHE_WAYS; way++) {
        entry = &set->entries[way];
        if (entry->valid && (entry->key == key)) {
            return 1;
        }
    }
    for (way = 0; way < PSP_GFX_DL_MATERIAL_CLASS_CACHE_WAYS; way++) {
        if (!set->entries[way].valid) {
            break;
        }
    }
    if (way == PSP_GFX_DL_MATERIAL_CLASS_CACHE_WAYS) {
        way = set->nextWay;
        set->nextWay = (u8) ((set->nextWay + 1U) % PSP_GFX_DL_MATERIAL_CLASS_CACHE_WAYS);
    }
    entry = &set->entries[way];
    entry->key = key;
    entry->valid = 1;
    return 0;
}

static int psp_gfx_dl_material_class_seen_note(u32 key, u32 signature, u32* reuseDistance) {
    PspGfxDlMaterialClassStats* stats = &sPspGfxDlMaterialClassStats;
    u32 slot = psp_gfx_dl_material_class_hash(key) & (PSP_GFX_DL_MATERIAL_CLASS_SEEN_ENTRIES - 1U);
    u32 probe;

    *reuseDistance = 0;
    for (probe = 0; probe < PSP_GFX_DL_MATERIAL_CLASS_SEEN_ENTRIES; probe++) {
        PspGfxDlMaterialClassSeenEntry* entry = &sPspGfxDlMaterialClassSeen[slot];

        if (!entry->valid) {
            entry->key = key;
            entry->signature = signature;
            entry->lastSequence = stats->sequence;
            entry->valid = 1;
            stats->uniqueKeys++;
            return 0;
        }
        if (entry->key == key) {
            *reuseDistance = stats->sequence - entry->lastSequence;
            entry->lastSequence = stats->sequence;
            if (entry->signature != signature) {
                if (stats->signatureMismatches == 0) {
                    stats->firstMismatchKey = key;
                    stats->firstMismatchExpected = entry->signature;
                    stats->firstMismatchActual = signature;
                }
                stats->signatureMismatches++;
            }
            return 1;
        }
        slot = (slot + 1U) & (PSP_GFX_DL_MATERIAL_CLASS_SEEN_ENTRIES - 1U);
    }
    stats->seenOverflow++;
    return -1;
}

static void psp_gfx_dl_material_class_note(u32 key, u32 signature) {
    PspGfxDlMaterialClassStats* stats = &sPspGfxDlMaterialClassStats;
    u32 reuseDistance;
    int immediate = stats->lastValid && (stats->lastKey == key);
    int seen;
    int hit;

    stats->dirtyResolves++;
    stats->sequence++;
    if (immediate) {
        stats->immediateHits++;
    }
    seen = psp_gfx_dl_material_class_seen_note(key, signature, &reuseDistance);
    if (seen > 0) {
        u32 bucket = (reuseDistance <= 1U) ? 0U :
                     (reuseDistance <= 4U) ? 1U :
                     (reuseDistance <= 8U) ? 2U :
                     (reuseDistance <= 16U) ? 3U :
                     (reuseDistance <= 32U) ? 4U : 5U;

        stats->reuseDistance[bucket]++;
    }

    if (!immediate) {
        hit = psp_gfx_dl_material_class_direct_note(sPspGfxDlMaterialClassDirect16, 16, key);
        stats->direct16Hits += hit;
        stats->direct16Misses += !hit;
        hit = psp_gfx_dl_material_class_assoc_note(sPspGfxDlMaterialClassAssoc16, 4, key);
        stats->assoc16Hits += hit;
        stats->assoc16Misses += !hit;
        hit = psp_gfx_dl_material_class_direct_note(sPspGfxDlMaterialClassDirect32, 32, key);
        stats->direct32Hits += hit;
        stats->direct32Misses += !hit;
        hit = psp_gfx_dl_material_class_assoc_note(sPspGfxDlMaterialClassAssoc32, 8, key);
        stats->assoc32Hits += hit;
        stats->assoc32Misses += !hit;
        hit = psp_gfx_dl_material_class_assoc_note(sPspGfxDlMaterialClassAssoc128, 32, key);
        stats->assoc128Hits += hit;
        stats->assoc128Misses += !hit;
    }
    stats->lastKey = key;
    stats->lastValid = 1;
}

static u32 psp_gfx_dl_combine_key_hash(u32 mux0, u32 mux1) {
    u32 hash = mux0 ^ mux1 ^ (mux1 >> 16);

    return hash ^ (hash >> 7) ^ (hash >> 15);
}

static int psp_gfx_dl_combine_direct_note(PspGfxDlCombineCacheEntry* entries,
                                          u32 entryCount, u32 mux0, u32 mux1) {
    PspGfxDlCombineCacheEntry* entry =
        &entries[psp_gfx_dl_combine_key_hash(mux0, mux1) & (entryCount - 1U)];
    int hit = entry->valid && (entry->mux0 == mux0) && (entry->mux1 == mux1);

    if (!hit) {
        entry->mux0 = mux0;
        entry->mux1 = mux1;
        entry->valid = 1;
    }
    return hit;
}

static int psp_gfx_dl_combine_assoc_note(PspGfxDlCombineCacheSet* sets, u32 setCount,
                                         u32 mux0, u32 mux1) {
    PspGfxDlCombineCacheSet* set =
        &sets[psp_gfx_dl_combine_key_hash(mux0, mux1) & (setCount - 1U)];
    PspGfxDlCombineCacheEntry* entry;
    u32 way;

    for (way = 0; way < PSP_GFX_DL_MATERIAL_CLASS_CACHE_WAYS; way++) {
        entry = &set->entries[way];
        if (entry->valid && (entry->mux0 == mux0) && (entry->mux1 == mux1)) {
            return 1;
        }
    }
    for (way = 0; way < PSP_GFX_DL_MATERIAL_CLASS_CACHE_WAYS; way++) {
        if (!set->entries[way].valid) {
            break;
        }
    }
    if (way == PSP_GFX_DL_MATERIAL_CLASS_CACHE_WAYS) {
        way = set->nextWay;
        set->nextWay = (u8) ((set->nextWay + 1U) % PSP_GFX_DL_MATERIAL_CLASS_CACHE_WAYS);
    }
    entry = &set->entries[way];
    entry->mux0 = mux0;
    entry->mux1 = mux1;
    entry->valid = 1;
    return 0;
}

static void psp_gfx_dl_combine_seen_note(u32 mux0, u32 mux1) {
    PspGfxDlCombineCacheStats* stats = &sPspGfxDlCombineCacheStats;
    u32 slot = psp_gfx_dl_combine_key_hash(mux0, mux1) &
               (PSP_GFX_DL_MATERIAL_CLASS_SEEN_ENTRIES - 1U);
    u32 probe;

    for (probe = 0; probe < PSP_GFX_DL_MATERIAL_CLASS_SEEN_ENTRIES; probe++) {
        PspGfxDlCombineCacheEntry* entry = &sPspGfxDlCombineSeen[slot];

        if (!entry->valid) {
            entry->mux0 = mux0;
            entry->mux1 = mux1;
            entry->valid = 1;
            stats->uniqueKeys++;
            return;
        }
        if ((entry->mux0 == mux0) && (entry->mux1 == mux1)) {
            return;
        }
        slot = (slot + 1U) & (PSP_GFX_DL_MATERIAL_CLASS_SEEN_ENTRIES - 1U);
    }
    stats->seenOverflow++;
}

static void psp_gfx_dl_combine_cache_note(u32 mux0, u32 mux1) {
    PspGfxDlCombineCacheStats* stats = &sPspGfxDlCombineCacheStats;
    int immediate = stats->lastValid && (stats->lastMux0 == mux0) && (stats->lastMux1 == mux1);
    int hit;

    stats->commands++;
    if (immediate) {
        stats->immediateHits++;
    } else {
        hit = psp_gfx_dl_combine_direct_note(sPspGfxDlCombineDirect32, 32, mux0, mux1);
        stats->direct32Hits += hit;
        stats->direct32Misses += !hit;
        hit = psp_gfx_dl_combine_assoc_note(sPspGfxDlCombineAssoc32, 8, mux0, mux1);
        stats->assoc32Hits += hit;
        stats->assoc32Misses += !hit;
    }
    psp_gfx_dl_combine_seen_note(mux0, mux1);
    stats->lastMux0 = mux0;
    stats->lastMux1 = mux1;
    stats->lastValid = 1;
}
#endif

static u8 psp_gfx_dl_opcode(const Gfx* gfx) {
    return (u8) (gfx->words.w0 >> 24);
}

static int psp_gfx_dl_is_native_ptr(uintptr_t ptr) {
    return PSP_IS_NATIVE_PTR(ptr);
}

static const void* psp_gfx_dl_resolve_ptr(const PspGfxDlContext* ctx, u32 raw) {
    uintptr_t ptr = (uintptr_t) raw;
    u32 segment;
    u32 base;

    if (ptr == 0) {
        return NULL;
    }
    if (psp_gfx_dl_is_native_ptr(ptr)) {
        return (const void*) ptr;
    }

    segment = (raw >> 24) & 0xF;
    base = ctx->segments[segment];
    if (base == 0) {
        return NULL;
    }
    return (const void*) (uintptr_t) (base + (raw & 0xFFFFFFU));
}

static int psp_gfx_dl_is_display_color_image(const void* image) {
    u32 i;

    if (image == NULL) {
        return 1;
    }
    if ((gFrameBuffer != NULL) && ((image == gFrameBuffer) || (image == gFrameBuffer->data))) {
        return 1;
    }
    for (i = 0; i < 3U; i++) {
        if ((image == &gFrameBuffers[i]) || (image == gFrameBuffers[i].data)) {
            return 1;
        }
    }
    return 0;
}

static int psp_gfx_dl_is_end(u8 opcode) {
    return opcode == PSP_GFX_OP_F3D_ENDDL;
}

#if PSP_LOG_ENABLED || PSP_RENDERER_DIAGNOSTICS
static int psp_gfx_dl_has_bounded_end(const Gfx* dl) {
    u32 i;

    for (i = 0; i < PSP_GFX_DL_MAX_NESTED_COMMANDS; i++) {
        if (psp_gfx_dl_is_end(psp_gfx_dl_opcode(&dl[i]))) {
            return 1;
        }
    }
    return 0;
}
#endif

#if PSP_RENDERER_DIAGNOSTICS
static int sMapExplosionDlProbeDone;
static int sMapVenomDlProbeDone;
static int sMapCursorDlProbeDone;

static int psp_gfx_dl_same_address(const void* a, const void* b) {
    return (((uintptr_t) a) & 0x3FFFFFFFu) == (((uintptr_t) b) & 0x3FFFFFFFu);
}

static void psp_gfx_dl_probe_map_asset_dl(const char* label, const Gfx* dl, u32 rawTarget, int noPush,
                                          int boundedEnd, u32 depth, const void* expectedVtx) {
    char line[224];
    u32 i;

    snprintf(line, sizeof(line),
             "[map-dl-probe] label=%s raw=%08lx resolved=%p noPush=%d boundedEnd=%d depth=%lu expectedVtx=%p",
             label, (unsigned long) rawTarget, (const void*) dl, noPush, boundedEnd, (unsigned long) depth,
             expectedVtx);
    PspPlatform_LogLine(line);
    for (i = 0; i < 8; i++) {
        snprintf(line, sizeof(line), "[map-dl-raw] label=%s i=%lu addr=%p w0=%08lx w1=%08lx",
                 label, (unsigned long) i, (const void*) &dl[i], (unsigned long) dl[i].words.w0,
                 (unsigned long) dl[i].words.w1);
        PspPlatform_LogLine(line);
    }
}
#endif

static int psp_gfx_dl_is_noop_state(u8 opcode) {
    if (opcode >= G_TEXRECT) {
        return 1;
    }

    switch (opcode) {
        case PSP_GFX_OP_F3D_SPNOOP:
        case PSP_GFX_OP_F3D_MOVEMEM:
        case PSP_GFX_OP_F3D_CULLDL:
        case PSP_GFX_OP_F3D_POPMTX:
        case PSP_GFX_OP_F3D_MOVEWORD:
        case PSP_GFX_OP_F3D_TEXTURE:
        case PSP_GFX_OP_F3D_SETOTHERMODE_H:
        case PSP_GFX_OP_F3D_SETOTHERMODE_L:
        case PSP_GFX_OP_F3D_SETGEOMETRYMODE:
        case PSP_GFX_OP_F3D_CLEARGEOMETRYMODE:
        case PSP_GFX_OP_F3D_RDPHALF_1:
        case PSP_GFX_OP_F3D_RDPHALF_2:
        case PSP_GFX_OP_F3D_MODIFYVTX:
            return 1;
        default:
            return 0;
    }
}

static u8 psp_gfx_dl_decode_tri_index(u32 packed) {
    return (u8) (packed / 2);
}

static u8 psp_gfx_dl_clip_code(float x, float y, float z, float w) {
    u8 code = 0;

    if (x < -w) {
        code |= 1U << 0;
    }
    if (x > w) {
        code |= 1U << 1;
    }
    if (y < -w) {
        code |= 1U << 2;
    }
    if (y > w) {
        code |= 1U << 3;
    }
    if (z < -w) {
        code |= 1U << 4;
    }
    if (z > w) {
        code |= 1U << 5;
    }
    return code;
}

static void psp_gfx_dl_count_unsupported(PspGfxDlContext* ctx, u32 opcode) {
    if (ctx->stats.unsupportedCount == 0) {
        ctx->stats.firstUnsupportedOpcode = opcode;
    }
    ctx->stats.unsupportedCount++;
}

static void psp_gfx_dl_identity(float mtx[4][4]) {
    u32 row;
    u32 col;

    for (row = 0; row < 4; row++) {
        for (col = 0; col < 4; col++) {
            mtx[row][col] = (row == col) ? 1.0f : 0.0f;
        }
    }
}

static void psp_gfx_dl_mtx_l2f(float out[4][4], const Mtx* src) {
    u32 row;
    u32 col;

    for (row = 0; row < 4; row++) {
        for (col = 0; col < 4; col++) {
            s32 fixed = ((s32) ((u32) src->u.i[row][col] << 16)) | src->u.f[row][col];
            out[row][col] = fixed / 65536.0f;
        }
    }
}

static void psp_gfx_dl_mtx_copy(float out[4][4], const float in[4][4]) {
    u32 row;
    u32 col;

    for (row = 0; row < 4; row++) {
        for (col = 0; col < 4; col++) {
            out[row][col] = in[row][col];
        }
    }
}

static void psp_gfx_dl_mtx_mul(
    float out[4][4],
    const float a[4][4],
    const float b[4][4]
) {
    n64psp_mat4f alignedA;
    n64psp_mat4f alignedB;
    n64psp_mat4f alignedResult;

    psp_gfx_dl_mtx_copy(alignedA.m, a);
    psp_gfx_dl_mtx_copy(alignedB.m, b);

    /*
     * SF64's old psp_gfx_dl_mtx_mul(a, b) composes b after a.
     *
     * n64psp_mat4f_mul(x, p, q) composes p after q.
     *
     * Reverse the wrapper arguments to preserve SF64 behaviour:
     *
     *     old(a, b) == n64psp(b, a)
     */
    n64psp_mat4f_mul(
        &alignedResult,
        &alignedB,
        &alignedA
    );

    psp_gfx_dl_mtx_copy(out, alignedResult.m);
}

static void psp_gfx_dl_bump_serial(u32* serial) {
    (*serial)++;
    if (*serial == 0) {
        *serial = 1;
    }
}

static void psp_gfx_dl_prepare_batch_matrices(PspGfxDlContext* ctx) {
    int modelviewChanged =
        !ctx->alignedMatricesValid ||
        (ctx->cachedModelviewSerial != ctx->modelviewSerial);
    int projectionChanged =
        !ctx->alignedMatricesValid ||
        (ctx->cachedProjectionSerial != ctx->projectionSerial);

    if (modelviewChanged) {
        if (ctx->hasModelview) {
            psp_gfx_dl_mtx_copy(
                ctx->alignedMatrices.modelview.m,
                ctx->modelview
            );
        } else {
            psp_gfx_dl_identity(ctx->alignedMatrices.modelview.m);
        }

        ctx->cachedModelviewSerial = ctx->modelviewSerial;
    }

    if (!projectionChanged) {
        return;
    }

    if (ctx->hasProjection) {
        psp_gfx_dl_mtx_copy(ctx->alignedMatrices.projection.m, ctx->projection);
    } else {
        psp_gfx_dl_identity(ctx->alignedMatrices.projection.m);
    }

    ctx->cachedProjectionSerial = ctx->projectionSerial;
    ctx->alignedMatricesValid = 1;
}

static int psp_gfx_dl_water_group_outside(PspGfxDlContext* ctx, const PspWaterRebatchBounds* bounds) {
    const n64psp_mat4f* matrix;
    float minCoord[3];
    float maxCoord[3];
    u32 plane;
    u32 axis;

    if (!ctx->hasProjection || bounds == NULL) {
        return 0;
    }
    if (!ctx->waterYBoundsValid || ctx->waterYMeshAddress != bounds->meshAddress) {
        const Vtx* mesh = (const Vtx*) psp_gfx_dl_resolve_ptr(ctx, bounds->meshAddress);
        const PspWaterRebatchXz* xzSnapshot =
            (const PspWaterRebatchXz*) psp_gfx_dl_resolve_ptr(ctx, bounds->xzSnapshotAddress);
        u32 i;

        if (mesh == NULL || xzSnapshot == NULL) {
            return 0;
        }
        ctx->waterMinY = 32767;
        ctx->waterMaxY = -32768;
        ctx->waterXzStable = 1;
        for (i = 0; i < 289; i++) {
            s16 y = mesh[i].v.ob[1];

            if (y < ctx->waterMinY) ctx->waterMinY = y;
            if (y > ctx->waterMaxY) ctx->waterMaxY = y;
            if (mesh[i].v.ob[0] != xzSnapshot[i].x || mesh[i].v.ob[2] != xzSnapshot[i].z) {
                ctx->waterXzStable = 0;
            }
        }
        ctx->waterYMeshAddress = bounds->meshAddress;
        ctx->waterYBoundsValid = 1;
    }
    if (!ctx->waterXzStable) {
        return 0;
    }
    psp_gfx_dl_prepare_batch_matrices(ctx);
    if (!ctx->waterClipMatrixValid || ctx->waterClipModelviewSerial != ctx->modelviewSerial ||
        ctx->waterClipProjectionSerial != ctx->projectionSerial) {
        n64psp_mat4f_mul(&ctx->waterClipMatrix, &ctx->alignedMatrices.projection,
                         &ctx->alignedMatrices.modelview);
        ctx->waterClipModelviewSerial = ctx->modelviewSerial;
        ctx->waterClipProjectionSerial = ctx->projectionSerial;
        ctx->waterClipMatrixValid = 1;
    }
    matrix = &ctx->waterClipMatrix;
    minCoord[0] = (float) bounds->minX - 1.0f;
    maxCoord[0] = (float) bounds->maxX + 1.0f;
    minCoord[1] = (float) ctx->waterMinY - 1.0f;
    maxCoord[1] = (float) ctx->waterMaxY + 1.0f;
    minCoord[2] = (float) bounds->minZ - 1.0f;
    maxCoord[2] = (float) bounds->maxZ + 1.0f;
    PspHwCounterProfile_CountWaterGroupEvaluated();
    for (plane = 0; plane < 6; plane++) {
        u32 component = plane / 2;
        float sign = (plane & 1U) ? -1.0f : 1.0f;
        float maximum = matrix->m[3][3] + sign * matrix->m[3][component];

        for (axis = 0; axis < 3; axis++) {
            float coefficient = matrix->m[axis][3] + sign * matrix->m[axis][component];

            maximum += coefficient * (coefficient >= 0.0f ? maxCoord[axis] : minCoord[axis]);
        }
        if (maximum < -0.0001f) {
            return 1;
        }
    }
    return 0;
}

static u32 psp_gfx_dl_prepare_vertex_projection(PspGfxDlContext* ctx, u32 count) {
    u32 freeSnapshot = PSP_GFX_DL_NO_PROJECTION_SNAPSHOT;
    u32 i;

    if (!ctx->hasProjection) {
        return PSP_GFX_DL_NO_PROJECTION_SNAPSHOT;
    }

    if ((ctx->currentProjectionSnapshot < PSP_GFX_DL_PROJECTION_SNAPSHOTS) &&
        (ctx->projectionSnapshots[ctx->currentProjectionSnapshot].serial == ctx->projectionSerial)) {
        ctx->projectionSnapshots[ctx->currentProjectionSnapshot].refCount += count;
        return ctx->currentProjectionSnapshot;
    }

    for (i = 0; i < PSP_GFX_DL_PROJECTION_SNAPSHOTS; i++) {
        PspGfxDlProjectionSnapshot* snapshot = &ctx->projectionSnapshots[i];

        if ((snapshot->refCount == 0) &&
            (freeSnapshot == PSP_GFX_DL_NO_PROJECTION_SNAPSHOT)) {
            freeSnapshot = i;
        }
    }

    psp_gfx_dl_mtx_copy(ctx->projectionSnapshots[freeSnapshot].matrix, ctx->projection);
    psp_gfx_dl_get_fog_projection(ctx->fogProjection,
                                  &ctx->projectionSnapshots[freeSnapshot].fogProjection);
    ctx->projectionSnapshots[freeSnapshot].serial = ctx->projectionSerial;
    ctx->projectionSnapshots[freeSnapshot].refCount = count;
    ctx->currentProjectionSnapshot = freeSnapshot;
    return freeSnapshot;
}

static const PspGfxDlFogProjection* psp_gfx_dl_vertex_fog_projection(
    const PspGfxDlContext* ctx, const PspGfxDlVertex* vertex) {
    if (vertex->projectionSnapshot < PSP_GFX_DL_PROJECTION_SNAPSHOTS) {
        return &ctx->projectionSnapshots[vertex->projectionSnapshot].fogProjection;
    }
    return NULL;
}

static void psp_gfx_dl_set_vertex_projection(PspGfxDlContext* ctx, PspGfxDlVertex* vertex,
                                             u32 projectionSnapshot) {
    if ((vertex->projectionSerial != 0) &&
        (vertex->projectionSnapshot < PSP_GFX_DL_PROJECTION_SNAPSHOTS)) {
        PspGfxDlProjectionSnapshot* oldSnapshot =
            &ctx->projectionSnapshots[vertex->projectionSnapshot];

        if (oldSnapshot->refCount != 0) {
            oldSnapshot->refCount--;
        }
    }

    if (projectionSnapshot < PSP_GFX_DL_PROJECTION_SNAPSHOTS) {
        vertex->projection = ctx->projectionSnapshots[projectionSnapshot].matrix;
        vertex->projectionSerial = ctx->projectionSerial;
        vertex->projectionSnapshot = projectionSnapshot;
    } else {
        vertex->projection = NULL;
        vertex->projectionSerial = 0;
        vertex->projectionSnapshot = PSP_GFX_DL_NO_PROJECTION_SNAPSHOT;
    }
}

static int __attribute__((used)) psp_gfx_dl_store_transformed_vertex(
    PspGfxDlContext* ctx,
    PspGfxDlVertex* out,
    const PspGfxDlVec4* view,
    const PspGfxDlVec4* clip
) {
    out->viewX = view->x;
    out->viewY = view->y;
    out->viewZ = view->z;
    out->viewW = view->w;

    if (!ctx->hasProjection) {
        out->x = view->x / 320.0f;
        out->y = -view->y / 240.0f;
        out->z = view->z / 4096.0f;

        out->clipX = out->x;
        out->clipY = out->y;
        out->clipZ = out->z;
        out->clipW = 1.0f;

        out->clipCode =
            psp_gfx_dl_clip_code(
                out->x,
                out->y,
                out->z,
                out->clipW
            );

        return 1;
    }

    if ((clip->w > -0.001f) && (clip->w < 0.001f)) {
#if PSP_GFX_DL_HOT_STATS
        ctx->stats.nearZeroWCount++;
#endif
        return 0;
    }

    out->x = clip->x / clip->w;
    out->y = clip->y / clip->w;
    out->z = clip->z / clip->w;

    out->clipX = clip->x;
    out->clipY = clip->y;
    out->clipZ = clip->z;
    out->clipW = clip->w;

    out->clipCode =
        psp_gfx_dl_clip_code(
            clip->x,
            clip->y,
            clip->z,
            clip->w
        );

    if (PSP_GFX_DL_HOT_STATS && (clip->w < 0.0f)) {
        ctx->stats.behindEyeVertexCount++;
    }

    return 1;
}

#if PSP_ORIGINAL_FOG
static void psp_gfx_dl_fog_clip_depth(const PspGfxDlFogProjection* projection,
                                      float viewZ, float viewW, float* clipZ, float* clipW) {
    *clipZ = (viewZ * projection->p22) + (viewW * projection->p32);
    *clipW = (viewZ * projection->p23) + (viewW * projection->p33);
}

static u8 psp_gfx_dl_calculate_fog_alpha(const PspGfxDlContext* ctx, const PspGfxDlVertex* vertex) {
    n64psp_fog_coefficients coefficients;
    const PspGfxDlFogProjection* projection = psp_gfx_dl_vertex_fog_projection(ctx, vertex);
    float clipZ;
    float clipW;

    if (!vertex->state.fields.valid || ((ctx->geometryMode & G_FOG) == 0) ||
        (projection == NULL)) {
        return 0;
    }

    coefficients.multiplier = ctx->fogMul;
    coefficients.offset = ctx->fogOffset;
    psp_gfx_dl_fog_clip_depth(projection, vertex->viewZ, vertex->viewW, &clipZ, &clipW);
    return n64psp_fog_alpha(&coefficients, clipZ, clipW);
}
#endif

// the only G_MTX flag bits this GBI defines
#define PSP_GFX_DL_MTX_FLAG_MASK ((u32) (G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_PUSH))

static void psp_gfx_dl_push_modelview(PspGfxDlContext* ctx) {
    if (ctx->modelviewStackDepth >= PSP_GFX_DL_MTX_STACK_DEPTH) {
        ctx->stats.mtxStackRejected++;
        return;
    }

    psp_gfx_dl_mtx_copy(ctx->modelviewStack[ctx->modelviewStackDepth], ctx->modelview);
    ctx->modelviewStackDepth++;
    ctx->stats.mtxPushCount++;
    if (ctx->modelviewStackDepth > ctx->stats.mtxMaxStackDepth) {
        ctx->stats.mtxMaxStackDepth = ctx->modelviewStackDepth;
    }
}

static void psp_gfx_dl_note_matrix_changed(PspGfxDlContext* ctx, int projection) {
    if (projection) {
        psp_gfx_dl_bump_serial(&ctx->projectionSerial);
        ctx->currentProjectionSnapshot = PSP_GFX_DL_NO_PROJECTION_SNAPSHOT;
        psp_gfx_dl_mark_effective_fog_dirty(ctx);
    } else {
        psp_gfx_dl_bump_serial(&ctx->modelviewSerial);
    }
}

static void psp_gfx_dl_handle_mtx_generic(PspGfxDlContext* ctx, const void* src, u32 flags, int floating) {
    float loaded[4][4];
    float (*target)[4];
    int* hasTarget;

    if ((flags & G_MTX_PROJECTION) != 0) {
        target = ctx->projection;
        hasTarget = &ctx->hasProjection;
    } else {
        target = ctx->modelview;
        hasTarget = &ctx->hasModelview;
        if ((flags & G_MTX_PUSH) != 0) {
            psp_gfx_dl_push_modelview(ctx);
        }
    }
    PspProfiler_CountMatrixCommand((flags & G_MTX_PROJECTION) != 0,
                                   ((flags & G_MTX_LOAD) == 0) && *hasTarget);

    if (floating) {
        psp_gfx_dl_mtx_copy(loaded, (const float (*)[4]) src);
    } else {
        psp_gfx_dl_mtx_l2f(loaded, (const Mtx*) src);
    }
    if ((flags & G_MTX_PROJECTION) != 0) {
        if (((flags & G_MTX_LOAD) != 0) || !*hasTarget) {
            psp_gfx_dl_mtx_copy(ctx->fogProjection, loaded);
        } else {
            psp_gfx_dl_mtx_mul(ctx->fogProjection, loaded, ctx->fogProjection);
        }
        psp_gfx_dl_mtx_copy(target, ctx->fogProjection);
    } else
    if (((flags & G_MTX_LOAD) != 0) || !*hasTarget) {
        psp_gfx_dl_mtx_copy(target, loaded);
    } else {
        psp_gfx_dl_mtx_mul(target, loaded, target);
    }
    *hasTarget = 1;
    psp_gfx_dl_note_matrix_changed(ctx, (flags & G_MTX_PROJECTION) != 0);
}

static void psp_gfx_dl_handle_mtx(PspGfxDlContext* ctx, const Gfx* gfx, int floating) {
    const void* src = psp_gfx_dl_resolve_ptr(ctx, gfx->words.w1);
    u32 flags = (gfx->words.w0 >> 16) & 0xFF;
    Matrix interpolated __attribute__((aligned(16)));
    float decoded[4][4];
    const float (*loaded)[4];
    float (*target)[4];
    int* hasTarget;
    int projection;
    int load;

    ctx->stats.mtxCount++;
    if (floating) {
        ctx->stats.mtxFloatCount++;
    }
    ctx->matrixFlagsSeen |= flags;
    if ((src == NULL) || (floating && ((((uintptr_t) src) & 0xF) != 0))) {
        ctx->stats.matrixPointerRejected++;
        return;
    }

    if ((flags & ~PSP_GFX_DL_MTX_FLAG_MASK) != 0) {
        ctx->stats.mtxUnexpectedFlags++;
        psp_gfx_dl_handle_mtx_generic(ctx, src, flags, floating);
        return;
    }

    projection = (flags & G_MTX_PROJECTION) != 0;
    load = (flags & G_MTX_LOAD) != 0;
    if (projection) {
        target = ctx->projection;
        hasTarget = &ctx->hasProjection;
    } else {
        target = ctx->modelview;
        hasTarget = &ctx->hasModelview;
        if ((flags & G_MTX_PUSH) != 0) {
            psp_gfx_dl_push_modelview(ctx);
        }
    }
    PspProfiler_CountMatrixCommand(projection, !load && *hasTarget);

    if (floating && PspFrameInterpolation_ResolveMatrix((const Mtx*) src, flags, &interpolated)) {
        loaded = interpolated.m;
    } else if (floating) {
        loaded = (const float (*)[4]) src;
    } else {
        psp_gfx_dl_mtx_l2f(decoded, (const Mtx*) src);
        loaded = decoded;
    }
    if (projection) {
        if (load || !*hasTarget) {
            psp_gfx_dl_mtx_copy(ctx->fogProjection, loaded);
        } else {
            psp_gfx_dl_mtx_mul(ctx->fogProjection, loaded, ctx->fogProjection);
        }
        psp_gfx_dl_mtx_copy(target, ctx->fogProjection);
    } else
    if (load || !*hasTarget) {
        psp_gfx_dl_mtx_copy(target, loaded);
    } else {
        psp_gfx_dl_mtx_mul(target, loaded, target);
    }
    *hasTarget = 1;
    psp_gfx_dl_note_matrix_changed(ctx, projection);
}

static void psp_gfx_dl_handle_pop_mtx(PspGfxDlContext* ctx) {
    if (ctx->modelviewStackDepth == 0) {
        ctx->stats.mtxStackRejected++;
        return;
    }

    ctx->modelviewStackDepth--;
    psp_gfx_dl_mtx_copy(ctx->modelview, ctx->modelviewStack[ctx->modelviewStackDepth]);
    ctx->hasModelview = 1;
    ctx->stats.mtxPopCount++;
    psp_gfx_dl_bump_serial(&ctx->modelviewSerial);
}

static u32 psp_gfx_dl_directional_light_raw_direction(const Light* src) {
    return ((u32) (u8) src->l.dir[0] << 16) |
           ((u32) (u8) src->l.dir[1] << 8) |
           (u32) (u8) src->l.dir[2];
}

static void psp_gfx_dl_load_directional_light(PspGfxDlLight* dst, const Light* src) {
    float x;
    float y;
    float z;
    float lengthSquared;

    dst->r = src->l.col[0];
    dst->g = src->l.col[1];
    dst->b = src->l.col[2];

    x = (float) (s8) src->l.dir[0];
    y = (float) (s8) src->l.dir[1];
    z = (float) (s8) src->l.dir[2];

    lengthSquared = (x * x) + (y * y) + (z * z);

    if (lengthSquared > 0.000001f) {
        float inverseLength = 1.0f / sqrtf(lengthSquared);

        x *= inverseLength;
        y *= inverseLength;
        z *= inverseLength;
    } else {
        x = 0.0f;
        y = 0.0f;
        z = 0.0f;
    }

    dst->x = x;
    dst->y = y;
    dst->z = z;
}

static void psp_gfx_dl_stage_ambient_light(const PspGfxDlContext* ctx) {
#if PSP_GFX_BACKEND_GU
    if ((float) ctx->ambientR != sPspGfxDlLightingAmbient.x ||
        (float) ctx->ambientG != sPspGfxDlLightingAmbient.y ||
        (float) ctx->ambientB != sPspGfxDlLightingAmbient.z) sPspGfxDlRetainedLightingValid = 0;
#endif
    sPspGfxDlLightingAmbient.x = (float) ctx->ambientR;
    sPspGfxDlLightingAmbient.y = (float) ctx->ambientG;
    sPspGfxDlLightingAmbient.z = (float) ctx->ambientB;
    sPspGfxDlLightingAmbient.w = 0.0f;
}

static void psp_gfx_dl_stage_directional_light(const PspGfxDlContext* ctx, u32 index) {
    sPspGfxDlLightingLights[index].direction.x = ctx->lights[index].x;
    sPspGfxDlLightingLights[index].direction.y = ctx->lights[index].y;
    sPspGfxDlLightingLights[index].direction.z = ctx->lights[index].z;
    sPspGfxDlLightingLights[index].direction.w = 0.0f;
    sPspGfxDlLightingLights[index].color.x = (float) ctx->lights[index].r;
    sPspGfxDlLightingLights[index].color.y = (float) ctx->lights[index].g;
    sPspGfxDlLightingLights[index].color.z = (float) ctx->lights[index].b;
    sPspGfxDlLightingLights[index].color.w = 0.0f;
}

static int psp_gfx_dl_lights_match(const PspGfxDlLight* a, const PspGfxDlLight* b) {
    return (a->r == b->r) &&
           (a->g == b->g) &&
           (a->b == b->b) &&
           (a->x == b->x) &&
           (a->y == b->y) &&
           (a->z == b->z);
}

static void psp_gfx_dl_stage_grouped_light(
    n64psp_directional_lightf* dst,
    const PspGfxDlLight* src,
    float scale
) {
    dst->direction.x = src->x;
    dst->direction.y = src->y;
    dst->direction.z = src->z;
    dst->direction.w = 0.0f;
    dst->color.x = (float) src->r * scale;
    dst->color.y = (float) src->g * scale;
    dst->color.z = (float) src->b * scale;
    dst->color.w = 0.0f;
}

static void psp_gfx_dl_prepare_effective_lights(PspGfxDlContext* ctx) {
    if (!ctx->lightingStateDirty) {
        return;
    }

#if PSP_GFX_BACKEND_GU
    sPspGfxDlRetainedLightingValid = 0;
#endif
    ctx->groupedLightCount = 0;
    if ((ctx->lightCount == 7) &&
        psp_gfx_dl_lights_match(&ctx->lights[0], &ctx->lights[1]) &&
        psp_gfx_dl_lights_match(&ctx->lights[0], &ctx->lights[2]) &&
        psp_gfx_dl_lights_match(&ctx->lights[0], &ctx->lights[3]) &&
        psp_gfx_dl_lights_match(&ctx->lights[4], &ctx->lights[5]) &&
        psp_gfx_dl_lights_match(&ctx->lights[4], &ctx->lights[6])) {
        psp_gfx_dl_stage_grouped_light(
            &sPspGfxDlGroupedLightingLights[0],
            &ctx->lights[0],
            4.0f
        );
        ctx->groupedLightCount = 1;
        if ((ctx->lights[4].r | ctx->lights[4].g | ctx->lights[4].b) != 0) {
            psp_gfx_dl_stage_grouped_light(
                &sPspGfxDlGroupedLightingLights[1],
                &ctx->lights[4],
                3.0f
            );
            ctx->groupedLightCount = 2;
        }
    }
    ctx->lightingStateDirty = 0;
}


static void psp_gfx_dl_load_ambient_light(PspGfxDlContext* ctx, const Light* src) {
    ctx->ambientR = src->l.col[0];
    ctx->ambientG = src->l.col[1];
    ctx->ambientB = src->l.col[2];
}

#if PROFILE_COMPONENTS
static u32 psp_gfx_dl_component_bit(u32 component) {
    if (component >= PSP_PROFILE_COMPONENT_COUNT) {
        component = PSP_PROFILE_COMPONENT_UNATTRIBUTED;
    }
    return 1UL << component;
}

static u32 psp_gfx_dl_component_popcount(u32 mask) {
    u32 count = 0;

    while (mask != 0) {
        count += mask & 1U;
        mask >>= 1;
    }
    return count;
}

static void psp_gfx_dl_mark_batch_component(PspGfxDlContext* ctx) {
    ctx->batchComponentMask |= psp_gfx_dl_component_bit(PspProfiler_ComponentCurrentId());
}

static u32 psp_gfx_dl_batch_owner_component(const PspGfxDlContext* ctx) {
    u32 mask = ctx->batchComponentMask;
    u32 component;

    if (mask == 0) {
        return PSP_PROFILE_COMPONENT_UNATTRIBUTED;
    }
    if (psp_gfx_dl_component_popcount(mask) != 1) {
        return PSP_PROFILE_COMPONENT_MIXED_BATCH;
    }
    for (component = 0; component < PSP_PROFILE_COMPONENT_COUNT; component++) {
        if ((mask & psp_gfx_dl_component_bit(component)) != 0) {
            return component;
        }
    }
    return PSP_PROFILE_COMPONENT_UNATTRIBUTED;
}
#else
#define psp_gfx_dl_mark_batch_component(ctx) ((void) 0)
#endif

static void psp_gfx_dl_pool_drain(PspGfxDlContext* ctx, PspProfileFlushReason reason);

#if PSP_GFX_BACKEND_GU
static void psp_gfx_dl_update_clipped_quadrant(PspGfxDlContext* ctx) {
    int x = ctx->viewportTransX;
    int y = ctx->viewportTransY;

    // a settled quadrant stays within the ge guard band at eight times its clip extent
    ctx->clippedQuadrant = ctx->viewportScaleX == SCREEN_WIDTH && ctx->viewportScaleY == SCREEN_HEIGHT &&
        (x == SCREEN_WIDTH || x == 3 * SCREEN_WIDTH) && (y == SCREEN_HEIGHT || y == 3 * SCREEN_HEIGHT) &&
        ctx->scissorLeft >= x - SCREEN_WIDTH && ctx->scissorRight <= x + SCREEN_WIDTH &&
        ctx->scissorTop >= y - SCREEN_HEIGHT && ctx->scissorBottom <= y + SCREEN_HEIGHT &&
        ctx->scissorLeft < ctx->scissorRight && ctx->scissorTop < ctx->scissorBottom;
#if PROFILE_CENSUS
    ctx->censusSawClippedQuadrant |= ctx->clippedQuadrant;
#endif
}
#endif

static void psp_gfx_dl_handle_movemem(PspGfxDlContext* ctx, const Gfx* gfx) {
    u32 index = (gfx->words.w0 >> 16) & 0xFF;
    const Vp* viewport;
    const Light* light;
    u32 lightSlot;

    if (index == G_MV_VIEWPORT) {
        viewport = (const Vp*) psp_gfx_dl_resolve_ptr(ctx, gfx->words.w1);
        if (viewport == NULL) {
            psp_gfx_dl_count_unsupported(ctx, PSP_GFX_OP_F3D_MOVEMEM);
            return;
        }
        psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_TRANSFORM_CHANGE);
        ctx->stats.viewportCount++;
        ctx->viewportScaleX = viewport->vp.vscale[0];
        ctx->viewportScaleY = viewport->vp.vscale[1];
        ctx->viewportTransX = viewport->vp.vtrans[0];
        ctx->viewportTransY = viewport->vp.vtrans[1];
#if PSP_GFX_BACKEND_GU
        psp_gfx_dl_update_clipped_quadrant(ctx);
        RUNS_MIXED();
#endif
        return;
    }

    if ((index < G_MV_L0) || (index > G_MV_L7) || (((index - G_MV_L0) & 1U) != 0)) {
        return;
    }

    light = (const Light*) psp_gfx_dl_resolve_ptr(ctx, gfx->words.w1);
    if (light == NULL) {
        return;
    }

    lightSlot = (index - G_MV_L0) >> 1;

    if (lightSlot < ctx->lightCount) {
        PspGfxDlLight* dst = &ctx->lights[lightSlot];
        u32 rawDirection = psp_gfx_dl_directional_light_raw_direction(light);

        if ((dst->r != light->l.col[0]) ||
            (dst->g != light->l.col[1]) ||
            (dst->b != light->l.col[2]) ||
            (ctx->lightRawDirections[lightSlot] != rawDirection)) {
            psp_gfx_dl_load_directional_light(dst, light);
            ctx->lightRawDirections[lightSlot] = rawDirection;
            ctx->lightingStateDirty = 1;
            psp_gfx_dl_stage_directional_light(ctx, lightSlot);
        }
    } else if (lightSlot == ctx->lightCount) {
        psp_gfx_dl_load_ambient_light(ctx, light);
        psp_gfx_dl_stage_ambient_light(ctx);
    }
}

// Weld nearby seams only in flat background batches without depth
static void psp_gfx_dl_weld_flat_batch_seams(PspGfxDlContext* ctx) {
    if (!ctx->batchPretransformed && !(ctx->batchDepthTest | ctx->batchDepthWrite)) {
        PspGfx_WeldFlatVertices(PSP_GFX_DL_BATCH, ctx->batchCount);
    }
}

#if PSP_ORIGINAL_FOG
static int psp_gfx_dl_original_fog_eligible(int sprites, int alphaTest, int blend,
                                            int depthTest, int depthWrite, int pretransformed) {
    return !sprites && !blend && !pretransformed &&
           (!depthTest || depthWrite) &&
           (!alphaTest || (depthTest && depthWrite));
}

static u32 psp_gfx_dl_original_fog_color(const PspGfxDlContext* ctx, u8 fogAlpha) {
    if ((ctx->fogR == 0) && (ctx->fogG == 0) && (ctx->fogB == 0)) {
        fogAlpha = psp_gfx_dl_present_fog_alpha(fogAlpha);
    }
    return psp_gfx_dl_pack_rgba_u8(ctx->fogR, ctx->fogG, ctx->fogB, fogAlpha, 0);
}

static void psp_gfx_dl_original_fog_vertex(const PspGfxDlContext* ctx,
                                           const PspGfxVertex* src,
                                           u8 fogAlpha,
                                           PspGfxFogVertex* dst) {
    dst->color = psp_gfx_dl_original_fog_color(ctx, fogAlpha);
    dst->x = src->x;
    dst->y = src->y;
    dst->z = src->z;
}

static u32 psp_gfx_dl_build_original_fog_batch(PspGfxDlContext* ctx) {
    u32 i;

    if (!ctx->batchOriginalFog ||
        !psp_gfx_dl_original_fog_eligible(ctx->batchSprites, ctx->batchAlphaTest,
                                          ctx->batchBlend, ctx->batchDepthTest,
                                          ctx->batchDepthWrite, ctx->batchPretransformed)) {
        return 0;
    }
    for (i = 0; i < ctx->batchCount; i++) {
        psp_gfx_dl_original_fog_vertex(ctx, &PSP_GFX_DL_BATCH[i],
                                       PSP_GFX_DL_BATCH_FOG_ALPHA[i],
                                       &sPspGfxDlFogBatch[i]);
    }
    return ctx->batchCount;
}
#endif

static int psp_gfx_dl_batch_covers_screen(const PspGfxVertex* vertices, u32 count) {
    float minX = 2.0f;
    float maxX = -2.0f;
    float minY = 2.0f;
    float maxY = -2.0f;
    u32 i;

    for (i = 0; i < count; i++) {
        if (vertices[i].x < minX)
            minX = vertices[i].x;
        if (vertices[i].x > maxX)
            maxX = vertices[i].x;
        if (vertices[i].y < minY)
            minY = vertices[i].y;
        if (vertices[i].y > maxY)
            maxY = vertices[i].y;
    }
    return minX <= -0.99f && maxX >= 0.99f && minY <= -0.99f && maxY >= 0.99f;
}

static int psp_gfx_dl_has_subviewport(const PspGfxDlContext* ctx) {
    return ctx->viewportScaleX != SCREEN_WIDTH * 2 || ctx->viewportScaleY != SCREEN_HEIGHT * 2 ||
           ctx->viewportTransX != SCREEN_WIDTH * 2 || ctx->viewportTransY != SCREEN_HEIGHT * 2;
}

// one entry for screen space draws and one for projected draws
typedef struct {
    float projection[4][4] __attribute__((aligned(16)));
    float source[4][4];
    float fitScale, fitAnchor;
    s16 scaleX, scaleY, transX, transY;
    u32 serial;
} PspGfxDlViewportProjection;

static PspGfxDlViewportProjection sPspGfxDlViewportProjections[2];
static u32 sPspGfxDlViewportSerial;

static int psp_gfx_dl_same_matrix(const float (*a)[4], const float (*b)[4]) {
    const u32* x = (const u32*) a;
    const u32* y = (const u32*) b;
    u32 difference = 0;
    int i;

    for (i = 0; i < 16; i++) difference |= x[i] ^ y[i];
    return difference == 0;
}

// keep the matrix and serial while nothing changed so the backend can skip the upload
static void psp_gfx_dl_apply_rsp_viewport(PspGfxDlContext* ctx, PspGfxDrawState* state) {
    static const float identity[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
    const float (*source)[4] = (const float (*)[4]) state->projectionMatrix;
    PspGfxDlViewportProjection* cached = &sPspGfxDlViewportProjections[1];

    if (!psp_gfx_dl_has_subviewport(ctx) && ctx->hudCanvasScaleX == 1.0f) return;
    if (state->pretransformed || source == NULL) {
        source = identity;
        cached = &sPspGfxDlViewportProjections[0];
    }
    if (cached->serial == 0 || cached->scaleX != ctx->viewportScaleX || cached->scaleY != ctx->viewportScaleY ||
        cached->transX != ctx->viewportTransX || cached->transY != ctx->viewportTransY ||
        cached->fitScale != ctx->hudCanvasScaleX || cached->fitAnchor != ctx->hudCanvasAnchorX ||
        !psp_gfx_dl_same_matrix(cached->source, source)) {
        __builtin_memcpy(cached->source, source, sizeof(cached->source));
        cached->scaleX = ctx->viewportScaleX;
        cached->scaleY = ctx->viewportScaleY;
        cached->transX = ctx->viewportTransX;
        cached->transY = ctx->viewportTransY;
        cached->fitScale = ctx->hudCanvasScaleX;
        cached->fitAnchor = ctx->hudCanvasAnchorX;
        n64psp_viewport_project(cached->projection, source,
            ctx->viewportScaleX, ctx->viewportScaleY, ctx->viewportTransX, ctx->viewportTransY,
            SCREEN_WIDTH, SCREEN_HEIGHT);
        if (ctx->hudCanvasScaleX != 1.0f) {
            n64psp_viewport_fit_projection_x(cached->projection, ctx->hudCanvasAnchorX,
                                            SCREEN_WIDTH, ctx->hudCanvasScaleX);
        }
        if (++sPspGfxDlViewportSerial == 0) sPspGfxDlViewportSerial++;
        cached->serial = sPspGfxDlViewportSerial;
    }
    state->projectionMatrix = &cached->projection[0][0];
    state->projectionSerial = cached->serial;
    state->pretransformed = 0;
}

static PspGfxViewportPolicy __attribute__((noinline)) psp_gfx_dl_resolve_viewport(const PspGfxDlContext* ctx,
                                                                                   const PspGfxVertex* vertices,
                                                                                   u32 count,
                                                                                   const float* projection) {
    if (psp_gfx_dl_has_subviewport(ctx)) return PSP_GFX_VIEWPORT_FULL;
    if (ctx->viewportPolicy != PSP_GFX_VIEWPORT_AUTO) {
        return ctx->viewportPolicy;
    }
    if (projection == NULL) {
        return psp_gfx_dl_batch_covers_screen(vertices, count) ? PSP_GFX_VIEWPORT_FULL : PSP_GFX_VIEWPORT_CENTERED_UI;
    }
    if (!PspGfxColor_IsFinite(projection[15])) {
        return PSP_GFX_VIEWPORT_FULL;
    }
    if (fabsf(projection[15]) > 0.5f) {
        return PSP_GFX_VIEWPORT_CENTERED_UI;
    }
    if (!PspGfxColor_IsFinite(projection[0]) || (projection[0] == 0.0f)) {
        return PSP_GFX_VIEWPORT_FULL;
    }
    if (!PspGfxColor_IsFinite(projection[5])) {
        return PSP_GFX_VIEWPORT_FULL;
    }
    return (fabsf(projection[5] / projection[0]) < 1.5f) ? PSP_GFX_VIEWPORT_CENTERED_UI
                                                          : PSP_GFX_VIEWPORT_FULL;
}

static void psp_gfx_dl_flush_reason(PspGfxDlContext* ctx, PspProfileFlushReason reason) {
    PspGfxDrawState drawState;
#if PSP_ORIGINAL_FOG
    PspGfxFogDrawState fogDrawState;
    u32 originalFogVertexCount;
#endif
#if PROFILE_COMPONENTS
    u32 ownerComponent;
    u32 ownerMask;
#endif

    if (ctx->batchCount == 0) {
#if PROFILE_COMPONENTS
        ctx->batchComponentMask = 0;
#endif
        return;
    }
#if PROFILE_COMPONENTS
    ownerMask = ctx->batchComponentMask;
    ownerComponent = psp_gfx_dl_batch_owner_component(ctx);
    PspProfiler_ComponentScopeBegin(ownerComponent);
#endif
    unsigned hudStart = HUD_START();
    HUD_COUNT(draws);
    (void) reason;
    psp_gfx_dl_weld_flat_batch_seams(ctx);
    PspHwCounterProfile_InnerScopeBegin(PSP_HW_SCOPE_SUBMIT);
    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_BATCH_FLUSH);
#if PSP_ORIGINAL_FOG
    originalFogVertexCount = psp_gfx_dl_build_original_fog_batch(ctx);
#endif
    drawState.texture = ctx->batchTexture;
    drawState.textureEnv = ctx->batchTextureEnv;
    drawState.textureEnvColor = ctx->batchTextureEnvColor;
    drawState.wrapS = ctx->batchWrapS;
    drawState.wrapT = ctx->batchWrapT;
    drawState.alphaTest = ctx->batchAlphaTest;
    drawState.blend = ctx->batchBlend;
    drawState.premultiplied = ctx->batchPremultiplied;
    drawState.depthTest = ctx->batchDepthTest;
    drawState.depthWrite = ctx->batchDepthWrite;
    drawState.fog = ctx->batchFog;
    drawState.fogColor = ctx->batchFogColor;
    drawState.fogStart = ctx->batchFogStart;
    drawState.fogEnd = ctx->batchFogEnd;
    drawState.projectionMatrix = &ctx->batchProjection[0][0];
    drawState.projectionSerial = ctx->batchProjectionSerial;
    drawState.pretransformed = ctx->batchPretransformed;
    drawState.pointFilter = ctx->batchPointFilter;
    drawState.viewport =
        psp_gfx_dl_resolve_viewport(ctx, PSP_GFX_DL_BATCH, ctx->batchCount, &ctx->batchProjection[0][0]);
    if (!ctx->batchScreenSpace) psp_gfx_dl_apply_rsp_viewport(ctx, &drawState);
    if (ctx->batchSprites) {
        PspGfxBackend_DrawSprites(PSP_GFX_DL_BATCH, ctx->batchCount, &drawState);
    } else if (ctx->batchReserved) {
        PspGfxBackend_DrawReservedTriangles(&ctx->batchReservation, ctx->batchCount, &drawState);
    } else {
        PspGfxBackend_DrawTriangles(PSP_GFX_DL_BATCH, ctx->batchCount, &drawState);
    }
#if PSP_ORIGINAL_FOG
    if (originalFogVertexCount != 0) {
        fogDrawState.projectionMatrix = drawState.projectionMatrix;
        fogDrawState.projectionSerial = drawState.projectionSerial;
        fogDrawState.pretransformed = drawState.pretransformed;
        fogDrawState.depthTest = ctx->batchDepthTest;
        fogDrawState.viewport = drawState.viewport;
        PspGfxBackend_DrawFogTriangles(sPspGfxDlFogBatch, originalFogVertexCount, &fogDrawState);
        ctx->stats.originalFogDrawCount++;
        ctx->stats.originalFogTriangleCount += originalFogVertexCount / 3;
        ctx->stats.originalFogVertexBytes += originalFogVertexCount * sizeof(PspGfxFogVertex);
        ctx->stats.originalFogVertexCopies += originalFogVertexCount;
    }
#endif
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_BATCH_FLUSH);
    PspHwCounterProfile_InnerScopeEnd(PSP_HW_SCOPE_SUBMIT);
    PspProfiler_CountBatchFlush(reason, ctx->batchCount);
    PspHwCounterProfile_CountBatchFlush((u32) reason, ctx->batchCount);
#if PROFILE_TRIVIAL_REJECTS
    if (ctx->trivialRejectDiagnosticActive) {
        PspProfiler_CountTrivialRejectFlush(reason, ctx->batchCount);
    }
#endif
#if PROFILE_COMPONENTS
    PspProfiler_CountBatchComponentOwnership(ownerComponent, ownerMask, ctx->batchCount);
    PspProfiler_ComponentScopeEnd();
#endif
    HUD_TIME(flushUs, hudStart);
    ctx->stats.drawVertexCount += ctx->batchCount;
    ctx->batchCount = 0;
#if PROFILE_COMPONENTS
    ctx->batchComponentMask = 0;
#endif
}

// One open batch per texture material. Every non material state change (depth,
// fog, transform, scissor, colour image, immediate draws, end of task) drains
// the whole pool first, so all open slots always share that state by construction
typedef struct {
    PspGfxVertex vertices[PSP_BATCH_POOL_VERTICES] __attribute__((aligned(16)));
#if PSP_ORIGINAL_FOG
    u8 fogAlpha[PSP_BATCH_POOL_VERTICES] __attribute__((aligned(16)));
#endif
    PspGfxVertexReservation reservation;
    int reserved;
    u32 count;
    PspGfxTextureHandle texture;
    PspGfxTextureEnv textureEnv;
    u32 textureEnvColor;
    PspGfxDlCombineMode combineMode;
    u32 primitiveColor;
    u32 environmentColor;
    PspGfxTextureWrap wrapS;
    PspGfxTextureWrap wrapT;
    int alphaTest;
    int blend;
    int premultiplied;
    int pointFilter;
    u8 open;
} PspGfxDlBatchSlot;

static PspGfxDlBatchSlot sPspGfxDlPool[PSP_BATCH_POOL_SLOTS];
static u8 sPspGfxDlPoolOrder[PSP_BATCH_POOL_SLOTS];
static u32 sPspGfxDlPoolOpen;
static int sPspGfxDlPoolCurrent = -1;

static u32 sPspGfxDlPoolHits;
static u32 sPspGfxDlPoolOpens;
static u32 sPspGfxDlPoolEvictions;
static u32 sPspGfxDlPoolCapacityFlushes;
static u32 sPspGfxDlPoolDrained;
static u32 sPspGfxDlPoolUnpooled;
static u32 sPspGfxDlPoolPeakOpen;

#if PROFILE_POOL_LOOKUP || !PROFILE_PHASES
static u32 sPspGfxDlPoolLastHit = PSP_BATCH_POOL_SLOTS;
#endif

#if PROFILE_POOL_LOOKUP
#define PSP_GFX_DL_POOL_HIT_POSITION_BUCKETS 6
static u32 sPspGfxDlPoolLookupCount;
static u32 sPspGfxDlPoolLookupHits;
static u32 sPspGfxDlPoolLookupMisses;
static u32 sPspGfxDlPoolLookupHitComparisons;
static u32 sPspGfxDlPoolLookupMissComparisons;
#if !PROFILE_PHASES || PSP_LOG_ENABLED
static u32 sPspGfxDlPoolLookupLastHitFast;
#endif
static u32 sPspGfxDlPoolLookupCurrentReuse;
static u32 sPspGfxDlPoolLookupLastReuse;
static u32 sPspGfxDlPoolLookupOpenHistogram[PSP_BATCH_POOL_SLOTS + 1];
static u32 sPspGfxDlPoolLookupHitPosition[PSP_GFX_DL_POOL_HIT_POSITION_BUCKETS];
#endif

static void psp_gfx_dl_pool_store(PspGfxDlContext* ctx, u32 index) {
    PspGfxDlBatchSlot* slot = &sPspGfxDlPool[index];

    slot->count = ctx->batchCount;
    slot->reservation = ctx->batchReservation;
    slot->reserved = ctx->batchReserved;
    slot->texture = ctx->batchTexture;
    slot->textureEnv = ctx->batchTextureEnv;
    slot->textureEnvColor = ctx->batchTextureEnvColor;
    slot->combineMode = ctx->batchCombineMode;
    slot->primitiveColor = ctx->batchPrimitiveColor;
    slot->environmentColor = ctx->batchEnvironmentColor;
    slot->wrapS = ctx->batchWrapS;
    slot->wrapT = ctx->batchWrapT;
    slot->alphaTest = ctx->batchAlphaTest;
    slot->blend = ctx->batchBlend;
    slot->premultiplied = ctx->batchPremultiplied;
    slot->pointFilter = ctx->batchPointFilter;
}

static void psp_gfx_dl_pool_load(PspGfxDlContext* ctx, u32 index) {
    const PspGfxDlBatchSlot* slot = &sPspGfxDlPool[index];

    ctx->batchCount = slot->count;
    ctx->batchReservation = slot->reservation;
    ctx->batchReserved = slot->reserved;
    ctx->batchTexture = slot->texture;
    ctx->batchTextureEnv = slot->textureEnv;
    ctx->batchTextureEnvColor = slot->textureEnvColor;
    ctx->batchCombineMode = slot->combineMode;
    ctx->batchPrimitiveColor = slot->primitiveColor;
    ctx->batchEnvironmentColor = slot->environmentColor;
    ctx->batchWrapS = slot->wrapS;
    ctx->batchWrapT = slot->wrapT;
    ctx->batchAlphaTest = slot->alphaTest;
    ctx->batchBlend = slot->blend;
    ctx->batchPremultiplied = slot->premultiplied;
    ctx->batchPointFilter = slot->pointFilter;
}

static void psp_gfx_dl_pool_select(PspGfxDlContext* ctx, u32 index) {
    sPspGfxDlPoolCurrent = (int) index;
    ctx->batchReservation = sPspGfxDlPool[index].reservation;
    ctx->batchReserved = sPspGfxDlPool[index].reserved;
    PSP_GFX_DL_BATCH = ctx->batchReserved ? ctx->batchReservation.vertices : sPspGfxDlPool[index].vertices;
    PSP_GFX_DL_BATCH_CAP = PSP_BATCH_POOL_VERTICES;
#if PSP_ORIGINAL_FOG
    PSP_GFX_DL_BATCH_FOG_ALPHA = sPspGfxDlPool[index].fogAlpha;
#endif
}

// geometry that may not be reordered keeps the standalone buffer
static void psp_gfx_dl_pool_use_direct(PspGfxDlContext* ctx) {
    sPspGfxDlPoolCurrent = -1;
    ctx->batchReserved = 0;
    PSP_GFX_DL_BATCH = sPspGfxDlBatch;
    PSP_GFX_DL_BATCH_CAP = PSP_GFX_DL_BATCH_VERTICES;
#if PSP_ORIGINAL_FOG
    PSP_GFX_DL_BATCH_FOG_ALPHA = sPspGfxDlBatchFogAlpha;
#endif
}

static void psp_gfx_dl_pool_park(PspGfxDlContext* ctx) {
    if (sPspGfxDlPoolCurrent < 0) {
        return;
    }
    psp_gfx_dl_pool_store(ctx, (u32) sPspGfxDlPoolCurrent);
    sPspGfxDlPoolCurrent = -1;
    ctx->batchCount = 0;
}

static void psp_gfx_dl_pool_release(u32 index) {
    u32 i;

    sPspGfxDlPool[index].open = 0;
    sPspGfxDlPool[index].count = 0;
    sPspGfxDlPool[index].reserved = 0;
    for (i = 0; i < sPspGfxDlPoolOpen; i++) {
        if (sPspGfxDlPoolOrder[i] == (u8) index) {
            for (; (i + 1) < sPspGfxDlPoolOpen; i++) {
                sPspGfxDlPoolOrder[i] = sPspGfxDlPoolOrder[i + 1];
            }
            sPspGfxDlPoolOpen--;
            return;
        }
    }
}

// emits one slot and closes it, leaving nothing selected
static void psp_gfx_dl_pool_emit(PspGfxDlContext* ctx, u32 index, PspProfileFlushReason reason) {
    psp_gfx_dl_pool_park(ctx);
    psp_gfx_dl_pool_load(ctx, index);
    psp_gfx_dl_pool_select(ctx, index);
    psp_gfx_dl_flush_reason(ctx, reason);
    psp_gfx_dl_pool_release(index);
    psp_gfx_dl_pool_use_direct(ctx);
}

// drains every open slot in the order the slots were opened
static void psp_gfx_dl_pool_drain(PspGfxDlContext* ctx, PspProfileFlushReason reason) {
    if (sPspGfxDlPoolCurrent < 0) {
        // pending standalone geometry was submitted first, so it draws first
        psp_gfx_dl_flush_reason(ctx, reason);
    } else {
        psp_gfx_dl_pool_park(ctx);
    }
    while (sPspGfxDlPoolOpen != 0) {
        psp_gfx_dl_pool_emit(ctx, sPspGfxDlPoolOrder[0], reason);
        sPspGfxDlPoolDrained++;
        PspHwCounterProfile_CountPoolEvent(PSP_HW_POOL_EVENT_DRAINED);
    }
    psp_gfx_dl_pool_use_direct(ctx);
}

static int psp_gfx_dl_pool_material_matches(const PspGfxDlBatchSlot* slot, PspGfxTextureHandle texture,
                                            PspGfxTextureEnv textureEnv, u32 textureEnvColor,
                                            PspGfxTextureWrap wrapS, PspGfxTextureWrap wrapT,
                                            int alphaTest, int blend, int premultiplied, int pointFilter) {
    return PspGfxTextureHandle_Equals(slot->texture, texture) &&
           (slot->textureEnv == textureEnv) && (slot->textureEnvColor == textureEnvColor) &&
           (slot->wrapS == wrapS) && (slot->wrapT == wrapT) && (slot->alphaTest == alphaTest) &&
           (slot->blend == blend) && (slot->premultiplied == premultiplied) &&
           (slot->pointFilter == pointFilter);
}

#if PROFILE_PHASES
static int psp_gfx_dl_pool_material_matches_without_wrap(const PspGfxDlBatchSlot* slot,
                                                         PspGfxTextureHandle texture,
                                                         PspGfxTextureEnv textureEnv, u32 textureEnvColor,
                                                         int alphaTest, int blend, int premultiplied,
                                                         int pointFilter) {
    return PspGfxTextureHandle_Equals(slot->texture, texture) &&
           (slot->textureEnv == textureEnv) && (slot->textureEnvColor == textureEnvColor) &&
           (slot->alphaTest == alphaTest) && (slot->blend == blend) &&
           (slot->premultiplied == premultiplied) && (slot->pointFilter == pointFilter);
}
#endif

// takes a free slot, giving up the oldest open one when the pool is full
static u32 psp_gfx_dl_pool_acquire(PspGfxDlContext* ctx) {
    u32 i;

    for (i = 0; i < PSP_BATCH_POOL_SLOTS; i++) {
        if (!sPspGfxDlPool[i].open) {
            break;
        }
    }
    if (i == PSP_BATCH_POOL_SLOTS) {
        i = sPspGfxDlPoolOrder[0];
        psp_gfx_dl_pool_emit(ctx, i, PSP_PROFILE_FLUSH_OTHER);
        sPspGfxDlPoolEvictions++;
        PspHwCounterProfile_CountPoolEvent(PSP_HW_POOL_EVENT_EVICTION);
    }

    sPspGfxDlPool[i].open = 1;
    sPspGfxDlPool[i].count = 0;
    sPspGfxDlPool[i].reserved =
        PspGfxBackend_ReserveVertices(PSP_BATCH_POOL_VERTICES, &sPspGfxDlPool[i].reservation);
    if (!sPspGfxDlPool[i].reserved) {
        PspHwCounterProfile_CountPoolEvent(PSP_HW_POOL_EVENT_RESERVATION_FALLBACK);
    }
    sPspGfxDlPoolOrder[sPspGfxDlPoolOpen++] = (u8) i;
    if (sPspGfxDlPoolOpen > sPspGfxDlPoolPeakOpen) {
        sPspGfxDlPoolPeakOpen = sPspGfxDlPoolOpen;
    }
    sPspGfxDlPoolOpens++;
    PspHwCounterProfile_CountPoolEvent(PSP_HW_POOL_EVENT_OPEN);
    return i;
}

// the current slot filled up, emit it and continue the same material in a new one
static void psp_gfx_dl_pool_rotate_full(PspGfxDlContext* ctx) {
    u32 index;

    if (sPspGfxDlPoolCurrent < 0) {
        return;
    }
    psp_gfx_dl_pool_emit(ctx, (u32) sPspGfxDlPoolCurrent, PSP_PROFILE_FLUSH_BUFFER_FULL);
    sPspGfxDlPoolCapacityFlushes++;
    PspHwCounterProfile_CountPoolEvent(PSP_HW_POOL_EVENT_CAPACITY_FLUSH);
    index = psp_gfx_dl_pool_acquire(ctx);
    psp_gfx_dl_pool_select(ctx, index);
    ctx->batchCount = 0;
    psp_gfx_dl_pool_store(ctx, index);
}

#define psp_gfx_dl_flush_all(ctx, reason) psp_gfx_dl_pool_drain((ctx), (reason))

static void psp_gfx_dl_set_batch_sprites(PspGfxDlContext* ctx, int sprites) {
    if (ctx->batchSprites == sprites) {
        return;
    }
    psp_gfx_dl_flush_all(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    ctx->batchSprites = sprites;
}

static int psp_gfx_dl_texture_barrier_has_pending(const PspGfxDlContext* ctx) {
    return (ctx->batchCount != 0) || (sPspGfxDlPoolOpen != 0);
}

static void psp_gfx_dl_flush_texture_change(PspGfxDlContext* ctx, PspProfileTextureFlushSource source) {
    (void) source;
    if (psp_gfx_dl_texture_barrier_has_pending(ctx)) {
        PspProfiler_CountTextureFlushSource(source);
        PspHwCounterProfile_CountTextureBarrier((u32) source);
    }
    psp_gfx_dl_flush_all(ctx, PSP_PROFILE_FLUSH_TEXTURE_CHANGE);
}

static void psp_gfx_dl_set_batch_texture(PspGfxDlContext* ctx, PspGfxTextureHandle texture,
                                         PspGfxTextureEnv textureEnv, u32 textureEnvColor,
                                         PspGfxDlCombineMode combineMode, u32 primitiveColor, u32 environmentColor,
                                         PspGfxTextureWrap wrapS, PspGfxTextureWrap wrapT, int alphaTest,
                                         int blend, int premultiplied, int pointFilter) {
    // only depth ordered opaque geometry may be regrouped, anything else keeps
    // its position in the submission order
    if ((blend == 0) && (ctx->batchDepthTest != 0) && (ctx->batchDepthWrite != 0)) {
        u32 i;
        u32 index;
#if PROFILE_PHASES
        int mixedWrapVariant = 0;
#endif

        if ((sPspGfxDlPoolCurrent < 0) && (ctx->batchCount != 0)) {
            psp_gfx_dl_flush_reason(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
        }

        {
#if PROFILE_POOL_LOOKUP || !PROFILE_PHASES
            int found = 0;
#if PROFILE_POOL_LOOKUP
            u32 comparisons = 0;
            int fastHit = 0;

            sPspGfxDlPoolLookupCount++;
            sPspGfxDlPoolLookupOpenHistogram[sPspGfxDlPoolOpen]++;
#endif
#if !PROFILE_PHASES
            if ((sPspGfxDlPoolLastHit < PSP_BATCH_POOL_SLOTS) &&
                sPspGfxDlPool[sPspGfxDlPoolLastHit].open &&
                psp_gfx_dl_pool_material_matches(&sPspGfxDlPool[sPspGfxDlPoolLastHit], texture, textureEnv,
                                                 textureEnvColor, wrapS, wrapT, alphaTest, blend,
                                                 premultiplied, pointFilter)) {
                index = sPspGfxDlPoolLastHit;
                found = 1;
#if PROFILE_POOL_LOOKUP
                comparisons = 1;
                fastHit = 1;
                sPspGfxDlPoolLookupLastHitFast++;
#endif
            }
#endif
            if (!found) {
                for (i = 0; i < sPspGfxDlPoolOpen; i++) {
                    index = sPspGfxDlPoolOrder[i];
#if PROFILE_PHASES
                    if (!mixedWrapVariant &&
                        psp_gfx_dl_pool_material_matches_without_wrap(&sPspGfxDlPool[index], texture,
                                                                      textureEnv, textureEnvColor, alphaTest, blend,
                                                                      premultiplied, pointFilter) &&
                        ((sPspGfxDlPool[index].wrapS != wrapS) || (sPspGfxDlPool[index].wrapT != wrapT))) {
                        mixedWrapVariant = 1;
                        PspProfiler_CountWrapBatching(1, 0, 0, 0);
                    }
#endif
                    if (psp_gfx_dl_pool_material_matches(&sPspGfxDlPool[index], texture, textureEnv,
                                                         textureEnvColor, wrapS, wrapT, alphaTest, blend,
                                                         premultiplied, pointFilter)) {
                        found = 1;
#if PROFILE_POOL_LOOKUP
                        comparisons++;
#endif
                        break;
                    }
#if PROFILE_POOL_LOOKUP
                    comparisons++;
#endif
                }
            }
#if PROFILE_POOL_LOOKUP
            if (found) {
                sPspGfxDlPoolLookupHits++;
                sPspGfxDlPoolLookupHitComparisons += comparisons;
                if ((sPspGfxDlPoolCurrent >= 0) && (index == (u32) sPspGfxDlPoolCurrent)) {
                    sPspGfxDlPoolLookupCurrentReuse++;
                }
                if (index == sPspGfxDlPoolLastHit) {
                    sPspGfxDlPoolLookupLastReuse++;
                }
                if (!fastHit) {
                    if (i == 0) {
                        sPspGfxDlPoolLookupHitPosition[0]++;
                    } else if (i == 1) {
                        sPspGfxDlPoolLookupHitPosition[1]++;
                    } else if (i < 4) {
                        sPspGfxDlPoolLookupHitPosition[2]++;
                    } else if (i < 8) {
                        sPspGfxDlPoolLookupHitPosition[3]++;
                    } else if (i < 16) {
                        sPspGfxDlPoolLookupHitPosition[4]++;
                    } else {
                        sPspGfxDlPoolLookupHitPosition[5]++;
                    }
                }
            } else {
                sPspGfxDlPoolLookupMisses++;
                sPspGfxDlPoolLookupMissComparisons += comparisons;
            }
#endif
            if (found) {
#if PROFILE_POOL_LOOKUP || !PROFILE_PHASES
                sPspGfxDlPoolLastHit = index;
#endif
                goto psp_gfx_dl_pool_lookup_hit;
            }
#else
            for (i = 0; i < sPspGfxDlPoolOpen; i++) {
                index = sPspGfxDlPoolOrder[i];
#if PROFILE_PHASES
                if (!mixedWrapVariant &&
                    psp_gfx_dl_pool_material_matches_without_wrap(&sPspGfxDlPool[index], texture,
                                                                  textureEnv, textureEnvColor, alphaTest, blend,
                                                                  premultiplied, pointFilter) &&
                    ((sPspGfxDlPool[index].wrapS != wrapS) || (sPspGfxDlPool[index].wrapT != wrapT))) {
                    mixedWrapVariant = 1;
                    PspProfiler_CountWrapBatching(1, 0, 0, 0);
                }
#endif
                if (psp_gfx_dl_pool_material_matches(&sPspGfxDlPool[index], texture, textureEnv,
                                                     textureEnvColor, wrapS, wrapT, alphaTest, blend,
                                                     premultiplied, pointFilter)) {
                    goto psp_gfx_dl_pool_lookup_hit;
                }
            }
#endif
        }

        psp_gfx_dl_pool_park(ctx);
        index = psp_gfx_dl_pool_acquire(ctx);
        psp_gfx_dl_pool_select(ctx, index);
        ctx->batchCount = 0;
        ctx->batchTexture = texture;
        ctx->batchTextureEnv = textureEnv;
        ctx->batchTextureEnvColor = textureEnvColor;
        ctx->batchCombineMode = combineMode;
        ctx->batchPrimitiveColor = primitiveColor;
        ctx->batchEnvironmentColor = environmentColor;
        ctx->batchWrapS = wrapS;
        ctx->batchWrapT = wrapT;
        ctx->batchAlphaTest = alphaTest;
        ctx->batchBlend = blend;
        ctx->batchPremultiplied = premultiplied;
        ctx->batchPointFilter = pointFilter;
        psp_gfx_dl_pool_store(ctx, index);
        return;

psp_gfx_dl_pool_lookup_hit:
        psp_gfx_dl_pool_park(ctx);
        psp_gfx_dl_pool_load(ctx, index);
        psp_gfx_dl_pool_select(ctx, index);
        ctx->batchCombineMode = combineMode;
        ctx->batchPrimitiveColor = primitiveColor;
        ctx->batchEnvironmentColor = environmentColor;
        sPspGfxDlPoolHits++;
        PspHwCounterProfile_CountPoolEvent(PSP_HW_POOL_EVENT_HIT);
        return;
    }

    // unpoolable material, anything pooled was submitted earlier and draws first
    if (sPspGfxDlPoolOpen != 0) {
        psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
        sPspGfxDlPoolUnpooled++;
        PspHwCounterProfile_CountPoolEvent(PSP_HW_POOL_EVENT_UNPOOLED);
    }
    int textureChanged = !PspGfxTextureHandle_Equals(ctx->batchTexture, texture);
    int textureEnvChanged = ctx->batchTextureEnv != textureEnv;
    int textureEnvColorChanged = ctx->batchTextureEnvColor != textureEnvColor;
    int wrapSChanged = ctx->batchWrapS != wrapS;
    int wrapTChanged = ctx->batchWrapT != wrapT;
    int alphaTestChanged = ctx->batchAlphaTest != alphaTest;
    int blendChanged = ctx->batchBlend != blend;
    int premultipliedChanged = ctx->batchPremultiplied != premultiplied;
    int pointFilterChanged = ctx->batchPointFilter != pointFilter;

    if ((ctx->batchCount != 0) &&
        (textureChanged || textureEnvChanged || textureEnvColorChanged || wrapSChanged || wrapTChanged ||
         alphaTestChanged || blendChanged || premultipliedChanged || pointFilterChanged)) {
        if ((wrapSChanged || wrapTChanged) && !textureChanged && !textureEnvChanged &&
            !textureEnvColorChanged && !alphaTestChanged && !blendChanged && !premultipliedChanged &&
            !pointFilterChanged) {
            PspProfiler_CountWrapBatching(0, 0, 1, ctx->batchCount);
        }
        PspProfiler_CountBatchStateTransitions(textureChanged, textureEnvChanged || textureEnvColorChanged,
                                               wrapSChanged, wrapTChanged,
                                               alphaTestChanged, blendChanged, premultipliedChanged);
#if PROFILE_TRIVIAL_REJECTS
        if (ctx->trivialRejectDiagnosticActive) {
            if (textureChanged) {
                PspProfiler_CountTrivialRejectStateTransition(
                    PSP_PROFILE_TRIVIAL_REJECT_STATE_TEXTURE_ID_OR_REF);
            }
            if (textureEnvChanged || textureEnvColorChanged) {
                PspProfiler_CountTrivialRejectStateTransition(PSP_PROFILE_TRIVIAL_REJECT_STATE_TEXTURE_ENV);
            }
            if (wrapSChanged) {
                PspProfiler_CountTrivialRejectStateTransition(PSP_PROFILE_TRIVIAL_REJECT_STATE_WRAP_S);
            }
            if (wrapTChanged) {
                PspProfiler_CountTrivialRejectStateTransition(PSP_PROFILE_TRIVIAL_REJECT_STATE_WRAP_T);
            }
            if (alphaTestChanged) {
                PspProfiler_CountTrivialRejectStateTransition(PSP_PROFILE_TRIVIAL_REJECT_STATE_ALPHA_TEST);
            }
            if (blendChanged) {
                PspProfiler_CountTrivialRejectStateTransition(PSP_PROFILE_TRIVIAL_REJECT_STATE_BLEND);
            }
            if (premultipliedChanged) {
                PspProfiler_CountTrivialRejectStateTransition(PSP_PROFILE_TRIVIAL_REJECT_STATE_PREMULTIPLIED);
            }
        }
#endif
        if (textureChanged || textureEnvChanged || textureEnvColorChanged || wrapSChanged || wrapTChanged) {
            psp_gfx_dl_flush_texture_change(ctx, PSP_PROFILE_TEXTURE_FLUSH_MATERIAL_KEY);
        } else {
            psp_gfx_dl_flush_reason(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
        }
    }
    ctx->batchTexture = texture;
    ctx->batchTextureEnv = textureEnv;
    ctx->batchTextureEnvColor = textureEnvColor;
    ctx->batchCombineMode = combineMode;
    ctx->batchPrimitiveColor = primitiveColor;
    ctx->batchEnvironmentColor = environmentColor;
    ctx->batchWrapS = wrapS;
    ctx->batchWrapT = wrapT;
    ctx->batchAlphaTest = alphaTest;
    ctx->batchBlend = blend;
    ctx->batchPremultiplied = premultiplied;
    ctx->batchPointFilter = pointFilter;
}

static void psp_gfx_dl_set_batch_depth(PspGfxDlContext* ctx, int depthTest, int depthWrite, int depthBias) {
    if (psp_gfx_dl_texture_barrier_has_pending(ctx) &&
        ((ctx->batchDepthTest != depthTest) || (ctx->batchDepthWrite != depthWrite) ||
         (ctx->batchDepthBias != depthBias))) {
#if PROFILE_TRIVIAL_REJECTS
        if (ctx->trivialRejectDiagnosticActive) {
            if (ctx->batchDepthTest != depthTest) {
                PspProfiler_CountTrivialRejectStateTransition(PSP_PROFILE_TRIVIAL_REJECT_STATE_DEPTH_TEST);
            }
            if (ctx->batchDepthWrite != depthWrite) {
                PspProfiler_CountTrivialRejectStateTransition(PSP_PROFILE_TRIVIAL_REJECT_STATE_DEPTH_WRITE);
            }
            if (ctx->batchDepthBias != depthBias) {
                PspProfiler_CountTrivialRejectStateTransition(PSP_PROFILE_TRIVIAL_REJECT_STATE_DEPTH_TEST);
            }
        }
#endif
        psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    }
    ctx->batchDepthTest = depthTest;
    ctx->batchDepthWrite = depthWrite;
    ctx->batchDepthBias = depthBias;
}

static void psp_gfx_dl_set_batch_fog_resolved(PspGfxDlContext* ctx, int fog, int originalFog,
                                              const float color[4], float start, float end) {
    if (psp_gfx_dl_texture_barrier_has_pending(ctx) &&
        ((ctx->batchFog != fog) || (ctx->batchOriginalFog != originalFog) ||
         (ctx->batchFogColor[0] != color[0]) ||
         (ctx->batchFogColor[1] != color[1]) || (ctx->batchFogColor[2] != color[2]) ||
         (ctx->batchFogColor[3] != color[3]) || (ctx->batchFogStart != start) ||
         (ctx->batchFogEnd != end))) {
#if PROFILE_TRIVIAL_REJECTS
        if (ctx->trivialRejectDiagnosticActive) {
            PspProfiler_CountTrivialRejectStateTransition(
                PSP_PROFILE_TRIVIAL_REJECT_STATE_FOG_ENABLE_OR_PARAMETERS);
        }
#endif
        psp_gfx_dl_flush_all(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    }
    ctx->batchFog = fog;
    ctx->batchOriginalFog = originalFog;
    ctx->batchFogColor[0] = color[0];
    ctx->batchFogColor[1] = color[1];
    ctx->batchFogColor[2] = color[2];
    ctx->batchFogColor[3] = color[3];
    ctx->batchFogStart = start;
    ctx->batchFogEnd = end;
}

static __attribute__((noinline, noclone)) void psp_gfx_dl_resolve_fog_values(
    PspGfxDlContext* ctx, int fog,
    const PspGfxDlFogProjection* projection,
    float color[4], float* start, float* end) {
    *start = 0.0f;
    *end = 0.0f;
    fog = fog && (ctx->fogMul != 0);
    if (!fog) {
        color[0] = 0.0f;
        color[1] = 0.0f;
        color[2] = 0.0f;
        color[3] = 0.0f;
        return;
    }
    color[0] = (float) ctx->fogR * (1.0f / 255.0f);
    color[1] = (float) ctx->fogG * (1.0f / 255.0f);
    color[2] = (float) ctx->fogB * (1.0f / 255.0f);
    color[3] = (float) ctx->fogA * (1.0f / 255.0f);
#if PSP_ORIGINAL_FOG
    {
        float invFogMul = 1.0f / (float) ctx->fogMul;
        float startNdc = -(float) ctx->fogOffset * invFogMul;
        float endNdc = (255.0f - (float) ctx->fogOffset) * invFogMul;

        *start = psp_gfx_dl_fog_distance(projection, startNdc);
        *end = psp_gfx_dl_fog_distance(projection, endNdc);
    }
#else
    if ((ctx->fogR == 0) && (ctx->fogG == 0) && (ctx->fogB == 0)) {
        if (!psp_gfx_dl_get_black_fog_curve(projection, ctx->fogMul, ctx->fogOffset,
                                            start, end)) {
            *start = 0.0f;
            *end = 0.0f;
        }
    } else {
        float invFogMul = 1.0f / (float) ctx->fogMul;
        float startNdc = -(float) ctx->fogOffset * invFogMul;
        float endNdc = (255.0f - (float) ctx->fogOffset) * invFogMul;

        *start = psp_gfx_dl_fog_distance(projection, startNdc) * 0.45f;
        *end = psp_gfx_dl_fog_distance(projection, endNdc) * 0.5f;
    }
#endif
    if ((*start < 0.0f) || (*end <= *start)) {
        *start = 0.0f;
        *end = 0.0f;
    }
}

static int psp_gfx_dl_resolve_fog_state_values(PspGfxDlContext* ctx, const PspGfxDlVertex* vertex,
                                               int pretransformed, float color[4], float* start, float* end) {
    int requestedFog = !pretransformed && ((ctx->otherModeL >> 30) == G_BL_CLR_FOG);

    psp_gfx_dl_resolve_fog_values(ctx, requestedFog,
                                  psp_gfx_dl_vertex_fog_projection(ctx, vertex),
                                  color, start, end);
    return requestedFog && (ctx->fogMul != 0) && (*end > *start) && (*start >= 0.0f);
}

#if PSP_RENDERER_DIAGNOSTICS
static void psp_gfx_dl_trace_fog_curve(const PspGfxDlContext* ctx,
                                       const PspGfxDlFogProjection* projection,
                                       float start, float end) {
    static const u8 samples[4] = { 8, 16, 24, 31 };
    char line[512];
    u32 used;
    u32 i;

    if ((ctx->fogMul == 0) || (end <= start)) {
        return;
    }
    used = (u32) snprintf(line, sizeof(line),
                          "[rdp-trace-fog-curve] proj=%.7f,%.7f,%.7f,%.7f gl=%.2f..%.2f",
                          projection->p22, projection->p23, projection->p32, projection->p33,
                          start, end);
    for (i = 0; i < 4; i++) {
        u32 q = samples[i];
        float alpha = (float) ((q << 3) + 4U);
        float ndcZ = (alpha - (float) ctx->fogOffset) / (float) ctx->fogMul;
        float distance = psp_gfx_dl_fog_distance(projection, ndcZ);
        float hardware = (distance - start) / (end - start);

        if (hardware < 0.0f) {
            hardware = 0.0f;
        } else if (hardware > 1.0f) {
            hardware = 1.0f;
        }
        used += (u32) snprintf(line + used, sizeof(line) - used,
                               " q%lu=%.1f:%u/%.3f", (unsigned long) q, distance,
                               (unsigned int) sPspGfxDlPresentedFogAlpha[q], hardware);
    }
    PspPlatform_LogLine(line);
}
#endif

static void psp_gfx_dl_set_batch_fog(PspGfxDlContext* ctx, int fog,
                                     const PspGfxDlFogProjection* projection) {
    float color[4];
    float start;
    float end;
    int originalFog = PSP_ORIGINAL_FOG && fog;

    if (!fog && !ctx->batchFog && !ctx->batchOriginalFog) {
        return;
    }
    psp_gfx_dl_resolve_fog_values(ctx, fog, projection, color, &start, &end);
    fog = fog && (ctx->fogMul != 0) && (end > start) && (start >= 0.0f);
    psp_gfx_dl_set_batch_fog_resolved(ctx, originalFog ? 0 : fog,
                                      originalFog, color, start, end);
}

static void psp_gfx_dl_set_batch_transform(PspGfxDlContext* ctx, int pretransformed, int screenSpace, u32 projectionSerial,
                                           const float projection[4][4]) {
    if (psp_gfx_dl_texture_barrier_has_pending(ctx) &&
        ((ctx->batchScreenSpace != screenSpace) || (ctx->batchPretransformed != pretransformed) ||
         (!pretransformed && (ctx->batchProjectionSerial != projectionSerial)))) {
#if PROFILE_TRIVIAL_REJECTS
        if (ctx->trivialRejectDiagnosticActive) {
            PspProfiler_CountTrivialRejectStateTransition(
                PSP_PROFILE_TRIVIAL_REJECT_STATE_TRANSFORM_OR_PROJECTION);
        }
#endif
        psp_gfx_dl_flush_all(ctx, PSP_PROFILE_FLUSH_TRANSFORM_CHANGE);
    }
    if (!ctx->batchTransformSet || (ctx->batchScreenSpace != screenSpace) ||
        (ctx->batchPretransformed != pretransformed) ||
        (!pretransformed && (ctx->batchProjectionSerial != projectionSerial))) {
        ctx->batchScreenSpace = screenSpace;
        ctx->batchPretransformed = pretransformed;
        ctx->batchProjectionSerial = projectionSerial;
        if (!pretransformed && (projection != NULL)) {
            psp_gfx_dl_mtx_copy(ctx->batchProjection, projection);
        } else {
            psp_gfx_dl_identity(ctx->batchProjection);
        }
        ctx->batchTransformSet = 1;
    }
}

static int psp_gfx_dl_resolve_effective_material_state(PspGfxDlContext* ctx) {
    PspGfxDlEffectiveMaterialState* material = &ctx->effectiveMaterial;
    PspGfxDlMaterialClassification* classification = &material->classification;
    int premultiplied;
#if PSP_RENDERER_DIAGNOSTICS
    u32 materialClassKey;
#endif

    if (material->valid && !material->dirty) {
        return 0;
    }

#if PSP_RENDERER_DIAGNOSTICS
    materialClassKey = psp_gfx_dl_material_class_key(ctx);
#endif
    if (!classification->valid || classification->dirty) {
        classification->textureEnv = psp_gfx_dl_texture_env_for_combine(ctx);
        classification->alphaTest = psp_gfx_dl_alpha_test_enabled(ctx);
        classification->blend = psp_gfx_dl_blend_enabled(ctx);
        classification->premultiplied = psp_gfx_dl_premultiplied_blend_enabled(ctx);
        classification->pointFilter = psp_gfx_dl_effective_point_filter(ctx);
        classification->primitiveTextureEnvColor =
            classification->textureEnv == PSP_GFX_TEX_BLEND;
        classification->valid = 1;
        classification->dirty = 0;
    }
    premultiplied = classification->premultiplied;
    if (ctx->textureEnabled && !PspGfxTextureHandle_IsValid(ctx->texture)) {
        psp_gfx_dl_prepare_texture(ctx, premultiplied);
    }

    material->texture = ctx->textureEnabled ? ctx->texture : PspGfxTextureHandle_Null();
    /* Frontend intent (gsSPTexture on/off), not derived from texture. */
    material->textureEnvColor = classification->primitiveTextureEnvColor
                                    ? psp_gfx_dl_primitive_rgb_texture_env_color(ctx)
                                    : 0;
    material->wrapS = psp_gfx_dl_texture_material_wrap(ctx, ctx->textureCms, ctx->textureMaskS);
    material->wrapT = psp_gfx_dl_texture_material_wrap(ctx, ctx->textureCmt, ctx->textureMaskT);
    material->valid = 1;
    material->dirty = 0;
#if PSP_RENDERER_DIAGNOSTICS
    psp_gfx_dl_material_class_note(materialClassKey, psp_gfx_dl_material_class_signature(ctx));
#endif
    return 1;
}

static int psp_gfx_dl_resolve_effective_depth_state(PspGfxDlContext* ctx) {
    PspGfxDlEffectiveDepthState* depth = &ctx->effectiveDepth;

    if (depth->valid && !depth->dirty) {
        return 0;
    }
    depth->depthTest = (ctx->geometryMode & G_ZBUFFER) != 0;
    depth->depthWrite = (ctx->otherModeL & Z_UPD) != 0;
    depth->depthBias = psp_gfx_dl_depth_bias_enabled(ctx);
    depth->valid = 1;
    depth->dirty = 0;
    return 1;
}

static int psp_gfx_dl_resolve_effective_fog_state(PspGfxDlContext* ctx, const PspGfxDlVertex* vertex,
                                                  int pretransformed) {
    PspGfxDlEffectiveFogState* fog = &ctx->effectiveFog;
    u32 projectionSerial = pretransformed ? 0 : vertex->projectionSerial;

    if (fog->valid && !fog->dirty && (fog->pretransformed == pretransformed) &&
        (fog->projectionSerial == projectionSerial)) {
        return 0;
    }

    fog->fog = psp_gfx_dl_resolve_fog_state_values(ctx, vertex, pretransformed,
                                                   fog->color, &fog->start, &fog->end);
    fog->pretransformed = pretransformed;
    fog->projectionSerial = projectionSerial;
    fog->valid = 1;
    fog->dirty = 0;
    return 1;
}

static void psp_gfx_dl_resolve_effective_state(PspGfxDlContext* ctx, const PspGfxDlVertex* vertex,
                                               int pretransformed, int* materialResolved, int* depthResolved,
                                               int* fogResolved) {
    *materialResolved = psp_gfx_dl_resolve_effective_material_state(ctx);
    *depthResolved = psp_gfx_dl_resolve_effective_depth_state(ctx);
    *fogResolved = psp_gfx_dl_resolve_effective_fog_state(ctx, vertex, pretransformed);
}

#if PSP_RENDERER_DIAGNOSTICS
// records the effective material tuple and returns nothing; triangles are
// attributed separately so corpus totals reconcile with stats.triangleCount
static void psp_gfx_dl_material_corpus_note_state(const PspGfxDlContext* ctx) {
    const PspGfxDlEffectiveMaterialState* material = &ctx->effectiveMaterial;
    u32 geometryMode = ctx->geometryMode & PSP_GFX_DL_MATERIAL_GEOMETRY_MASK;
    u32 textured = PspGfxTextureHandle_IsValid(material->texture);
    u32 textureFormat = textured ? ctx->textureFormat : 0;
    u32 textureSize = textured ? ctx->textureSize : 0;
    PspGfxTextureWrap wrapS = psp_gfx_dl_texture_wrap(ctx->textureCms, ctx->textureMaskS);
    PspGfxTextureWrap wrapT = psp_gfx_dl_texture_wrap(ctx->textureCmt, ctx->textureMaskT);
    u32 key;
    u32 i;

    // FNV-1a over the N64-level inputs plus the resolved booleans
    key = 2166136261U;
    key = (key ^ (u32) ctx->combineMode) * 16777619U;
    key = (key ^ ctx->otherModeH) * 16777619U;
    key = (key ^ ctx->otherModeL) * 16777619U;
    key = (key ^ geometryMode) * 16777619U;
    key = (key ^ textureFormat) * 16777619U;
    key = (key ^ textureSize) * 16777619U;
    key = (key ^ (textured | ((u32) material->classification.textureEnv << 1) | ((u32) wrapS << 5) |
                  ((u32) wrapT << 7) |
                  ((u32) (material->classification.alphaTest != 0) << 9) |
                  ((u32) (material->classification.blend != 0) << 10) |
                  ((u32) (material->classification.premultiplied != 0) << 11) |
                  ((u32) (material->classification.pointFilter != 0) << 12) |
                  ((u32) (ctx->effectiveDepth.depthTest != 0) << 13) |
                  ((u32) (ctx->effectiveDepth.depthWrite != 0) << 14) |
                  ((u32) (ctx->effectiveFog.fog != 0) << 15))) *
          16777619U;

    for (i = 0; i < sPspGfxDlMaterialCorpusCount; i++) {
        if (sPspGfxDlMaterialCorpus[i].key == key) {
            sPspGfxDlMaterialCorpus[i].applyCount++;
            sPspGfxDlMaterialCorpusCurrent = i;
            return;
        }
    }

    if (sPspGfxDlMaterialCorpusCount >= PSP_GFX_DL_MATERIAL_CORPUS_ENTRIES) {
        sPspGfxDlMaterialCorpusOverflow++;
        sPspGfxDlMaterialCorpusCurrent = PSP_GFX_DL_MATERIAL_CORPUS_NONE;
        return;
    }

    i = sPspGfxDlMaterialCorpusCount++;
    sPspGfxDlMaterialCorpus[i].key = key;
    sPspGfxDlMaterialCorpus[i].combineMode = (u32) ctx->combineMode;
    sPspGfxDlMaterialCorpus[i].otherModeH = ctx->otherModeH;
    sPspGfxDlMaterialCorpus[i].otherModeL = ctx->otherModeL;
    sPspGfxDlMaterialCorpus[i].geometryMode = geometryMode;
    sPspGfxDlMaterialCorpus[i].textureFormat = textureFormat;
    sPspGfxDlMaterialCorpus[i].textureSize = textureSize;
    sPspGfxDlMaterialCorpus[i].applyCount = 1;
    sPspGfxDlMaterialCorpus[i].triangleCount = 0;
    sPspGfxDlMaterialCorpus[i].textured = (u8) textured;
    sPspGfxDlMaterialCorpus[i].textureEnv = (u8) material->classification.textureEnv;
    sPspGfxDlMaterialCorpus[i].wrapS = (u8) wrapS;
    sPspGfxDlMaterialCorpus[i].wrapT = (u8) wrapT;
    sPspGfxDlMaterialCorpus[i].alphaTest = material->classification.alphaTest != 0;
    sPspGfxDlMaterialCorpus[i].blend = material->classification.blend != 0;
    sPspGfxDlMaterialCorpus[i].premultiplied = material->classification.premultiplied != 0;
    sPspGfxDlMaterialCorpus[i].pointFilter = material->classification.pointFilter != 0;
    sPspGfxDlMaterialCorpus[i].depthTest = ctx->effectiveDepth.depthTest != 0;
    sPspGfxDlMaterialCorpus[i].depthWrite = ctx->effectiveDepth.depthWrite != 0;
    sPspGfxDlMaterialCorpus[i].fog = ctx->effectiveFog.fog != 0;
    sPspGfxDlMaterialCorpusCurrent = i;
}

static void psp_gfx_dl_material_corpus_add_triangles(u32 count) {
    sPspGfxDlMaterialCorpusTriangles += count;
    if (sPspGfxDlMaterialCorpusCurrent < sPspGfxDlMaterialCorpusCount) {
        sPspGfxDlMaterialCorpus[sPspGfxDlMaterialCorpusCurrent].triangleCount += count;
    } else {
        sPspGfxDlMaterialCorpusUnattributed += count;
    }
}

// triangles rejected before any material was applied; never charge them to the
// previous triangle's material
static void psp_gfx_dl_material_corpus_add_rejected(u32 count) {
    sPspGfxDlMaterialCorpusTriangles += count;
    sPspGfxDlMaterialCorpusUnattributed += count;
}
#endif

#if PROFILE_PHASES || PSP_RENDERER_DIAGNOSTICS || PROFILE_TRIVIAL_REJECTS
static void psp_gfx_dl_note_effective_batch_state(PspGfxDlContext* ctx, int resolved,
                                                   int materialResolved, int depthResolved, int fogResolved,
                                                   PspGfxTextureWrap wrapS, PspGfxTextureWrap wrapT) {
#if PROFILE_PHASES
    psp_gfx_dl_profile_triangle_wrap(ctx, ctx->textureCms, ctx->textureMaskS, wrapS);
    psp_gfx_dl_profile_triangle_wrap(ctx, ctx->textureCmt, ctx->textureMaskT, wrapT);
#endif
    if ((ctx->batchWrapS != wrapS) || (ctx->batchWrapT != wrapT)) {
        PspProfiler_CountWrapBatching(0, 1, 0, 0);
    }
    PspProfiler_CountEffectiveState(resolved ? 1 : 0, resolved ? 0 : 1, materialResolved, depthResolved,
                                    fogResolved);
#if PSP_RENDERER_DIAGNOSTICS
    // note on every call, cache hit or miss, so triangles attribute to the material in force
    psp_gfx_dl_material_corpus_note_state(ctx);
#endif
#if PROFILE_TRIVIAL_REJECTS
    if (ctx->trivialRejectDiagnosticActive) {
        PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_EFFECTIVE_STATE_CALLS, 1);
        PspProfiler_CountTrivialRejectCost(resolved ? PSP_PROFILE_TRIVIAL_REJECT_COST_EFFECTIVE_STATE_RESOLVES
                                                    : PSP_PROFILE_TRIVIAL_REJECT_COST_EFFECTIVE_STATE_REUSES,
                                           1);
        if (PspGfxTextureHandle_IsValid(ctx->effectiveMaterial.texture)) {
            PspProfiler_CountTrivialRejectRenderState(PSP_PROFILE_TRIVIAL_REJECT_RENDER_TEXTURED);
        } else {
            PspProfiler_CountTrivialRejectRenderState(PSP_PROFILE_TRIVIAL_REJECT_RENDER_UNTEXTURED);
        }
        if (ctx->effectiveMaterial.classification.alphaTest) {
            PspProfiler_CountTrivialRejectRenderState(PSP_PROFILE_TRIVIAL_REJECT_RENDER_ALPHA_TEST);
        }
        if (ctx->effectiveMaterial.classification.blend) {
            PspProfiler_CountTrivialRejectRenderState(PSP_PROFILE_TRIVIAL_REJECT_RENDER_BLEND);
        }
        if (ctx->effectiveDepth.depthTest) {
            PspProfiler_CountTrivialRejectRenderState(PSP_PROFILE_TRIVIAL_REJECT_RENDER_DEPTH_TEST);
        }
        if (ctx->effectiveDepth.depthWrite) {
            PspProfiler_CountTrivialRejectRenderState(PSP_PROFILE_TRIVIAL_REJECT_RENDER_DEPTH_WRITE);
        }
        if (ctx->effectiveFog.fog) {
            PspProfiler_CountTrivialRejectRenderState(PSP_PROFILE_TRIVIAL_REJECT_RENDER_FOG);
        }
    }
#endif
}
#else
#define psp_gfx_dl_note_effective_batch_state(...) ((void) 0)
#endif

static int psp_gfx_dl_apply_effective_batch_state(PspGfxDlContext* ctx, const PspGfxDlVertex* vertex,
                                                  int pretransformed,
                                                  const PspGfxDlVertex* const* vertices, u32 count) {
    int materialResolved;
    int depthResolved;
    int fogResolved;
    int resolved;
    PspGfxTextureWrap wrapS;
    PspGfxTextureWrap wrapT;

    psp_gfx_dl_resolve_effective_state(ctx, vertex, pretransformed, &materialResolved, &depthResolved, &fogResolved);
    wrapS = ctx->effectiveMaterial.wrapS;
    wrapT = ctx->effectiveMaterial.wrapT;
    if (wrapS == PSP_GFX_WRAP_MIRROR) {
        wrapS = psp_gfx_dl_texture_fallback_wrap(vertices, count, ctx->textureUploadWidth, 0);
    }
    if (wrapT == PSP_GFX_WRAP_MIRROR) {
        wrapT = psp_gfx_dl_texture_fallback_wrap(vertices, count, ctx->textureUploadHeight, 1);
    }
    resolved = materialResolved || depthResolved || fogResolved || (ctx->batchWrapS != wrapS) || (ctx->batchWrapT != wrapT);
    psp_gfx_dl_note_effective_batch_state(ctx, resolved, materialResolved, depthResolved, fogResolved, wrapS, wrapT);
    if (!resolved) {
        return PspGfxTextureHandle_IsValid(ctx->effectiveMaterial.texture);
    }
    psp_gfx_dl_set_batch_transform(ctx, pretransformed, 0, vertex->projectionSerial, vertex->projection);
    psp_gfx_dl_set_batch_depth(ctx, ctx->effectiveDepth.depthTest, ctx->effectiveDepth.depthWrite,
                               ctx->effectiveDepth.depthBias);
    {
        int originalFog = PSP_ORIGINAL_FOG && !pretransformed &&
                          ((ctx->otherModeL >> 30) == G_BL_CLR_FOG);

        psp_gfx_dl_set_batch_fog_resolved(ctx,
                                          originalFog ? 0 : ctx->effectiveFog.fog,
                                          originalFog, ctx->effectiveFog.color,
                                          ctx->effectiveFog.start, ctx->effectiveFog.end);
    }
    psp_gfx_dl_set_batch_texture(ctx, ctx->effectiveMaterial.texture,
                                 ctx->effectiveMaterial.classification.textureEnv,
                                 ctx->effectiveMaterial.textureEnvColor,
                                 ctx->combineMode, psp_gfx_dl_primitive_color(ctx),
                                 psp_gfx_dl_environment_color(ctx),
                                 wrapS, wrapT,
                                 ctx->effectiveMaterial.classification.alphaTest,
                                 ctx->effectiveMaterial.classification.blend,
                                 ctx->effectiveMaterial.classification.premultiplied,
                                 ctx->effectiveMaterial.classification.pointFilter);
    return PspGfxTextureHandle_IsValid(ctx->effectiveMaterial.texture);
}

static int psp_gfx_dl_vertex_is_valid(PspGfxDlContext* ctx, u8 index) {
    return (index < PSP_GFX_DL_MAX_VERTICES) && ctx->vertices[index].state.fields.valid;
}

#if PSP_RENDERER_DIAGNOSTICS
static u32 psp_gfx_dl_trace_hash_mix(u32 hash, u32 value) {
    hash ^= value;
    return hash * 16777619U;
}

static const char* psp_gfx_dl_trace_combine_name(PspGfxDlCombineMode mode) {
    static const char* const names[] = {
        "unknown", "shade", "primitive", "decal-rgb", "decal-rgba",
        "mod-shade-decal-a", "mod-shade-a", "mod-prim-a", "mod-shade-prim-a", "env-tex-prim-a"
    };

    return ((u32) mode < ARRAY_COUNT(names)) ? names[mode] : "invalid";
}

static const char* psp_gfx_dl_trace_wrap_name(PspGfxTextureWrap wrap) {
    if (wrap == PSP_GFX_WRAP_CLAMP) {
        return "clamp";
    }
    return (wrap == PSP_GFX_WRAP_MIRROR) ? "mirror" : "repeat";
}

static u32 psp_gfx_dl_trace_state_hash(const PspGfxDlContext* ctx, int fog, float fogStart, float fogEnd) {
    union {
        float f;
        u32 u;
    } startBits, endBits;
    u32 hash = 2166136261U;

    startBits.f = fogStart;
    endBits.f = fogEnd;
    hash = psp_gfx_dl_trace_hash_mix(hash, ctx->combineMux0);
    hash = psp_gfx_dl_trace_hash_mix(hash, ctx->combineMux1);
    hash = psp_gfx_dl_trace_hash_mix(hash, ctx->otherModeH);
    hash = psp_gfx_dl_trace_hash_mix(hash, ctx->otherModeL);
    hash = psp_gfx_dl_trace_hash_mix(hash, ctx->geometryMode);
    hash = psp_gfx_dl_trace_hash_mix(hash, ctx->primitiveColorRaw);
    hash = psp_gfx_dl_trace_hash_mix(hash, ctx->environmentColorRaw);
    hash = psp_gfx_dl_trace_hash_mix(hash, ctx->fogColorRaw);
    hash = psp_gfx_dl_trace_hash_mix(hash, (u32) (uintptr_t) ctx->textureImage);
    hash = psp_gfx_dl_trace_hash_mix(hash, (ctx->textureFormat << 28) | (ctx->textureSize << 24) |
                                           (ctx->textureCms << 20) | (ctx->textureCmt << 18) |
                                           (ctx->textureMaskS << 12) | (ctx->textureMaskT << 8) |
                                           (ctx->textureShiftS << 4) | ctx->textureShiftT);
    hash = psp_gfx_dl_trace_hash_mix(hash, (ctx->textureWidth << 16) ^ ctx->textureHeight);
    hash = psp_gfx_dl_trace_hash_mix(hash, (u32) ctx->textureTileUls);
    hash = psp_gfx_dl_trace_hash_mix(hash, (u32) ctx->textureTileUlt);
    hash = psp_gfx_dl_trace_hash_mix(hash, (u32) fog);
    hash = psp_gfx_dl_trace_hash_mix(hash, startBits.u);
    return psp_gfx_dl_trace_hash_mix(hash, endBits.u);
}

static int psp_gfx_dl_trace_state(PspGfxDlContext* ctx, const char* kind, const Gfx* cmd, u32 depth,
                                  int force, int fog, float fogStart, float fogEnd) {
    PspGfxTextureWrap wrapS;
    PspGfxTextureWrap wrapT;
    u32 hash;
    char line[768];

    if (!ctx->traceActive) {
        return 0;
    }
    hash = psp_gfx_dl_trace_state_hash(ctx, fog, fogStart, fogEnd);
    if (!force && ctx->traceHasStateHash && (ctx->traceLastStateHash == hash)) {
        return 0;
    }
    ctx->traceLastStateHash = hash;
    ctx->traceHasStateHash = 1;
    if (ctx->traceRecordCount >= PSP_GFX_DL_TRACE_MAX_RECORDS) {
        ctx->traceDroppedCount++;
        return 0;
    }
    ctx->traceRecordCount++;
    wrapS = psp_gfx_dl_texture_wrap(ctx->textureCms, ctx->textureMaskS);
    wrapT = psp_gfx_dl_texture_wrap(ctx->textureCmt, ctx->textureMaskT);

    snprintf(line, sizeof(line),
             "[rdp-trace-state] task=%lu draw=%lu kind=%s depth=%lu cmd=%p mux=%06lx,%08lx combine=%s "
             "unknown=%d otherH=%08lx otherL=%08lx cycle=%lu prim=%08lx env=%08lx fogColor=%08lx "
             "alphaCmp=%lu alphaTest=%d forceBl=%d blend=%d premul=%d texA=%d blender=%04lx "
             "zGeom=%d zCmp=%d zTest=%d zWrite=%d "
             "geom=%08lx texgen=%d fog=%d fogFactor=%d,%d fogRange=%.2f..%.2f",
             (unsigned long) ctx->taskIndex, (unsigned long) ctx->traceDrawIndex, kind,
             (unsigned long) depth, (const void*) cmd, (unsigned long) ctx->combineMux0,
             (unsigned long) ctx->combineMux1, psp_gfx_dl_trace_combine_name(ctx->combineMode),
             ctx->combineMode == PSP_GFX_DL_COMBINE_UNKNOWN, (unsigned long) ctx->otherModeH,
             (unsigned long) ctx->otherModeL,
             (unsigned long) ((ctx->otherModeH >> G_MDSFT_CYCLETYPE) & 3U),
             (unsigned long) ctx->primitiveColorRaw, (unsigned long) ctx->environmentColorRaw,
             (unsigned long) ctx->fogColorRaw, (unsigned long) (ctx->otherModeL & 3U),
             psp_gfx_dl_alpha_test_enabled(ctx), (ctx->otherModeL & FORCE_BL) != 0,
             psp_gfx_dl_blend_enabled(ctx), psp_gfx_dl_premultiplied_blend_enabled(ctx),
             ctx->combineUsesTextureAlpha, (unsigned long) (ctx->otherModeL >> 16),
             (ctx->geometryMode & G_ZBUFFER) != 0,
             (ctx->otherModeL & Z_CMP) != 0, (ctx->geometryMode & G_ZBUFFER) != 0,
             (ctx->otherModeL & Z_UPD) != 0, (unsigned long) ctx->geometryMode,
             (ctx->geometryMode & G_TEXTURE_GEN) != 0, fog, ctx->fogMul, ctx->fogOffset,
             fogStart, fogEnd);
    PspPlatform_LogLine(line);

    snprintf(line, sizeof(line),
             "[rdp-trace-tile] task=%lu draw=%lu image=%p enabled=%d fmt=%lu size=%lu tile=%lux%lu "
             "upload=%lux%lu+%lu,%lu origin=%ld,%ld scale=%ld,%ld "
             "S(cm=%lu clamp=%d mirror=%d mask=%lu shift=%lu ->%s) "
             "T(cm=%lu clamp=%d mirror=%d mask=%lu shift=%lu ->%s) filter=%s",
             (unsigned long) ctx->taskIndex, (unsigned long) ctx->traceDrawIndex, ctx->textureImage,
             ctx->textureEnabled, (unsigned long) ctx->textureFormat, (unsigned long) ctx->textureSize,
             (unsigned long) ctx->textureWidth, (unsigned long) ctx->textureHeight,
             (unsigned long) ctx->textureUploadWidth, (unsigned long) ctx->textureUploadHeight,
             (unsigned long) ctx->textureUploadX, (unsigned long) ctx->textureUploadY,
             (long) ctx->textureTileUls, (long) ctx->textureTileUlt,
             (long) ctx->textureScaleS, (long) ctx->textureScaleT,
             (unsigned long) ctx->textureCms, (ctx->textureCms & G_TX_CLAMP) != 0,
             (ctx->textureCms & G_TX_MIRROR) != 0, (unsigned long) ctx->textureMaskS,
             (unsigned long) ctx->textureShiftS, psp_gfx_dl_trace_wrap_name(wrapS),
             (unsigned long) ctx->textureCmt, (ctx->textureCmt & G_TX_CLAMP) != 0,
             (ctx->textureCmt & G_TX_MIRROR) != 0, (unsigned long) ctx->textureMaskT,
             (unsigned long) ctx->textureShiftT, psp_gfx_dl_trace_wrap_name(wrapT),
             psp_gfx_dl_effective_point_filter(ctx) ? "point" : "bilerp");
    PspPlatform_LogLine(line);
    return 1;
}

#if PSP_ORIGINAL_FOG
static float psp_gfx_dl_fog_interpolate_affine(const PspGfxDlVertex* const vertices[3],
                                               const float weights[3]) {
    return weights[0] * vertices[0]->state.fields.fogAlpha +
           weights[1] * vertices[1]->state.fields.fogAlpha +
           weights[2] * vertices[2]->state.fields.fogAlpha;
}

static float psp_gfx_dl_fog_interpolate_perspective(const PspGfxDlVertex* const vertices[3],
                                                    const float weights[3]) {
    float weightedFog = 0.0f;
    float weightedInverseW = 0.0f;
    u32 i;

    for (i = 0; i < 3; i++) {
        float inverseW = 1.0f / vertices[i]->clipW;

        weightedFog += weights[i] * vertices[i]->state.fields.fogAlpha * inverseW;
        weightedInverseW += weights[i] * inverseW;
    }
    return weightedFog / weightedInverseW;
}

static void psp_gfx_dl_trace_fog_interpolation(PspGfxDlContext* ctx,
                                               const PspGfxDlVertex* const vertices[3]) {
    float centroidWeights[3] = { 1.0f / 3.0f, 1.0f / 3.0f, 1.0f / 3.0f };
    float nearWeights[3] = { 0.2f, 0.2f, 0.2f };
    float edgeWeights[3] = { 0.45f, 0.45f, 0.45f };
    float affine[3];
    float perspective[3];
    u32 order[3] = { 0, 1, 2 };
    u32 minAlpha = vertices[0]->state.fields.fogAlpha;
    u32 maxAlpha = minAlpha;
    u32 i;
    u32 j;
    char line[640];

    for (i = 1; i < 3; i++) {
        if (vertices[i]->state.fields.fogAlpha < minAlpha) {
            minAlpha = vertices[i]->state.fields.fogAlpha;
        }
        if (vertices[i]->state.fields.fogAlpha > maxAlpha) {
            maxAlpha = vertices[i]->state.fields.fogAlpha;
        }
    }
    if ((ctx->fogInterpolationSampleCount >= 12) || ((maxAlpha - minAlpha) < 64U)) {
        return;
    }
    for (i = 0; i < 3; i++) {
        for (j = i + 1; j < 3; j++) {
            if (vertices[order[j]]->state.fields.fogAlpha < vertices[order[i]]->state.fields.fogAlpha) {
                u32 swap = order[i];
                order[i] = order[j];
                order[j] = swap;
            }
        }
    }
    nearWeights[order[0]] = 0.6f;
    edgeWeights[order[2]] = 0.1f;
    affine[0] = psp_gfx_dl_fog_interpolate_affine(vertices, centroidWeights);
    perspective[0] = psp_gfx_dl_fog_interpolate_perspective(vertices, centroidWeights);
    affine[1] = psp_gfx_dl_fog_interpolate_affine(vertices, nearWeights);
    perspective[1] = psp_gfx_dl_fog_interpolate_perspective(vertices, nearWeights);
    affine[2] = psp_gfx_dl_fog_interpolate_affine(vertices, edgeWeights);
    perspective[2] = psp_gfx_dl_fog_interpolate_perspective(vertices, edgeWeights);
    snprintf(line, sizeof(line),
             "[fog-interpolation] task=%lu draw=%lu "
             "screen=%.2f,%.2f/%.2f,%.2f/%.2f,%.2f "
             "clipW=%.6f,%.6f,%.6f fogAlpha=%u,%u,%u "
             "centroid=%.2f,%.2f,%+.2f near=%.2f,%.2f,%+.2f edge=%.2f,%.2f,%+.2f",
             (unsigned long) ctx->taskIndex, (unsigned long) ctx->traceDrawIndex,
             (vertices[0]->x + 1.0f) * 240.0f, (1.0f - vertices[0]->y) * 136.0f,
             (vertices[1]->x + 1.0f) * 240.0f, (1.0f - vertices[1]->y) * 136.0f,
             (vertices[2]->x + 1.0f) * 240.0f, (1.0f - vertices[2]->y) * 136.0f,
             vertices[0]->clipW, vertices[1]->clipW, vertices[2]->clipW,
             (unsigned int) vertices[0]->state.fields.fogAlpha,
             (unsigned int) vertices[1]->state.fields.fogAlpha,
             (unsigned int) vertices[2]->state.fields.fogAlpha,
             affine[0], perspective[0], perspective[0] - affine[0],
             affine[1], perspective[1], perspective[1] - affine[1],
             affine[2], perspective[2], perspective[2] - affine[2]);
    PspPlatform_LogLine(line);
    ctx->fogInterpolationSampleCount++;
}
#endif

#if PSP_ORIGINAL_FOG
static void psp_gfx_dl_trace_fog_interpolation_if_needed(
    PspGfxDlContext* ctx, int pretransformed, const PspGfxDlVertex* const vertices[3]) {
    if (((ctx->otherModeL >> 30) == G_BL_CLR_FOG) && !pretransformed &&
        ((ctx->geometryMode & G_FOG) != 0) &&
        ((ctx->geometryMode & G_ZBUFFER) == 0) && !psp_gfx_dl_alpha_test_enabled(ctx) &&
        !psp_gfx_dl_blend_enabled(ctx)) {
        psp_gfx_dl_trace_fog_interpolation(ctx, vertices);
    }
}
#endif

static void psp_gfx_dl_trace_triangle(PspGfxDlContext* ctx, const Gfx* cmd, u32 depth, u8 a, u8 b, u8 c) {
    const PspGfxDlVertex* vertices[3];
    float fogColor[4];
    float fogStart = 0.0f;
    float fogEnd = 0.0f;
    float fogNdc[3];
    float u[3] = { 0.0f, 0.0f, 0.0f };
    float v[3] = { 0.0f, 0.0f, 0.0f };
    int pretransformed;
    int fog;
    int rdpFog;
    int force;
    char line[768];
    u32 i;

    if (!ctx->traceActive) {
        return;
    }
    ctx->traceDrawIndex++;
#if PSP_GFX_BACKEND_GU
    if (__builtin_expect(sPspGfxDlDeferredSlotsActive, 0)) {
        psp_gfx_dl_deferred_check_tri(ctx, a, b, c);
    }
#endif
    if (!psp_gfx_dl_vertex_is_valid(ctx, a) || !psp_gfx_dl_vertex_is_valid(ctx, b) ||
        !psp_gfx_dl_vertex_is_valid(ctx, c)) {
        if (psp_gfx_dl_trace_state(ctx, "tri-invalid", cmd, depth, 1, 0, 0.0f, 0.0f)) {
            snprintf(line, sizeof(line), "[rdp-trace-geom] task=%lu draw=%lu indices=%u,%u,%u invalid=1",
                     (unsigned long) ctx->taskIndex, (unsigned long) ctx->traceDrawIndex, a, b, c);
            PspPlatform_LogLine(line);
        }
        return;
    }

    vertices[0] = &ctx->vertices[a];
    vertices[1] = &ctx->vertices[b];
    vertices[2] = &ctx->vertices[c];
    pretransformed = !ctx->hasProjection || (vertices[0]->projectionSerial == 0) ||
                     (vertices[0]->projectionSerial != vertices[1]->projectionSerial) ||
                     (vertices[0]->projectionSerial != vertices[2]->projectionSerial);
    fog = psp_gfx_dl_resolve_fog_state_values(ctx, vertices[0], pretransformed,
                                              fogColor, &fogStart, &fogEnd);
    rdpFog = !pretransformed && ((ctx->otherModeL >> 30) == G_BL_CLR_FOG);
    force = (ctx->combineMode == PSP_GFX_DL_COMBINE_UNKNOWN);
    for (i = 0; i < 3; i++) {
        fogNdc[i] = (vertices[i]->clipW > 0.0f) ? (vertices[i]->clipZ / vertices[i]->clipW) : 0.0f;
        force |= (vertices[i]->clipW <= 0.0f) || (vertices[i]->clipCode != 0);
        if ((ctx->textureUploadWidth != 0) && (ctx->textureUploadHeight != 0)) {
            u[i] = psp_gfx_dl_normalize_s10_5_s(ctx, vertices[i]->s, ctx->textureUploadWidth,
                                                ctx->textureTileUls);
            v[i] = psp_gfx_dl_normalize_s10_5_t(ctx, vertices[i]->t, ctx->textureUploadHeight,
                                                ctx->textureTileUlt);
        }
    }
#if PSP_ORIGINAL_FOG
    psp_gfx_dl_trace_fog_interpolation_if_needed(ctx, pretransformed, vertices);
#endif
    if (!psp_gfx_dl_trace_state(ctx, "tri", cmd, depth, force, fog, fogStart, fogEnd)) {
        return;
    }
    if (fog) {
        psp_gfx_dl_trace_fog_curve(ctx,
                                   psp_gfx_dl_vertex_fog_projection(ctx, vertices[0]),
                                   fogStart, fogEnd);
    }

    snprintf(line, sizeof(line),
             "[rdp-trace-geom] task=%lu draw=%lu indices=%u,%u,%u "
             "clip0=%.3f,%.3f,%.3f,%.3f/%02lx clip1=%.3f,%.3f,%.3f,%.3f/%02lx "
             "clip2=%.3f,%.3f,%.3f,%.3f/%02lx st=%d,%d;%d,%d;%d,%d uv=%.4f,%.4f;%.4f,%.4f;%.4f,%.4f",
             (unsigned long) ctx->taskIndex, (unsigned long) ctx->traceDrawIndex, a, b, c,
             vertices[0]->clipX, vertices[0]->clipY, vertices[0]->clipZ, vertices[0]->clipW,
             (unsigned long) vertices[0]->clipCode,
             vertices[1]->clipX, vertices[1]->clipY, vertices[1]->clipZ, vertices[1]->clipW,
             (unsigned long) vertices[1]->clipCode,
             vertices[2]->clipX, vertices[2]->clipY, vertices[2]->clipZ, vertices[2]->clipW,
             (unsigned long) vertices[2]->clipCode,
             vertices[0]->s, vertices[0]->t, vertices[1]->s, vertices[1]->t, vertices[2]->s, vertices[2]->t,
             u[0], v[0], u[1], v[1], u[2], v[2]);
    PspPlatform_LogLine(line);

    snprintf(line, sizeof(line),
             "[rdp-trace-fog] task=%lu draw=%lu rspFog=%d rdpFog=%d mul=%d offset=%d "
             "zOverW=%.6f,%.6f,%.6f fogAlpha=%u,%u,%u",
             (unsigned long) ctx->taskIndex, (unsigned long) ctx->traceDrawIndex,
             (ctx->geometryMode & G_FOG) != 0, rdpFog, ctx->fogMul, ctx->fogOffset,
             fogNdc[0], fogNdc[1], fogNdc[2], (unsigned int) vertices[0]->state.fields.fogAlpha,
             (unsigned int) vertices[1]->state.fields.fogAlpha,
             (unsigned int) vertices[2]->state.fields.fogAlpha);
    PspPlatform_LogLine(line);
}

static void psp_gfx_dl_trace_rectangle(PspGfxDlContext* ctx, const Gfx* cmd, u32 depth, int textured) {
    float x0;
    float y0;
    float x1;
    float y1;
    float area;
    char line[256];

    if (!ctx->traceActive) {
        return;
    }
    ctx->traceDrawIndex++;
    if (textured) {
        x0 = (float) ((cmd->words.w1 >> 12) & 0xFFF) * 0.25f;
        y0 = (float) (cmd->words.w1 & 0xFFF) * 0.25f;
        x1 = (float) ((cmd->words.w0 >> 12) & 0xFFF) * 0.25f;
        y1 = (float) (cmd->words.w0 & 0xFFF) * 0.25f;
    } else {
        x0 = (float) ((cmd->words.w1 >> 14) & 0x3FF);
        y0 = (float) ((cmd->words.w1 >> 2) & 0x3FF);
        x1 = (float) (((cmd->words.w0 >> 14) & 0x3FF) + 1U);
        y1 = (float) (((cmd->words.w0 >> 2) & 0x3FF) + 1U);
    }
    area = (x1 - x0) * (y1 - y0);
    if (!psp_gfx_dl_trace_state(ctx, textured ? "texrect" : "fillrect", cmd, depth,
                                area >= ((float) SCREEN_WIDTH * (float) SCREEN_HEIGHT * 0.5f),
                                0, 0.0f, 0.0f)) {
        return;
    }
    snprintf(line, sizeof(line),
             "[rdp-trace-rect] task=%lu draw=%lu textured=%d xy=%.2f,%.2f..%.2f,%.2f area=%.2f fill=%08lx",
             (unsigned long) ctx->taskIndex, (unsigned long) ctx->traceDrawIndex, textured,
             x0, y0, x1, y1, area, (unsigned long) ctx->fillColor);
    PspPlatform_LogLine(line);
}
#endif

#if PROFILE_TRIVIAL_REJECTS
static PspProfileTriOutcome psp_gfx_dl_classify_triangle_outcome(PspGfxDlContext* ctx, u8 a, u8 b, u8 c) {
    const PspGfxDlVertex* va;
    const PspGfxDlVertex* vb;
    const PspGfxDlVertex* vc;
    u8 sharedClipCode;
    u8 combinedClipCode;

#if PSP_GFX_BACKEND_GU
    if (__builtin_expect(sPspGfxDlDeferredSlotsActive, 0)) {
        psp_gfx_dl_deferred_check_tri(ctx, a, b, c);
    }
#endif
    if (!psp_gfx_dl_vertex_is_valid(ctx, a) || !psp_gfx_dl_vertex_is_valid(ctx, b) ||
        !psp_gfx_dl_vertex_is_valid(ctx, c)) {
        return PSP_PROFILE_TRI_OUTCOME_INVALID;
    }

    va = &ctx->vertices[a];
    vb = &ctx->vertices[b];
    vc = &ctx->vertices[c];
    sharedClipCode = va->clipCode & vb->clipCode & vc->clipCode;
    if (sharedClipCode != 0) {
        return PSP_PROFILE_TRI_OUTCOME_TRIVIAL_REJECT;
    }
    combinedClipCode = va->clipCode | vb->clipCode | vc->clipCode;
    return (combinedClipCode != 0) ? PSP_PROFILE_TRI_OUTCOME_PARTIAL_CLIP : PSP_PROFILE_TRI_OUTCOME_DIRECT;
}

static void psp_gfx_dl_trivial_reject_scope_clear_for_task(PspGfxDlContext* ctx) {
    if (ctx->trivialRejectDiagnosticActive) {
        ctx->trivialRejectDiagnosticActive = 0;
        PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_SCOPE_LEAKS, 1);
        PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_SCOPE_ENDS, 1);
    }
}
#endif

static void psp_gfx_dl_build_clip_vertex(PspGfxDlContext* ctx, const PspGfxDlVertex* src,
                                         PspGfxDlClipVertex* dst) {
    dst->x = src->clipX;
    dst->y = src->clipY;
    dst->z = src->clipZ;
    dst->w = src->clipW;
    dst->viewX = src->viewX;
    dst->viewY = src->viewY;
    dst->viewZ = src->viewZ;
    dst->viewW = src->viewW;
    if ((ctx->combineMode == PSP_GFX_DL_COMBINE_PRIMITIVE) ||
        (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA) ||
        ((ctx->geometryMode & G_SHADE) == 0)) {
        dst->r = (float) ctx->primitiveR / 255.0f;
        dst->g = (float) ctx->primitiveG / 255.0f;
        dst->b = (float) ctx->primitiveB / 255.0f;
        dst->a = (float) ctx->primitiveA / 255.0f;
    } else if (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA) {
        dst->r = ((float) src->r * (float) ctx->primitiveR) / (255.0f * 255.0f);
        dst->g = ((float) src->g * (float) ctx->primitiveG) / (255.0f * 255.0f);
        dst->b = ((float) src->b * (float) ctx->primitiveB) / (255.0f * 255.0f);
        dst->a = (float) ctx->primitiveA / 255.0f;
    } else if (ctx->combineMode == PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND) {
        if (psp_gfx_dl_baked_env_blend_texture_enabled(ctx)) {
            dst->r = 1.0f;
            dst->g = 1.0f;
            dst->b = 1.0f;
        } else {
            dst->r = (float) ctx->environmentR / 255.0f;
            dst->g = (float) ctx->environmentG / 255.0f;
            dst->b = (float) ctx->environmentB / 255.0f;
        }
        dst->a = (float) ctx->primitiveA / 255.0f;
    } else if ((ctx->combineMode == PSP_GFX_DL_COMBINE_DECAL_RGB) ||
               (ctx->combineMode == PSP_GFX_DL_COMBINE_DECAL_RGBA)) {
        dst->r = 1.0f;
        dst->g = 1.0f;
        dst->b = 1.0f;
        dst->a = (float) src->a / 255.0f;
    } else if (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA) {
        dst->r = (float) src->r / 255.0f;
        dst->g = (float) src->g / 255.0f;
        dst->b = (float) src->b / 255.0f;
        dst->a = 1.0f;
    } else {
        dst->r = (float) src->r / 255.0f;
        dst->g = (float) src->g / 255.0f;
        dst->b = (float) src->b / 255.0f;
        dst->a = (float) src->a / 255.0f;
    }
    if ((ctx->textureUploadWidth != 0) && (ctx->textureUploadHeight != 0)) {
        dst->u = psp_gfx_dl_normalize_s10_5_s(ctx, src->s, ctx->textureUploadWidth, ctx->textureTileUls);
        dst->v = psp_gfx_dl_normalize_s10_5_t(ctx, src->t, ctx->textureUploadHeight, ctx->textureTileUlt);
    } else {
        dst->u = 0.0f;
        dst->v = 0.0f;
    }
    dst->generated = 0;
#if PSP_ORIGINAL_FOG
    dst->fogAlpha = src->state.fields.fogAlpha;
    dst->reserved = 0;
#endif
}

static void psp_gfx_dl_emit_clip_vertex(PspGfxDlContext* ctx, const PspGfxDlClipVertex* src) {
    PspGfxVertex* dst;
    float r;
    float g;
    float b;
    float a;

    if (ctx->batchCount >= PSP_GFX_DL_BATCH_CAP) {
        if (sPspGfxDlPoolCurrent >= 0) {
            psp_gfx_dl_pool_rotate_full(ctx);
        } else
        psp_gfx_dl_flush_reason(ctx, PSP_PROFILE_FLUSH_BUFFER_FULL);
    }

    dst = &PSP_GFX_DL_BATCH[ctx->batchCount];
#if PSP_ORIGINAL_FOG
    PSP_GFX_DL_BATCH_FOG_ALPHA[ctx->batchCount] = src->fogAlpha;
#endif
    ctx->batchCount++;
    psp_gfx_dl_mark_batch_component(ctx);

    if (ctx->batchPretransformed) {
        float inverseW = 1.0f / src->w;

        dst->x = src->x * inverseW;
        dst->y = src->y * inverseW;
        dst->z = src->z * inverseW;
    } else {
        dst->x = src->viewX;
        dst->y = src->viewY;
        dst->z = src->viewZ;
    }
    psp_gfx_dl_apply_depth_bias(ctx, &dst->z);
    r = src->r;
    g = src->g;
    b = src->b;
    a = src->a;

    if (ctx->batchPremultiplied) {
        r *= a;
        g *= a;
        b *= a;
    }

    dst->color = psp_gfx_dl_pack_rgba(r, g, b, a);
    dst->u = src->u;
    dst->v = src->v;
}

static void psp_gfx_dl_count_fog_depth_vertex(PspGfxDlContext* ctx, const PspGfxDlVertex* vertex,
                                              float fogStart, float fogEnd) {
    float fogDepth = -vertex->viewZ;

    if (vertex->viewW != 0.0f) {
        fogDepth /= vertex->viewW;
    }
    if (!ctx->hasFogDepthRange) {
        ctx->hasFogDepthRange = 1;
        ctx->fogRangeStart = fogStart;
        ctx->fogRangeEnd = fogEnd;
        ctx->fogDepthMin = fogDepth;
        ctx->fogDepthMax = fogDepth;
    } else {
        if (fogDepth < ctx->fogDepthMin) {
            ctx->fogDepthMin = fogDepth;
        }
        if (fogDepth > ctx->fogDepthMax) {
            ctx->fogDepthMax = fogDepth;
        }
    }
}

static void psp_gfx_dl_count_fog_triangle_stats(PspGfxDlContext* ctx, const PspGfxDlVertex* a,
                                                const PspGfxDlVertex* b, const PspGfxDlVertex* c,
                                                float fogStart, float fogEnd) {
    ctx->stats.fogTriangleCount++;
    psp_gfx_dl_count_fog_depth_vertex(ctx, a, fogStart, fogEnd);
    psp_gfx_dl_count_fog_depth_vertex(ctx, b, fogStart, fogEnd);
    psp_gfx_dl_count_fog_depth_vertex(ctx, c, fogStart, fogEnd);
}

static void psp_gfx_dl_vertex_color_u8(PspGfxDlContext* ctx, const PspGfxDlVertex* src, u32* r, u32* g, u32* b,
                                       u32* a) {
    if ((ctx->combineMode == PSP_GFX_DL_COMBINE_PRIMITIVE) ||
        (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA) ||
        ((ctx->geometryMode & G_SHADE) == 0)) {
        *r = ctx->primitiveR;
        *g = ctx->primitiveG;
        *b = ctx->primitiveB;
        *a = ctx->primitiveA;
    } else if (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA) {
        if ((ctx->primitiveR & ctx->primitiveG & ctx->primitiveB) == 255U) {
            *r = src->r;
            *g = src->g;
            *b = src->b;
        } else {
            *r = (src->r * ctx->primitiveR) / 255U;
            *g = (src->g * ctx->primitiveG) / 255U;
            *b = (src->b * ctx->primitiveB) / 255U;
        }
        *a = ctx->primitiveA;
    } else if (ctx->combineMode == PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND) {
        if (psp_gfx_dl_baked_env_blend_texture_enabled(ctx)) {
            *r = *g = *b = 255;
        } else {
            *r = ctx->environmentR;
            *g = ctx->environmentG;
            *b = ctx->environmentB;
        }
        *a = ctx->primitiveA;
    } else if ((ctx->combineMode == PSP_GFX_DL_COMBINE_DECAL_RGB) ||
               (ctx->combineMode == PSP_GFX_DL_COMBINE_DECAL_RGBA)) {
        *r = 255;
        *g = 255;
        *b = 255;
        *a = src->a;
    } else if (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA) {
        *r = src->r;
        *g = src->g;
        *b = src->b;
        *a = 255;
    } else {
        *r = src->r;
        *g = src->g;
        *b = src->b;
        *a = src->a;
    }
}

static void __attribute__((noinline))
psp_gfx_dl_build_direct_pair_colors(PspGfxDlContext* ctx, const PspGfxDlVertex* const vertices[6],
                                    PspGfxVertex* dst) {
    u32 i;

    if ((ctx->combineMode == PSP_GFX_DL_COMBINE_PRIMITIVE) ||
        (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA) ||
        ((ctx->geometryMode & G_SHADE) == 0)) {
        u32 color = psp_gfx_dl_pack_rgba_u8(ctx->primitiveR, ctx->primitiveG, ctx->primitiveB,
                                            ctx->primitiveA, ctx->batchPremultiplied);

        for (i = 0; i < 6; i++) {
            dst[i].color = color;
        }
    } else if (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA) {
        if ((ctx->primitiveR & ctx->primitiveG & ctx->primitiveB) == 255U) {
            for (i = 0; i < 6; i++) {
                const PspGfxDlVertex* src = vertices[i];

                dst[i].color = psp_gfx_dl_pack_rgba_u8(src->r, src->g, src->b, ctx->primitiveA,
                                                       ctx->batchPremultiplied);
            }
        } else {
            for (i = 0; i < 6; i++) {
                const PspGfxDlVertex* src = vertices[i];
                u32 r = (src->r * ctx->primitiveR) / 255U;
                u32 g = (src->g * ctx->primitiveG) / 255U;
                u32 b = (src->b * ctx->primitiveB) / 255U;

                dst[i].color = psp_gfx_dl_pack_rgba_u8(r, g, b, ctx->primitiveA, ctx->batchPremultiplied);
            }
        }
    } else if (ctx->combineMode == PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND) {
        u32 r = ctx->environmentR;
        u32 g = ctx->environmentG;
        u32 b = ctx->environmentB;
        u32 color;

        if (psp_gfx_dl_baked_env_blend_texture_enabled(ctx)) {
            r = g = b = 255;
        }
        color = psp_gfx_dl_pack_rgba_u8(r, g, b, ctx->primitiveA, ctx->batchPremultiplied);

        for (i = 0; i < 6; i++) {
            dst[i].color = color;
        }
    } else if ((ctx->combineMode == PSP_GFX_DL_COMBINE_DECAL_RGB) ||
               (ctx->combineMode == PSP_GFX_DL_COMBINE_DECAL_RGBA)) {
        for (i = 0; i < 6; i++) {
            dst[i].color = psp_gfx_dl_pack_rgba_u8(255, 255, 255, vertices[i]->a,
                                                   ctx->batchPremultiplied);
        }
    } else if (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA) {
        for (i = 0; i < 6; i++) {
            const PspGfxDlVertex* src = vertices[i];

            dst[i].color = psp_gfx_dl_pack_rgba_u8(src->r, src->g, src->b, 255, ctx->batchPremultiplied);
        }
    } else {
        for (i = 0; i < 6; i++) {
            const PspGfxDlVertex* src = vertices[i];

            dst[i].color = psp_gfx_dl_pack_rgba_u8(src->r, src->g, src->b, src->a,
                                                   ctx->batchPremultiplied);
        }
    }
}

static void psp_gfx_dl_build_direct_triangle_colors(PspGfxDlContext* ctx,
                                                    const PspGfxDlVertex* const vertices[3],
                                                    PspGfxVertex* dst) {
    u32 i;

    for (i = 0; i < 3; i++) {
        u32 r;
        u32 g;
        u32 b;
        u32 a;

        psp_gfx_dl_vertex_color_u8(ctx, vertices[i], &r, &g, &b, &a);
        dst[i].color = psp_gfx_dl_pack_rgba_u8(r, g, b, a, ctx->batchPremultiplied);
    }
}

static void psp_gfx_dl_emit_direct_vertex(PspGfxDlContext* ctx, const PspGfxDlVertex* src) {
    PspGfxVertex* dst;
    u32 r;
    u32 g;
    u32 b;
    u32 a;

    if (ctx->batchCount >= PSP_GFX_DL_BATCH_CAP) {
        if (sPspGfxDlPoolCurrent >= 0) {
            psp_gfx_dl_pool_rotate_full(ctx);
        } else
        psp_gfx_dl_flush_reason(ctx, PSP_PROFILE_FLUSH_BUFFER_FULL);
    }

    dst = &PSP_GFX_DL_BATCH[ctx->batchCount];
#if PSP_ORIGINAL_FOG
    PSP_GFX_DL_BATCH_FOG_ALPHA[ctx->batchCount] = src->state.fields.fogAlpha;
#endif
    ctx->batchCount++;
    psp_gfx_dl_mark_batch_component(ctx);

    float x;
    float y;
    float z;

    if (ctx->batchPretransformed) {
        float inverseW = 1.0f / src->clipW;

        x = src->clipX * inverseW;
        y = src->clipY * inverseW;
        z = src->clipZ * inverseW;
    } else {
        x = src->viewX;
        y = src->viewY;
        z = src->viewZ;
    }
    psp_gfx_dl_apply_depth_bias(ctx, &z);
    psp_gfx_dl_vertex_color_u8(ctx, src, &r, &g, &b, &a);
    // Write fields in ascending address order for uncached GU burst combining
    dst->u = (float) src->s * ctx->textureUvMulS + ctx->textureUvAddS;
    dst->v = (float) src->t * ctx->textureUvMulT + ctx->textureUvAddT;
    dst->color = psp_gfx_dl_pack_rgba_u8(r, g, b, a, ctx->batchPremultiplied);
    dst->x = x;
    dst->y = y;
    dst->z = z;
}

static void psp_gfx_dl_emit_direct_triangle(PspGfxDlContext* ctx, const PspGfxDlVertex* a,
                                            const PspGfxDlVertex* b, const PspGfxDlVertex* c) {
    PspHwCounterProfile_InnerScopeBegin(PSP_HW_SCOPE_BATCH);
    psp_gfx_dl_update_texture_uv_coefficients(ctx);
    psp_gfx_dl_emit_direct_vertex(ctx, a);
    psp_gfx_dl_emit_direct_vertex(ctx, b);
    psp_gfx_dl_emit_direct_vertex(ctx, c);
    PspHwCounterProfile_InnerScopeEnd(PSP_HW_SCOPE_BATCH);
}

static int psp_gfx_dl_triangle_pretransformed(const PspGfxDlContext* ctx, const PspGfxDlVertex* a,
                                              const PspGfxDlVertex* b, const PspGfxDlVertex* c) {
    return !ctx->hasProjection || (a->projectionSerial == 0) ||
           (a->projectionSerial != b->projectionSerial) ||
           (a->projectionSerial != c->projectionSerial);
}

#if PSP_GFX_DL_HOT_STATS
static void psp_gfx_dl_count_tri2_pair_triangle_stats(PspGfxDlContext* ctx, const PspGfxDlVertex* a,
                                                      const PspGfxDlVertex* b, const PspGfxDlVertex* c) {
    float area;

    if ((a->clipW < 0.0f) && (b->clipW < 0.0f) && (c->clipW < 0.0f)) {
        ctx->stats.behindEyeTriangleCount++;
    } else if ((a->clipW < 0.0f) || (b->clipW < 0.0f) || (c->clipW < 0.0f)) {
        ctx->stats.eyePlaneCrossingTriangleCount++;
    }
    area = ((b->x - a->x) * (c->y - a->y)) - ((b->y - a->y) * (c->x - a->x));
    if ((area > -0.000001f) && (area < 0.000001f)) {
        ctx->stats.degenerateTriangleCount++;
    }
}

static void psp_gfx_dl_count_tri2_pair_fog_stats(PspGfxDlContext* ctx, const PspGfxDlVertex* const vertices[6]) {
    u32 i;

    ctx->stats.fogTriangleCount += 2;
    for (i = 0; i < 6; i++) {
        psp_gfx_dl_count_fog_depth_vertex(ctx, vertices[i], ctx->batchFogStart, ctx->batchFogEnd);
    }
}
#endif

static int psp_gfx_dl_culls_area(u32 geometryMode, float area);

static int psp_gfx_dl_try_emit_tri2_direct_pair(PspGfxDlContext* ctx, u8 a0, u8 b0, u8 c0,
                                                u8 a1, u8 b1, u8 c1, u32* triangleProjectionSerial) {
    const PspGfxDlVertex* va0;
    const PspGfxDlVertex* vb0;
    const PspGfxDlVertex* vc0;
    const PspGfxDlVertex* va1;
    const PspGfxDlVertex* vb1;
    const PspGfxDlVertex* vc1;
    const PspGfxDlVertex* vertices[6];
    const PspGfxDlVertex* const* emittedVertices;
    u8 combined0;
    u8 combined1;
    u8 shared0;
    u8 shared1;
    int pretransformed0;
    int pretransformed1;
    u32 texture;
    u32 bufferPreflush = 0;
    float area0;
    float area1;
    int cull0;
    int cull1;
    int mixedCull;
    u32 emittedVertexCount;

#if PSP_GFX_BACKEND_GU
    if (__builtin_expect(sPspGfxDlDeferredSlotsActive, 0)) {
        psp_gfx_dl_deferred_check_tri2(ctx, a0, b0, c0, a1, b1, c1);
    }
#endif
    if (!psp_gfx_dl_vertex_is_valid(ctx, a0) || !psp_gfx_dl_vertex_is_valid(ctx, b0) ||
        !psp_gfx_dl_vertex_is_valid(ctx, c0) || !psp_gfx_dl_vertex_is_valid(ctx, a1) ||
        !psp_gfx_dl_vertex_is_valid(ctx, b1) || !psp_gfx_dl_vertex_is_valid(ctx, c1)) {
        PspProfiler_CountTri2PairFastpath(0, 1, 0, 0, 0, 0, 0);
        return 0;
    }

    va0 = &ctx->vertices[a0];
    vb0 = &ctx->vertices[b0];
    vc0 = &ctx->vertices[c0];
    va1 = &ctx->vertices[a1];
    vb1 = &ctx->vertices[b1];
    vc1 = &ctx->vertices[c1];
    shared0 = va0->clipCode & vb0->clipCode & vc0->clipCode;
    shared1 = va1->clipCode & vb1->clipCode & vc1->clipCode;
    if ((shared0 != 0) && (shared1 != 0)) {
#if PSP_GFX_DL_HOT_STATS
        ctx->stats.sharedClipTriangleCount += 2;
        ctx->stats.clipRejectedTriangleCount += 2;
        ctx->stats.triangleCount += 2;
#endif
        PspProfiler_CountTriangleResult(0, 2, 0, 0, 0);
        PspProfiler_CountTri2DoubleTrivialFastReject();
        return 1;
    }
    combined0 = va0->clipCode | vb0->clipCode | vc0->clipCode;
    combined1 = va1->clipCode | vb1->clipCode | vc1->clipCode;
    if ((combined0 != 0) || (combined1 != 0)) {
        PspProfiler_CountTri2PairFastpath(0, 0, 1, 0, 0, 0, 0);
        return 0;
    }

    area0 = ((vb0->x - va0->x) * (vc0->y - va0->y)) - ((vb0->y - va0->y) * (vc0->x - va0->x));
    area1 = ((vb1->x - va1->x) * (vc1->y - va1->y)) - ((vb1->y - va1->y) * (vc1->x - va1->x));
    cull0 = psp_gfx_dl_culls_area(ctx->geometryMode, area0);
    cull1 = psp_gfx_dl_culls_area(ctx->geometryMode, area1);
    PspProfiler_CountTri2CullOutcome(1, !cull0 && !cull1, cull0 && !cull1, !cull0 && cull1,
                                     cull0 && cull1, 0);
    if (cull0 && cull1) {
#if PSP_GFX_DL_HOT_STATS
        ctx->stats.triangleCount += 2;
        psp_gfx_dl_count_tri2_pair_triangle_stats(ctx, va0, vb0, vc0);
        psp_gfx_dl_count_tri2_pair_triangle_stats(ctx, va1, vb1, vc1);
        if (psp_gfx_dl_triangle_pretransformed(ctx, va0, vb0, vc0)) {
            ctx->stats.pretransformedTriangleCount++;
        } else {
            ctx->stats.projectedTriangleCount++;
        }
        if (psp_gfx_dl_triangle_pretransformed(ctx, va1, vb1, vc1)) {
            ctx->stats.pretransformedTriangleCount++;
        } else {
            ctx->stats.projectedTriangleCount++;
        }
#endif
        PspProfiler_CountTriangleResult(0, 2, 0, 0, 0);
        return 1;
    }
    mixedCull = cull0 || cull1;

    pretransformed0 = psp_gfx_dl_triangle_pretransformed(ctx, va0, vb0, vc0);
    pretransformed1 = psp_gfx_dl_triangle_pretransformed(ctx, va1, vb1, vc1);
    if (pretransformed0 != pretransformed1) {
        PspProfiler_CountTri2CullMixedResult(0, mixedCull, 0, 0);
        PspProfiler_CountTri2PairFastpath(0, 0, 0, 1, 0, 0, 0);
        return 0;
    }
    if (!pretransformed0 && (va0->projectionSerial != va1->projectionSerial)) {
        PspProfiler_CountTri2CullMixedResult(0, mixedCull, 0, 0);
        PspProfiler_CountTri2PairFastpath(0, 0, 0, 1, 0, 0, 0);
        return 0;
    }
    if (ctx->textureEnabled && pretransformed0) {
        PspProfiler_CountTri2CullMixedResult(0, mixedCull, 0, 0);
        PspProfiler_CountTri2PairFastpath(0, 0, 0, 0, 1, 0, 0);
        return 0;
    }

    if (ctx->textureEnabled && !PspGfxTextureHandle_IsValid(ctx->texture)) {
        psp_gfx_dl_prepare_texture(ctx, psp_gfx_dl_premultiplied_blend_enabled(ctx));
    }
    vertices[0] = va0;
    vertices[1] = vb0;
    vertices[2] = vc0;
    vertices[3] = va1;
    vertices[4] = vb1;
    vertices[5] = vc1;
    emittedVertices = cull0 ? &vertices[3] : &vertices[0];
    emittedVertexCount = mixedCull ? 3 : 6;
    psp_gfx_dl_set_batch_sprites(ctx, 0);

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_BATCH_CONSTRUCTION);
#if PSP_GFX_DL_HOT_STATS
    if (pretransformed0) {
        ctx->stats.pretransformedTriangleCount += 2;
    } else {
        ctx->stats.projectedTriangleCount += 2;
    }
    psp_gfx_dl_count_tri2_pair_triangle_stats(ctx, va0, vb0, vc0);
    psp_gfx_dl_count_tri2_pair_triangle_stats(ctx, va1, vb1, vc1);
#endif

    // A projected triangle run keeps material and depth state until a fallback
    if (pretransformed0 || (*triangleProjectionSerial != va0->projectionSerial)) {
        texture = psp_gfx_dl_apply_effective_batch_state(ctx, emittedVertices[0], pretransformed0, vertices, 6);
        *triangleProjectionSerial = !pretransformed0 &&
                                    (ctx->effectiveMaterial.wrapS != PSP_GFX_WRAP_MIRROR) &&
                                    (ctx->effectiveMaterial.wrapT != PSP_GFX_WRAP_MIRROR)
                                        ? va0->projectionSerial : 0;
    } else {
        texture = PspGfxTextureHandle_IsValid(ctx->effectiveMaterial.texture);
        psp_gfx_dl_note_effective_batch_state(ctx, 0, 0, 0, 0,
                                              ctx->effectiveMaterial.wrapS, ctx->effectiveMaterial.wrapT);
    }
#if PROFILE_PHASES
    psp_gfx_dl_profile_mirror_texture(ctx, ctx->batchWrapS == PSP_GFX_WRAP_CLAMP,
                                      ctx->batchWrapT == PSP_GFX_WRAP_CLAMP, mixedCull ? 1 : 2);
#endif

#if PSP_GFX_DL_HOT_STATS
    if (ctx->batchDepthTest) {
        ctx->stats.depthTestTriangleCount += mixedCull ? 1 : 2;
    }
    if (ctx->batchDepthWrite) {
        ctx->stats.depthWriteTriangleCount += mixedCull ? 1 : 2;
    }
    if (ctx->batchFog) {
        if (mixedCull) {
            psp_gfx_dl_count_fog_triangle_stats(ctx, emittedVertices[0], emittedVertices[1], emittedVertices[2],
                                                ctx->batchFogStart, ctx->batchFogEnd);
        } else {
            psp_gfx_dl_count_tri2_pair_fog_stats(ctx, vertices);
        }
    }
#endif
    if (ctx->batchCount + emittedVertexCount > PSP_GFX_DL_BATCH_CAP) {
        bufferPreflush = 1;
        if (sPspGfxDlPoolCurrent >= 0) {
            psp_gfx_dl_pool_rotate_full(ctx);
        } else {
            psp_gfx_dl_flush_reason(ctx, PSP_PROFILE_FLUSH_BUFFER_FULL);
        }
    }
    PspHwCounterProfile_InnerScopeBegin(PSP_HW_SCOPE_BATCH);
    psp_gfx_dl_update_texture_uv_coefficients(ctx);
    {
        u32 colors[6];
        PspGfxVertex* dstBase = &PSP_GFX_DL_BATCH[ctx->batchCount];
        float uvMulS = ctx->textureUvMulS;
        float uvAddS = ctx->textureUvAddS;
        float uvMulT = ctx->textureUvMulT;
        float uvAddT = ctx->textureUvAddT;
        int pretransformed = ctx->batchPretransformed;
        int depthBias = ctx->batchDepthBias;
        u32 vi;

        if (mixedCull) {
            PspGfxVertex tmp[3];
            psp_gfx_dl_build_direct_triangle_colors(ctx, emittedVertices, tmp);
            colors[0] = tmp[0].color;
            colors[1] = tmp[1].color;
            colors[2] = tmp[2].color;
        } else {
            PspGfxVertex tmp[6];
            psp_gfx_dl_build_direct_pair_colors(ctx, vertices, tmp);
            colors[0] = tmp[0].color;
            colors[1] = tmp[1].color;
            colors[2] = tmp[2].color;
            colors[3] = tmp[3].color;
            colors[4] = tmp[4].color;
            colors[5] = tmp[5].color;
        }
        for (vi = 0; vi < emittedVertexCount; vi++) {
            const PspGfxDlVertex* src = emittedVertices[vi];
            PspGfxVertex* dst = &dstBase[vi];
            float x, y, z;

#if PSP_ORIGINAL_FOG
            PSP_GFX_DL_BATCH_FOG_ALPHA[ctx->batchCount + vi] = src->state.fields.fogAlpha;
#endif
            if (pretransformed) {
                float inverseW = 1.0f / src->clipW;
                x = src->clipX * inverseW;
                y = src->clipY * inverseW;
                z = src->clipZ * inverseW;
            } else {
                x = src->viewX;
                y = src->viewY;
                z = src->viewZ;
            }
            if (depthBias) {
                psp_gfx_dl_apply_depth_bias(ctx, &z);
            }
            dst->u = (float) src->s * uvMulS + uvAddS;
            dst->v = (float) src->t * uvMulT + uvAddT;
            dst->color = colors[vi];
            dst->x = x;
            dst->y = y;
            dst->z = z;
        }
        ctx->batchCount += emittedVertexCount;
        psp_gfx_dl_mark_batch_component(ctx);
    }
    PspHwCounterProfile_InnerScopeEnd(PSP_HW_SCOPE_BATCH);
    PspProfiler_CountTriangleResult(mixedCull ? 1 : 2, mixedCull ? 1 : 0, 0, 0, mixedCull ? 1 : 2);
#if PROFILE_HW_COUNTERS
    if (ctx->waterTile != 0) {
        ctx->waterEmittedTriangles += mixedCull ? 1 : 2;
    }
#endif
    PspProfiler_CountTrianglePath(mixedCull ? 1 : 2, 0, 0, 0, emittedVertexCount);
    if (mixedCull) {
        PspProfiler_CountTri2CullMixedResult(1, 0, emittedVertexCount, bufferPreflush);
    } else {
        PspProfiler_CountTri2PairFastpath(1, 0, 0, 0, 0, bufferPreflush, 0);
    }
    (void) bufferPreflush;
#if PSP_RENDERER_DIAGNOSTICS
    psp_gfx_dl_material_corpus_add_triangles(mixedCull ? 1 : 2);
#endif
#if PSP_GFX_DL_HOT_STATS
    ctx->stats.triangleCount += 2;
    if (texture != 0) {
        ctx->stats.texturedTriangleCount += mixedCull ? 1 : 2;
        if (ctx->batchAlphaTest) {
            ctx->stats.alphaTestTriangleCount += mixedCull ? 1 : 2;
        }
        if (ctx->batchBlend) {
            ctx->stats.blendTriangleCount += mixedCull ? 1 : 2;
        }
    }
#else
    (void) texture;
#endif
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_BATCH_CONSTRUCTION);
    return 1;
}

static float psp_gfx_dl_clip_distance(const PspGfxDlClipVertex* vertex, u32 plane) {
    switch (plane) {
        case 0:
            return vertex->x + vertex->w;
        case 1:
            return vertex->w - vertex->x;
        case 2:
            return vertex->y + vertex->w;
        case 3:
            return vertex->w - vertex->y;
        case 4:
            return vertex->z + vertex->w;
        default:
            return vertex->w - vertex->z;
    }
}

static void psp_gfx_dl_interpolate_clip_vertex(PspGfxDlClipVertex* out, const PspGfxDlClipVertex* from,
                                               const PspGfxDlClipVertex* to, float t) {
    out->x = from->x + ((to->x - from->x) * t);
    out->y = from->y + ((to->y - from->y) * t);
    out->z = from->z + ((to->z - from->z) * t);
    out->w = from->w + ((to->w - from->w) * t);
    out->viewX = from->viewX + ((to->viewX - from->viewX) * t);
    out->viewY = from->viewY + ((to->viewY - from->viewY) * t);
    out->viewZ = from->viewZ + ((to->viewZ - from->viewZ) * t);
    out->viewW = from->viewW + ((to->viewW - from->viewW) * t);
    out->r = from->r + ((to->r - from->r) * t);
    out->g = from->g + ((to->g - from->g) * t);
    out->b = from->b + ((to->b - from->b) * t);
    out->a = from->a + ((to->a - from->a) * t);
    out->u = from->u + ((to->u - from->u) * t);
    out->v = from->v + ((to->v - from->v) * t);
    out->generated = 1;
#if PSP_ORIGINAL_FOG
    out->fogAlpha = n64psp_fog_alpha_lerp(from->fogAlpha, to->fogAlpha, t);
    out->reserved = 0;
#endif
}

static float psp_gfx_dl_triangle_w_ratio(const PspGfxDlClipVertex* a, const PspGfxDlClipVertex* b,
                                         const PspGfxDlClipVertex* c) {
    float minW = a->w;
    float maxW = a->w;

    if (b->w < minW) {
        minW = b->w;
    }
    if (c->w < minW) {
        minW = c->w;
    }
    if (b->w > maxW) {
        maxW = b->w;
    }
    if (c->w > maxW) {
        maxW = c->w;
    }
    if (minW <= 0.0f) {
        return 1.0f;
    }
    return maxW / minW;
}

static u32 psp_gfx_dl_emit_perspective_triangle(PspGfxDlContext* ctx, const PspGfxDlClipVertex* a,
                                                const PspGfxDlClipVertex* b, const PspGfxDlClipVertex* c,
                                                u32 depth) {
    const PspGfxDlClipVertex* low = a;
    const PspGfxDlClipVertex* high = a;
    PspGfxDlClipVertex midpoint;

    if ((depth >= PSP_GFX_DL_PERSPECTIVE_MAX_DEPTH) ||
        (psp_gfx_dl_triangle_w_ratio(a, b, c) <= PSP_GFX_DL_PERSPECTIVE_W_RATIO)) {
        psp_gfx_dl_emit_clip_vertex(ctx, a);
        psp_gfx_dl_emit_clip_vertex(ctx, b);
        psp_gfx_dl_emit_clip_vertex(ctx, c);
        ctx->stats.perspectiveTriangleCount++;
        return 1;
    }

    if (b->w < low->w) {
        low = b;
    }
    if (c->w < low->w) {
        low = c;
    }
    if (b->w > high->w) {
        high = b;
    }
    if (c->w > high->w) {
        high = c;
    }
    psp_gfx_dl_interpolate_clip_vertex(&midpoint, low, high, 0.5f);
    ctx->stats.perspectiveSplitCount++;

    if ((low == a) && (high == b)) {
        return psp_gfx_dl_emit_perspective_triangle(ctx, a, &midpoint, c, depth + 1) +
               psp_gfx_dl_emit_perspective_triangle(ctx, &midpoint, b, c, depth + 1);
    }
    if ((low == b) && (high == a)) {
        return psp_gfx_dl_emit_perspective_triangle(ctx, a, &midpoint, c, depth + 1) +
               psp_gfx_dl_emit_perspective_triangle(ctx, &midpoint, b, c, depth + 1);
    }
    if ((low == b) && (high == c)) {
        return psp_gfx_dl_emit_perspective_triangle(ctx, a, b, &midpoint, depth + 1) +
               psp_gfx_dl_emit_perspective_triangle(ctx, a, &midpoint, c, depth + 1);
    }
    if ((low == c) && (high == b)) {
        return psp_gfx_dl_emit_perspective_triangle(ctx, a, b, &midpoint, depth + 1) +
               psp_gfx_dl_emit_perspective_triangle(ctx, a, &midpoint, c, depth + 1);
    }
    return psp_gfx_dl_emit_perspective_triangle(ctx, a, b, &midpoint, depth + 1) +
           psp_gfx_dl_emit_perspective_triangle(ctx, &midpoint, b, c, depth + 1);
}

static u32 psp_gfx_dl_emit_textured_triangle(PspGfxDlContext* ctx, const PspGfxDlClipVertex* a,
                                             const PspGfxDlClipVertex* b, const PspGfxDlClipVertex* c) {
    u32 emitted;

    PspHwCounterProfile_InnerScopeBegin(PSP_HW_SCOPE_BATCH);
    if (ctx->batchPretransformed) {
        emitted = psp_gfx_dl_emit_perspective_triangle(ctx, a, b, c, 0);
    } else {
        psp_gfx_dl_emit_clip_vertex(ctx, a);
        psp_gfx_dl_emit_clip_vertex(ctx, b);
        psp_gfx_dl_emit_clip_vertex(ctx, c);
        ctx->stats.perspectiveTriangleCount++;
        emitted = 1;
    }
    PspHwCounterProfile_InnerScopeEnd(PSP_HW_SCOPE_BATCH);
    return emitted;
}

static u32 psp_gfx_dl_clip_polygon_plane(const PspGfxDlClipVertex* input, u32 inputCount,
                                         PspGfxDlClipVertex* output, u32 plane) {
    const PspGfxDlClipVertex* previous;
    float previousDistance;
    int previousInside;
    u32 outputCount = 0;
    u32 i;

    if (inputCount == 0) {
        return 0;
    }

    previous = &input[inputCount - 1];
    previousDistance = psp_gfx_dl_clip_distance(previous, plane);
    previousInside = previousDistance >= 0.0f;
    for (i = 0; i < inputCount; i++) {
        const PspGfxDlClipVertex* current = &input[i];
        float currentDistance = psp_gfx_dl_clip_distance(current, plane);
        int currentInside = currentDistance >= 0.0f;

        if (currentInside != previousInside) {
            float denominator = previousDistance - currentDistance;
            float t = (denominator != 0.0f) ? (previousDistance / denominator) : 0.0f;

            if (outputCount < PSP_GFX_DL_MAX_CLIP_VERTICES) {
                psp_gfx_dl_interpolate_clip_vertex(&output[outputCount++], previous, current, t);
            }
        }
        if (currentInside && (outputCount < PSP_GFX_DL_MAX_CLIP_VERTICES)) {
            output[outputCount++] = *current;
        }

        previous = current;
        previousDistance = currentDistance;
        previousInside = currentInside;
    }
    return outputCount;
}

static int psp_gfx_dl_culls_area(u32 geometryMode, float area) {
    u32 cullMode = geometryMode & G_CULL_BOTH;

    if (cullMode == G_CULL_BOTH) {
        return 1;
    }
    if (area > 0.000001f) {
        return (cullMode & G_CULL_FRONT) != 0;
    }
    if (area < -0.000001f) {
        return (cullMode & G_CULL_BACK) != 0;
    }
    return 0;
}

static u32 psp_gfx_dl_emit_clipped_triangle(PspGfxDlContext* ctx, const PspGfxDlVertex* a,
                                            const PspGfxDlVertex* b, const PspGfxDlVertex* c, int textured) {
    PspGfxDlClipVertex buffers[2][PSP_GFX_DL_MAX_CLIP_VERTICES];
    PspGfxDlClipVertex* input = buffers[0];
    PspGfxDlClipVertex* output = buffers[1];
    PspGfxDlClipVertex* swap;
    u32 vertexCount = 3;
    u32 generatedCount = 0;
    u32 emittedCount = 0;
    u32 plane;
    u32 i;
    u32 cullMode = ctx->geometryMode & G_CULL_BOTH;
    float ax = 0.0f;
    float ay = 0.0f;
    float bx = 0.0f;
    float by = 0.0f;
    u32 combinedClipCode = a->clipCode | b->clipCode | c->clipCode;

    PspHwCounterProfile_InnerScopeBegin(PSP_HW_SCOPE_CLIPPING);
    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_CLIPPING);
    psp_gfx_dl_build_clip_vertex(ctx, a, &input[0]);
    psp_gfx_dl_build_clip_vertex(ctx, b, &input[1]);
    psp_gfx_dl_build_clip_vertex(ctx, c, &input[2]);
    for (plane = 0; plane < PSP_GFX_DL_CLIP_PLANES; plane++) {
        if ((combinedClipCode & (1U << plane)) == 0) {
            continue;
        }
        vertexCount = psp_gfx_dl_clip_polygon_plane(input, vertexCount, output, plane);
        if (vertexCount < 3) {
            PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_CLIPPING);
            PspHwCounterProfile_InnerScopeEnd(PSP_HW_SCOPE_CLIPPING);
            return 0;
        }
        swap = input;
        input = output;
        output = swap;
    }

    if (vertexCount > ctx->stats.clipMaxPolygonVertexCount) {
        ctx->stats.clipMaxPolygonVertexCount = vertexCount;
    }
    for (i = 0; i < vertexCount; i++) {
        generatedCount += input[i].generated != 0;
    }
    ctx->stats.clipGeneratedVertexCount += generatedCount;
#if PSP_LOG_ENABLED || PSP_RENDERER_DIAGNOSTICS
    if (textured) {
        float minW = input[0].w;
        float maxW = input[0].w;
        float minX = input[0].x / input[0].w;
        float maxX = minX;
        float minY = input[0].y / input[0].w;
        float maxY = minY;
        float minZ = input[0].z / input[0].w;
        float maxZ = minZ;
        float minU = input[0].u;
        float maxU = minU;
        float minV = input[0].v;
        float maxV = minV;

        for (i = 0; i < vertexCount; i++) {
            float ndcX = input[i].x / input[i].w;
            float ndcY = input[i].y / input[i].w;
            float ndcZ = input[i].z / input[i].w;

            if (input[i].w < minW) {
                minW = input[i].w;
            }
            if (input[i].w > maxW) {
                maxW = input[i].w;
            }
            if (ndcX < minX) {
                minX = ndcX;
            }
            if (ndcX > maxX) {
                maxX = ndcX;
            }
            if (ndcY < minY) {
                minY = ndcY;
            }
            if (ndcY > maxY) {
                maxY = ndcY;
            }
            if (ndcZ < minZ) {
                minZ = ndcZ;
            }
            if (ndcZ > maxZ) {
                maxZ = ndcZ;
            }
            if (input[i].u < minU) {
                minU = input[i].u;
            }
            if (input[i].u > maxU) {
                maxU = input[i].u;
            }
            if (input[i].v < minV) {
                minV = input[i].v;
            }
            if (input[i].v > maxV) {
                maxV = input[i].v;
            }
        }
        if (minW > 0.0f) {
            float wRatio = maxW / minW;

            if (wRatio > ctx->clipLargestWRatio) {
                ctx->clipLargestWRatio = wRatio;
            }
        }
        if (!ctx->hasClipSample) {
            ctx->hasClipSample = 1;
            ctx->clipSampleVertexCount = vertexCount;
            ctx->clipSampleGeneratedCount = generatedCount;
            ctx->clipSampleMinW = minW;
            ctx->clipSampleMaxW = maxW;
            ctx->clipSampleMinX = minX;
            ctx->clipSampleMaxX = maxX;
            ctx->clipSampleMinY = minY;
            ctx->clipSampleMaxY = maxY;
            ctx->clipSampleMinZ = minZ;
            ctx->clipSampleMaxZ = maxZ;
            ctx->clipSampleMinU = minU;
            ctx->clipSampleMaxU = maxU;
            ctx->clipSampleMinV = minV;
            ctx->clipSampleMaxV = maxV;
        }
    }
#endif

    PspHwCounterProfile_InnerScopeEnd(PSP_HW_SCOPE_CLIPPING);
    if (!textured) {
        PspHwCounterProfile_InnerScopeBegin(PSP_HW_SCOPE_BATCH);
    }
    if (cullMode != 0) {
        ax = input[0].x / input[0].w;
        ay = input[0].y / input[0].w;
        bx = input[1].x / input[1].w;
        by = input[1].y / input[1].w;
    }
    for (i = 1; i + 1 < vertexCount; i++) {
        if (cullMode != 0) {
            float cx = input[i + 1].x / input[i + 1].w;
            float cy = input[i + 1].y / input[i + 1].w;
            float area = ((bx - ax) * (cy - ay)) - ((by - ay) * (cx - ax));

            bx = cx;
            by = cy;
            if (psp_gfx_dl_culls_area(cullMode, area)) {
                continue;
            }
        }
        if (textured) {
            psp_gfx_dl_emit_textured_triangle(ctx, &input[0], &input[i], &input[i + 1]);
        } else {
            psp_gfx_dl_emit_clip_vertex(ctx, &input[0]);
            psp_gfx_dl_emit_clip_vertex(ctx, &input[i]);
            psp_gfx_dl_emit_clip_vertex(ctx, &input[i + 1]);
        }
        emittedCount++;
    }
    if (!textured) {
        PspHwCounterProfile_InnerScopeEnd(PSP_HW_SCOPE_BATCH);
    }
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_CLIPPING);
    return emittedCount;
}

static void psp_gfx_dl_emit_tri(PspGfxDlContext* ctx, u8 a, u8 b, u8 c) {
    const PspGfxDlVertex* va;
    const PspGfxDlVertex* vb;
    const PspGfxDlVertex* vc;
    const PspGfxDlVertex* vertices[3];
    float area;
    u8 combinedClipCode;
    u8 sharedClipCode;
    u32 emittedTriangles;
    u32 texture = 0;
    int pretransformed;

    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_BATCH_CONSTRUCTION);
#if PROFILE_TRIVIAL_REJECTS
    PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_GENERIC_TRI_INVOCATIONS, 1);
#endif
#if PSP_GFX_BACKEND_GU
    if (__builtin_expect(sPspGfxDlDeferredSlotsActive, 0)) {
        psp_gfx_dl_deferred_check_tri(ctx, a, b, c);
    }
#endif
    if (!psp_gfx_dl_vertex_is_valid(ctx, a) || !psp_gfx_dl_vertex_is_valid(ctx, b) ||
        !psp_gfx_dl_vertex_is_valid(ctx, c)) {
        ctx->stats.invalidTriangleCount++;
        PspProfiler_CountTriangleResult(0, 1, 0, 0, 0);
        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_BATCH_CONSTRUCTION);
        return;
    }


    va = &ctx->vertices[a];
    vb = &ctx->vertices[b];
    vc = &ctx->vertices[c];
    sharedClipCode = va->clipCode & vb->clipCode & vc->clipCode;
    combinedClipCode = va->clipCode | vb->clipCode | vc->clipCode;
    if (sharedClipCode != 0) {
#if PROFILE_TRIVIAL_REJECTS
        if (ctx->trivialRejectDiagnosticActive) {
            PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_SCOPE_INVALID_NESTING, 1);
        }
        ctx->trivialRejectDiagnosticActive = 1;
        PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_SCOPE_BEGINS, 1);
        PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_TRIANGLES, 1);
        if (ctx->batchCount == 0) {
            PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_BATCH_EMPTY_BEFORE_STATE, 1);
        } else {
            PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_BATCH_NONEMPTY_BEFORE_STATE, 1);
        }
        PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_BATCH_VERTICES_BEFORE_STATE,
                                           ctx->batchCount);
        PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_EARLY_REJECT_TAKEN, 1);
#endif
        ctx->stats.sharedClipTriangleCount++;
        ctx->stats.clipRejectedTriangleCount++;
        ctx->stats.triangleCount++;
#if PSP_RENDERER_DIAGNOSTICS
        psp_gfx_dl_material_corpus_add_rejected(1);
#endif
        PspProfiler_CountTriangleResult(0, 1, 0, 0, 0);
#if PROFILE_TRIVIAL_REJECTS
        ctx->trivialRejectDiagnosticActive = 0;
        PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_SCOPE_ENDS, 1);
#endif
        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_BATCH_CONSTRUCTION);
        return;
    }
    if (ctx->textureEnabled && !PspGfxTextureHandle_IsValid(ctx->texture)) {
        psp_gfx_dl_prepare_texture(ctx, psp_gfx_dl_premultiplied_blend_enabled(ctx));
    }
#if PROFILE_TRIVIAL_REJECTS
    if (ctx->trivialRejectDiagnosticActive) {
        PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_WRAP_RESOLVES_S, 1);
        PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_WRAP_RESOLVES_T, 1);
    }
#endif
    psp_gfx_dl_set_batch_sprites(ctx, 0);
    pretransformed = !ctx->hasProjection || (va->projectionSerial == 0) ||
                     (va->projectionSerial != vb->projectionSerial) ||
                     (va->projectionSerial != vc->projectionSerial);
    if (pretransformed) {
        ctx->stats.pretransformedTriangleCount++;
    } else {
        ctx->stats.projectedTriangleCount++;
    }

    if ((va->clipW < 0.0f) && (vb->clipW < 0.0f) && (vc->clipW < 0.0f)) {
        ctx->stats.behindEyeTriangleCount++;
    } else if ((va->clipW < 0.0f) || (vb->clipW < 0.0f) || (vc->clipW < 0.0f)) {
        ctx->stats.eyePlaneCrossingTriangleCount++;
    }
    area = ((vb->x - va->x) * (vc->y - va->y)) - ((vb->y - va->y) * (vc->x - va->x));
    if ((area > -0.000001f) && (area < 0.000001f)) {
        ctx->stats.degenerateTriangleCount++;
    }

    if ((combinedClipCode == 0) && psp_gfx_dl_culls_area(ctx->geometryMode, area)) {
        ctx->stats.triangleCount++;
        PspProfiler_CountTriangleResult(0, 1, 0, 0, 0);
        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_BATCH_CONSTRUCTION);
        return;
    }
    vertices[0] = va;
    vertices[1] = vb;
    vertices[2] = vc;
    texture = psp_gfx_dl_apply_effective_batch_state(ctx, va, pretransformed, vertices, 3);
#if PROFILE_PHASES
    psp_gfx_dl_profile_mirror_texture(ctx, ctx->batchWrapS == PSP_GFX_WRAP_CLAMP,
                                      ctx->batchWrapT == PSP_GFX_WRAP_CLAMP, 1);
#endif
    if (ctx->batchDepthTest) {
        ctx->stats.depthTestTriangleCount++;
    }
    if (ctx->batchDepthWrite) {
        ctx->stats.depthWriteTriangleCount++;
    }
    if (ctx->batchFog) {
        psp_gfx_dl_count_fog_triangle_stats(ctx, va, vb, vc, ctx->batchFogStart, ctx->batchFogEnd);
    }
    if (sharedClipCode != 0) {
        emittedTriangles = 0;
        ctx->stats.clipRejectedTriangleCount++;
        PspProfiler_CountTriangleResult(0, 1, 0, 0, 0);
    } else if (combinedClipCode != 0) {
        u32 oldGeneratedVertices = ctx->stats.clipGeneratedVertexCount;
        (void) oldGeneratedVertices;
        ctx->stats.clippedTriangleCount++;
        if (texture != 0) {
            ctx->stats.texturedClippedTriangleCount++;
        } else {
            ctx->stats.untexturedClippedTriangleCount++;
        }
        if ((combinedClipCode & (1U << 4)) != 0) {
            ctx->stats.nearPlaneClippedTriangleCount++;
        }
        PspProfiler_CountTrianglePath(0, 0, 0, 1, 0);
        emittedTriangles = psp_gfx_dl_emit_clipped_triangle(ctx, va, vb, vc, texture != 0);
        if (emittedTriangles == 0) {
            ctx->stats.clipRejectedTriangleCount++;
            PspProfiler_CountTriangleResult(0, 1, 1, ctx->stats.clipGeneratedVertexCount - oldGeneratedVertices, 0);
        } else {
            ctx->stats.clipGeneratedTriangleCount += emittedTriangles;
            PspProfiler_CountTriangleResult(0, 0, 1, ctx->stats.clipGeneratedVertexCount - oldGeneratedVertices,
                                            emittedTriangles);
        }
    } else {
        if ((texture == 0) || !pretransformed) {
            psp_gfx_dl_emit_direct_triangle(ctx, va, vb, vc);
            emittedTriangles = 1;
            PspProfiler_CountTrianglePath(1, 0, 0, 0, 3);
        } else
        {
            PspGfxDlClipVertex vertices[3];

            psp_gfx_dl_build_clip_vertex(ctx, va, &vertices[0]);
            psp_gfx_dl_build_clip_vertex(ctx, vb, &vertices[1]);
            psp_gfx_dl_build_clip_vertex(ctx, vc, &vertices[2]);
            if (texture != 0) {
                psp_gfx_dl_emit_textured_triangle(ctx, &vertices[0], &vertices[1], &vertices[2]);
            } else {
                psp_gfx_dl_emit_clip_vertex(ctx, &vertices[0]);
                psp_gfx_dl_emit_clip_vertex(ctx, &vertices[1]);
                psp_gfx_dl_emit_clip_vertex(ctx, &vertices[2]);
            }
            emittedTriangles = 1;
            PspProfiler_CountTrianglePath(0, 1, ((texture != 0) && pretransformed) ? 1 : 0, 0, 0);
        }
        PspProfiler_CountTriangleResult(1, 0, 0, 0, 1);
    }
    ctx->stats.triangleCount++;
#if PSP_RENDERER_DIAGNOSTICS
    psp_gfx_dl_material_corpus_add_triangles(1);
#endif
#if PROFILE_HW_COUNTERS
    if (ctx->waterTile != 0) {
        ctx->waterEmittedTriangles += emittedTriangles;
    }
#endif
    if ((texture != 0) && (emittedTriangles != 0)) {
        ctx->stats.texturedTriangleCount++;
        if (ctx->batchAlphaTest) {
            ctx->stats.alphaTestTriangleCount++;
        }
        if (ctx->batchBlend) {
            ctx->stats.blendTriangleCount++;
        }
    }
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_BATCH_CONSTRUCTION);
}

#if PSP_GFX_BACKEND_GU
enum {
    PSP_RADIO_GLYPH_GROUPS = PSP_RENDERER_RADIO_GLYPH_COUNT / 4,
    PSP_RADIO_GLYPH_COLUMNS = 14,
    PSP_RADIO_ATLAS_WIDTH = 256,
    PSP_RADIO_ATLAS_HEIGHT = 128,
};

extern u16 gTextCharPalettes[];
extern u8 gTextCharTextures[][104];
static u16* sRadioGlyphPixels;

// build the radio font directly in swizzled 5551 so the first message decodes nothing
static void psp_gfx_dl_build_radio_atlas(u16* pixels) {
    unsigned glyph, x, y;
    for (glyph = 0; glyph < 4 * PSP_RADIO_GLYPH_GROUPS; glyph++) {
        const u8* source = gTextCharTextures[glyph / 4];
        unsigned x0 = glyph % PSP_RADIO_GLYPH_COLUMNS * 18;
        unsigned y0 = glyph / PSP_RADIO_GLYPH_COLUMNS * 15;
        unsigned bit = glyph % 4;

        // replicate the source edges for bilinear sampling
        for (y = 0; y < 15; y++) {
            unsigned ty = y > 13 ? 12 : (y ? y - 1 : 0);
            unsigned py = y0 + y;
            u16* row = pixels + (py >> 3) * (PSP_RADIO_ATLAS_WIDTH * 8U) + (py & 7U) * 8U;
            for (x = 0; x < 18; x++) {
                unsigned tx = x > 16 ? 15 : (x ? x - 1 : 0);
                unsigned px = x0 + x;
                u8 packed = source[ty * 8 + tx / 2];
                unsigned index = (tx & 1) ? packed & 15 : packed >> 4;
                if ((index >> bit) & 1) {
                    row[(px >> 3) * 64U + (px & 7U)] = 0xFFFFU;
                }
            }
        }
    }
}

void PspGfxDl_InitRadioAtlas(void) {
    size_t bytes = PSP_RADIO_ATLAS_WIDTH * PSP_RADIO_ATLAS_HEIGHT * sizeof(u16);
    if (sRadioGlyphPixels != NULL) return;
    sRadioGlyphPixels = memalign(64, bytes);
    if (sRadioGlyphPixels != NULL) {
        __builtin_memset(sRadioGlyphPixels, 0, bytes);
        psp_gfx_dl_build_radio_atlas(sRadioGlyphPixels);
        PspGfxBackendGu_SealMeshData(sRadioGlyphPixels, bytes);
    }
}

#ifdef PSP_NATIVE_WORLD_EXPERIMENT
static const void* World_RadioAtlas(void);
#endif

static int psp_gfx_dl_radio_glyph(PspGfxDlContext* ctx, float* s, float* t, PspGfxTextureHandle* texture) {
    uintptr_t offset = (uintptr_t) ctx->textureImage - (uintptr_t) gTextCharTextures;
    unsigned glyph;
    if (ctx->texturePalette != gTextCharPalettes || ctx->texturePaletteIndex >= 4 ||
        ctx->textureTileUls || ctx->textureTileUlt || ctx->textureMaskS || ctx->textureMaskT ||
        offset >= PSP_RADIO_GLYPH_GROUPS * sizeof(gTextCharTextures[0]) ||
        offset % sizeof(gTextCharTextures[0]) != 0) {
        return 0;
    }

    *texture = PspGfxTextureHandle_Null();
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
    if (PspSettings_UseFastGraphics()
#ifdef WORLD_HUD_CAPTURE
        && gHudNative
#endif
    ) {
        const void* pixels = World_RadioAtlas();
        if (pixels)
            *texture = PspGfxGuTexture_Resident(pixels, PSP_RADIO_ATLAS_WIDTH, PSP_RADIO_ATLAS_HEIGHT, GU_PSM_5551);
    }
#endif
    if (!PspGfxTextureHandle_IsValid(*texture)) {
        if (sRadioGlyphPixels == NULL) {
            unsigned atlasStart = HUD_START();
            PspGfxDl_InitRadioAtlas();
            HUD_TIME(atlasUs, atlasStart);
            if (sRadioGlyphPixels == NULL) return 0;
        }
        *texture = PspGfxGuTexture_Resident(sRadioGlyphPixels, PSP_RADIO_ATLAS_WIDTH, PSP_RADIO_ATLAS_HEIGHT, GU_PSM_5551);
    }
    if (!PspGfxTextureHandle_IsValid(*texture)) return 0;

    glyph = offset / sizeof(gTextCharTextures[0]) * 4 + ctx->texturePaletteIndex;
    *s += glyph % PSP_RADIO_GLYPH_COLUMNS * 18 + 1;
    *t += glyph / PSP_RADIO_GLYPH_COLUMNS * 15 + 1;
    return 1;
}
#endif

static void psp_gfx_dl_emit_rect_vertex(PspGfxDlContext* ctx,
                                        float x,
                                        float y,
                                        float u,
                                        float v) {
    PspGfxVertex* dst;
    u32 r;
    u32 g;
    u32 b;
    u32 a;

    if (ctx->batchCount >= PSP_GFX_DL_BATCH_CAP) {
        if (sPspGfxDlPoolCurrent >= 0) {
            psp_gfx_dl_pool_rotate_full(ctx);
        } else
        psp_gfx_dl_flush_reason(ctx, PSP_PROFILE_FLUSH_BUFFER_FULL);
    }

    dst = &PSP_GFX_DL_BATCH[ctx->batchCount];
#if PSP_ORIGINAL_FOG
    PSP_GFX_DL_BATCH_FOG_ALPHA[ctx->batchCount] = 0;
#endif
    ctx->batchCount++;
    psp_gfx_dl_mark_batch_component(ctx);
    dst->u = u;
    dst->v = v;

    r = ctx->primitiveR;
    g = ctx->primitiveG;
    b = ctx->primitiveB;
    a = ctx->primitiveA;
    if (psp_gfx_dl_baked_env_blend_texture_enabled(ctx)) {
        r = g = b = 255;
    }

    dst->color = psp_gfx_dl_pack_rgba_u8(r, g, b, a, ctx->batchPremultiplied);

    if (ctx->hudWidgetActive) {
        x = x * ctx->hudWidget.scale_x + ctx->hudWidget.offset_x;
        y = y * ctx->hudWidget.scale_y + ctx->hudWidget.offset_y;
    }
    if ((ctx->uiLayout == PSP_GFX_DL_UI_LAYOUT_WIDE) ||
        (ctx->uiLayout == PSP_GFX_DL_UI_LAYOUT_SQUARE_TEXT)) {
        const n64psp_display_config* display = PspDisplay_GetConfig();

        dst->x = ((x + display->side_extension) * 2.0f / display->logical_width) - 1.0f;
        dst->y = 1.0f - (y / 120.0f);
    } else {
        dst->x = (x / 160.0f) - 1.0f;
        dst->y = 1.0f - (y / 120.0f);
    }
    if (ctx->hudCanvasScaleX != 1.0f) {
        dst->x = n64psp_viewport_fit_x(x, ctx->hudCanvasAnchorX, ctx->hudCanvasScaleX) / 160.0f - 1.0f;
    }
    dst->z = 0.0f;
}

#if PSP_GFX_BACKEND_GU
static void psp_gfx_dl_emit_sprite_pair(PspGfxDlContext* ctx, float x0, float y0, float x1, float y1,
                                       float s0, float t0, float s1, float t1) {
    u32 r = ctx->primitiveR, g = ctx->primitiveG, b = ctx->primitiveB;
    const n64psp_display_config* display = PspDisplay_GetConfig();
    float side = 0.0f, width = 320.0f;

    if (ctx->batchCount + 2 > PSP_GFX_DL_BATCH_CAP)
        psp_gfx_dl_flush_reason(ctx, PSP_PROFILE_FLUSH_BUFFER_FULL);
    if (psp_gfx_dl_baked_env_blend_texture_enabled(ctx)) r = g = b = 255;
    u32 color = psp_gfx_dl_pack_rgba_u8(r, g, b, ctx->primitiveA, ctx->batchPremultiplied);
    if (ctx->hudWidgetActive) {
        x0 = x0 * ctx->hudWidget.scale_x + ctx->hudWidget.offset_x;
        x1 = x1 * ctx->hudWidget.scale_x + ctx->hudWidget.offset_x;
        y0 = y0 * ctx->hudWidget.scale_y + ctx->hudWidget.offset_y;
        y1 = y1 * ctx->hudWidget.scale_y + ctx->hudWidget.offset_y;
    }
    if (ctx->uiLayout == PSP_GFX_DL_UI_LAYOUT_WIDE || ctx->uiLayout == PSP_GFX_DL_UI_LAYOUT_SQUARE_TEXT) {
        side = display->side_extension;
        width = display->logical_width;
    }
    if (ctx->hudCanvasScaleX != 1.0f) {
        side = 0.0f;
        width = 320.0f;
        x0 = n64psp_viewport_fit_x(x0, ctx->hudCanvasAnchorX, ctx->hudCanvasScaleX);
        x1 = n64psp_viewport_fit_x(x1, ctx->hudCanvasAnchorX, ctx->hudCanvasScaleX);
    }
    PspGfxVertex* dst = &PSP_GFX_DL_BATCH[ctx->batchCount];
    dst[0] = (PspGfxVertex){s0, t0, color, (x0 + side) * 2.0f / width - 1.0f, 1.0f - y0 / 120.0f, 0.0f};
    dst[1] = (PspGfxVertex){s1, t1, color, (x1 + side) * 2.0f / width - 1.0f, 1.0f - y1 / 120.0f, 0.0f};
#if PSP_ORIGINAL_FOG
    PSP_GFX_DL_BATCH_FOG_ALPHA[ctx->batchCount] = PSP_GFX_DL_BATCH_FOG_ALPHA[ctx->batchCount + 1] = 0;
#endif
    ctx->batchCount += 2;
    psp_gfx_dl_mark_batch_component(ctx);
}
#endif

static void psp_gfx_dl_snap_square_ui_rect(float* x0, float* y0, float* x1, float* y1) {
    const n64psp_display_config* display = PspDisplay_GetConfig();
    float scaleX = (float) display->viewport_width / display->logical_width;
    float scaleY = (float) display->viewport_height / display->logical_height;
    float framebufferX = (float) display->viewport_x + (*x0 + display->side_extension) * scaleX;
    float framebufferY = (float) display->viewport_y + *y0 * scaleY;
    float pixelSize = roundf((*y1 - *y0) * scaleY);

    framebufferX = roundf(framebufferX);
    framebufferY = roundf(framebufferY);
    *x0 = (framebufferX - (float) display->viewport_x) / scaleX - display->side_extension;
    *y0 = (framebufferY - (float) display->viewport_y) / scaleY;
    *x1 = *x0 + pixelSize / scaleX;
    *y1 = *y0 + pixelSize / scaleY;
}

static void psp_gfx_dl_handle_texture_rectangle(PspGfxDlContext* ctx, const Gfx* cmd, const Gfx* half1,
                                                const Gfx* half2, int flip) {
    s32 x0Raw = (s32) ((cmd->words.w1 >> 12) & 0xFFF);
    s32 y0Raw = (s32) (cmd->words.w1 & 0xFFF);
    s32 x1Raw = (s32) ((cmd->words.w0 >> 12) & 0xFFF);
    s32 y1Raw = (s32) (cmd->words.w0 & 0xFFF);
    float x0;
    float y0;
    float x1;
    float y1;
    float s0 = (float) (s16) (half1->words.w1 >> 16) / 32.0f;
    float t0 = (float) (s16) (half1->words.w1 & 0xFFFF) / 32.0f;
    float dsdx = (float) (s16) (half2->words.w1 >> 16) / 1024.0f;
    float dtdy = (float) (s16) (half2->words.w1 & 0xFFFF) / 1024.0f;
    float s1;
    float t1;
    int sprites;
    int pointFilter;
    int radioAtlas = 0;
    int nativePair = 0;
    PspGfxTextureHandle texture;
    PspGfxTextureWrap wrapS, wrapT;

    if (ctx->uiLayout != PSP_GFX_DL_UI_LAYOUT_AUTO) {
        if ((x0Raw & 0x800) != 0) x0Raw -= 0x1000;
        if ((x1Raw & 0x800) != 0) x1Raw -= 0x1000;
    }
    x0 = (float) x0Raw * 0.25f;
    y0 = (float) y0Raw * 0.25f;
    x1 = (float) x1Raw * 0.25f;
    y1 = (float) y1Raw * 0.25f;

    sprites = !flip && (ctx->textureFormat == G_IM_FMT_CI) && (ctx->textureSize == G_IM_SIZ_4b) &&
              (ctx->textureWidth == 16) && (ctx->textureHeight == 13);

    if ((psp_gfx_dl_opcode(half1) != PSP_GFX_OP_F3D_RDPHALF_1) ||
        (psp_gfx_dl_opcode(half2) != PSP_GFX_OP_F3D_RDPHALF_2)) {
        ctx->stats.textureRectangleRejected++;
        return;
    }
#if PSP_GFX_BACKEND_GU
    if (sprites && PspGfxBackend_IsGu() &&
        s0 == 2.0f && t0 == 0.0f && x1 - x0 == 13.0f && y1 - y0 == 13.0f &&
        dsdx == 1.0f && dtdy == 1.0f) {
        radioAtlas = psp_gfx_dl_radio_glyph(ctx, &s0, &t0, &texture);
    }
#endif
    if (!radioAtlas && !PspGfxTextureHandle_IsValid(ctx->texture)) {
        psp_gfx_dl_prepare_texture(ctx, psp_gfx_dl_premultiplied_blend_enabled(ctx));
    }
    if (!radioAtlas && (!PspGfxTextureHandle_IsValid(ctx->texture) ||
                       ctx->textureUploadWidth == 0 || ctx->textureUploadHeight == 0)) {
        ctx->stats.textureRectangleRejected++;
        return;
    }

    if (flip) {
        s1 = s0 + ((y1 - y0) * dsdx);
        t1 = t0 + ((x1 - x0) * dtdy);
    } else {
        s1 = s0 + ((x1 - x0) * dsdx);
        t1 = t0 + ((y1 - y0) * dtdy);
    }
    if (sprites && (ctx->uiLayout == PSP_GFX_DL_UI_LAYOUT_SQUARE_TEXT) &&
        psp_gfx_dl_effective_point_filter(ctx)) {
        psp_gfx_dl_snap_square_ui_rect(&x0, &y0, &x1, &y1);
    }
#if PSP_GFX_BACKEND_GU
    nativePair = !flip && x1 > x0 && y1 > y0 && PspGfxBackend_IsGu() && PspSettings_UseFastGraphics()
#ifdef WORLD_HUD_CAPTURE
                 && gHudNative
#endif
                 && (!ctx->hudWidgetActive ||
                     (ctx->hudWidget.scale_x > 0.0f && ctx->hudWidget.scale_y > 0.0f));
    sprites |= nativePair;
#endif
    if (radioAtlas) HUD_COUNT(glyphs);
    if (sprites) HUD_COUNT(sprites);
    pointFilter = psp_gfx_dl_effective_point_filter(ctx) ||
                  (ctx->uiLayout == PSP_GFX_DL_UI_LAYOUT_NATIVE);

    psp_gfx_dl_set_batch_sprites(ctx, sprites);

    if (sprites) {
        psp_gfx_dl_set_batch_depth(ctx, 0, 0, 0);
        psp_gfx_dl_set_batch_fog(ctx, 0, NULL);
        psp_gfx_dl_set_batch_transform(ctx, 1, 1, 0, NULL);
    }
#if PSP_GFX_BACKEND_GU
    if (radioAtlas) {
        wrapS = wrapT = PSP_GFX_WRAP_CLAMP;
        s0 *= 1.0f / PSP_RADIO_ATLAS_WIDTH;
        s1 *= 1.0f / PSP_RADIO_ATLAS_WIDTH;
        t0 *= 1.0f / PSP_RADIO_ATLAS_HEIGHT;
        t1 *= 1.0f / PSP_RADIO_ATLAS_HEIGHT;
    } else
#endif
    {
        texture = ctx->texture;
        wrapS = PSP_GFX_DL_ENCODED_MIRROR(ctx, ctx->textureCms, ctx->textureMaskS) ? PSP_GFX_WRAP_REPEAT :
            psp_gfx_dl_texture_draw_wrap(ctx->textureCms, ctx->textureMaskS,
                s0 < 0.0f || s1 < 0.0f || s0 > ctx->textureUploadWidth || s1 > ctx->textureUploadWidth);
        wrapT = PSP_GFX_DL_ENCODED_MIRROR(ctx, ctx->textureCmt, ctx->textureMaskT) ? PSP_GFX_WRAP_REPEAT :
            psp_gfx_dl_texture_draw_wrap(ctx->textureCmt, ctx->textureMaskT,
                t0 < 0.0f || t1 < 0.0f || t0 > ctx->textureUploadHeight || t1 > ctx->textureUploadHeight);
        s0 = psp_gfx_dl_normalize_texel_coord(s0, ctx->textureUploadWidth, ctx->textureUploadX, ctx->textureTileUls);
        s1 = psp_gfx_dl_normalize_texel_coord(s1, ctx->textureUploadWidth, ctx->textureUploadX, ctx->textureTileUls);
        t0 = psp_gfx_dl_normalize_texel_coord(t0, ctx->textureUploadHeight, ctx->textureUploadY, ctx->textureTileUlt);
        t1 = psp_gfx_dl_normalize_texel_coord(t1, ctx->textureUploadHeight, ctx->textureUploadY, ctx->textureTileUlt);
    }
    psp_gfx_dl_set_batch_texture(
        ctx, texture, PSP_GFX_TEX_MODULATE,
        0, ctx->combineMode, psp_gfx_dl_primitive_color(ctx), psp_gfx_dl_environment_color(ctx),
        wrapS, wrapT, psp_gfx_dl_alpha_test_enabled(ctx), psp_gfx_dl_blend_enabled(ctx),
        psp_gfx_dl_premultiplied_blend_enabled(ctx), pointFilter);
    if (!sprites) {
        psp_gfx_dl_set_batch_depth(ctx, 0, 0, 0);
        psp_gfx_dl_set_batch_fog(ctx, 0, NULL);
        psp_gfx_dl_set_batch_transform(ctx, 1, 1, 0, NULL);
    }
    psp_gfx_dl_mark_effective_state_dirty(ctx);

    unsigned emitStart = HUD_START();
#if PSP_GFX_BACKEND_GU
    if (nativePair) {
        psp_gfx_dl_emit_sprite_pair(ctx, x0, y0, x1, y1, s0, t0, s1, t1);
    } else
#endif
    if (sprites) {
        psp_gfx_dl_emit_rect_vertex(ctx, x0, y0, s0, t0);
        psp_gfx_dl_emit_rect_vertex(ctx, x1, y1, s1, t1);
    } else if (flip) {
        psp_gfx_dl_emit_rect_vertex(ctx, x0, y0, s0, t0);
        psp_gfx_dl_emit_rect_vertex(ctx, x1, y0, s0, t1);
        psp_gfx_dl_emit_rect_vertex(ctx, x1, y1, s1, t1);
        psp_gfx_dl_emit_rect_vertex(ctx, x0, y0, s0, t0);
        psp_gfx_dl_emit_rect_vertex(ctx, x1, y1, s1, t1);
        psp_gfx_dl_emit_rect_vertex(ctx, x0, y1, s1, t0);
    } else {
        psp_gfx_dl_emit_rect_vertex(ctx, x0, y0, s0, t0);
        psp_gfx_dl_emit_rect_vertex(ctx, x1, y0, s1, t0);
        psp_gfx_dl_emit_rect_vertex(ctx, x1, y1, s1, t1);
        psp_gfx_dl_emit_rect_vertex(ctx, x0, y0, s0, t0);
        psp_gfx_dl_emit_rect_vertex(ctx, x1, y1, s1, t1);
        psp_gfx_dl_emit_rect_vertex(ctx, x0, y1, s0, t1);
    }
    HUD_TIME(emitUs, emitStart);
    HUD_COUNT(rectangles);
    ctx->stats.textureRectangleCount++;
}

static void psp_gfx_dl_handle_set_primitive_color(PspGfxDlContext* ctx, const Gfx* gfx) {
    /* Stored pre-transformed (RGB only) so every consumer -- vertex colour
     * builders, texenv constant, baked env-blend inputs -- sees the transfer
     * exactly once. Transform before the dirty compare below. */
    u8 r = psp_gfx_color_transfer_u8((u8) (gfx->words.w1 >> 24));
    u8 g = psp_gfx_color_transfer_u8((u8) (gfx->words.w1 >> 16));
    u8 b = psp_gfx_color_transfer_u8((u8) (gfx->words.w1 >> 8));
    u8 a = (u8) gfx->words.w1;

#if PSP_RENDERER_DIAGNOSTICS
    ctx->primitiveColorRaw = gfx->words.w1;
#endif

    int rgbChanged = (ctx->primitiveR != r) || (ctx->primitiveG != g) || (ctx->primitiveB != b);

    if (rgbChanged || (ctx->primitiveA != a)) {
        psp_gfx_dl_mark_effective_material_dirty(ctx);
        if (rgbChanged && psp_gfx_dl_baked_env_blend_texture_enabled(ctx)) {
            ctx->texture = PspGfxTextureHandle_Null();
            ctx->textureUploadAttempted = 0;
        }
    }
    ctx->primitiveR = r;
    ctx->primitiveG = g;
    ctx->primitiveB = b;
    ctx->primitiveA = a;
}

static void psp_gfx_dl_handle_set_environment_color(PspGfxDlContext* ctx, const Gfx* gfx) {
    u8 r = psp_gfx_color_transfer_u8((u8) (gfx->words.w1 >> 24));
    u8 g = psp_gfx_color_transfer_u8((u8) (gfx->words.w1 >> 16));
    u8 b = psp_gfx_color_transfer_u8((u8) (gfx->words.w1 >> 8));
    u8 a = (u8) gfx->words.w1;

#if PSP_RENDERER_DIAGNOSTICS
    ctx->environmentColorRaw = gfx->words.w1;
#endif

    int rgbChanged = (ctx->environmentR != r) || (ctx->environmentG != g) || (ctx->environmentB != b);

    if (rgbChanged || (ctx->environmentA != a)) {
        psp_gfx_dl_mark_effective_material_dirty(ctx);
        if (rgbChanged && psp_gfx_dl_baked_env_blend_texture_enabled(ctx)) {
            ctx->texture = PspGfxTextureHandle_Null();
            ctx->textureUploadAttempted = 0;
        }
    }
    ctx->environmentR = r;
    ctx->environmentG = g;
    ctx->environmentB = b;
    ctx->environmentA = a;
}

static void psp_gfx_dl_handle_set_fill_color(PspGfxDlContext* ctx, const Gfx* gfx) {
    u16 color = (u16) (gfx->words.w1 >> 16);

    ctx->fillColor = psp_gfx_dl_rgba5551_to_rgba8888(color);
}

static int psp_gfx_dl_is_fill_cycle(const PspGfxDlContext* ctx) {
    return (ctx->otherModeH & G_CYC_FILL) == G_CYC_FILL;
}

static int psp_gfx_dl_fill_uses_primitive_color(const PspGfxDlContext* ctx) {
    return !psp_gfx_dl_is_fill_cycle(ctx) &&
           (ctx->combineMode == PSP_GFX_DL_COMBINE_PRIMITIVE);
}

static int psp_gfx_dl_is_active_background_rect(u32 ulx, u32 uly, u32 lrx, u32 lry) {
    return (ulx == SCREEN_MARGIN) && (uly == SCREEN_MARGIN) &&
           (lrx == (SCREEN_WIDTH - SCREEN_MARGIN)) &&
           (lry == (SCREEN_HEIGHT - SCREEN_MARGIN + 1U));
}

#if PSP_RENDERER_DIAGNOSTICS
static void psp_gfx_dl_log_active_background_fill(const PspGfxDlContext* ctx, u32 color, int primitiveFill, int blend) {
    char line[192];

    snprintf(line, sizeof(line),
             "[psp-dl] active-bg-fill prim=%d blend=%d cycleFill=%d color=%08lx prim=%02x%02x%02x%02x "
             "fill=%08lx seed=%08lx otherL=%08lx otherH=%08lx",
             primitiveFill, blend, psp_gfx_dl_is_fill_cycle(ctx), (unsigned long) color,
             ctx->primitiveR, ctx->primitiveG, ctx->primitiveB, ctx->primitiveA,
             (unsigned long) ctx->fillColor, (unsigned long) sPspGfxDlBackgroundFeedbackSeedColor,
             (unsigned long) ctx->otherModeL, (unsigned long) ctx->otherModeH);
    PspPlatform_LogLine(line);
}
#endif

static void psp_gfx_dl_handle_fill_rectangle(PspGfxDlContext* ctx, const Gfx* gfx) {
    u32 w0 = gfx->words.w0;
    u32 w1 = gfx->words.w1;
    u32 lrxInt = ((w0 >> 14) & 0x3FF) + 1U;
    u32 lryInt = ((w0 >> 2) & 0x3FF) + 1U;
    u32 ulxInt = (w1 >> 14) & 0x3FF;
    u32 ulyInt = (w1 >> 2) & 0x3FF;
    float lrx = (float) lrxInt;
    float lry = (float) lryInt;
    float ulx = (float) ulxInt;
    float uly = (float) ulyInt;
    u32 color = ctx->fillColor;
    int blend = 0;
    int primitiveFill = psp_gfx_dl_fill_uses_primitive_color(ctx);
    int activeBackgroundRect = psp_gfx_dl_is_active_background_rect(ulxInt, ulyInt, lrxInt, lryInt);
    PspGfxViewportPolicy viewport;

    if (lrxInt <= ulxInt || lryInt <= ulyInt) {
        return;
    }
    if (activeBackgroundRect) {
        ulx = uly = 0.0f;
        lrx = SCREEN_WIDTH;
        lry = SCREEN_HEIGHT;
    }

    if (primitiveFill) {
        u8 alpha = ctx->primitiveA;

        if (((ctx->otherModeL & FORCE_BL) != 0) && (alpha != 255)) {
            alpha = psp_gfx_color_transfer_u8(alpha);
        }
        color = psp_gfx_dl_pack_rgba_u8(ctx->primitiveR, ctx->primitiveG, ctx->primitiveB,
                                        alpha, 0);
        blend = ((ctx->otherModeL & FORCE_BL) != 0) && (ctx->primitiveA != 255);
        ctx->stats.fillRectanglePrimitiveColorCount++;
    } else if (!psp_gfx_dl_is_fill_cycle(ctx)) {
        ctx->stats.fillRectangleUnsupportedCount++;
    }

    if (!ctx->colorImageIsDisplay) {
#if PSP_RENDERER_DIAGNOSTICS
        if (ctx->traceActive && activeBackgroundRect) {
            psp_gfx_dl_log_active_background_fill(ctx, color, primitiveFill, blend);
        }
#endif
        ctx->stats.fillRectangleCount++;
        return;
    }

    psp_gfx_dl_flush_all(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    viewport =
        (ulx <= 0.0f && uly <= 0.0f && lrx >= 320.0f && lry >= 240.0f)
            ? PSP_GFX_VIEWPORT_FULL
            : psp_gfx_dl_resolve_viewport(ctx, NULL, 0, NULL);
#if PSP_RENDERER_DIAGNOSTICS
    if (ctx->traceActive && activeBackgroundRect) {
        psp_gfx_dl_log_active_background_fill(ctx, color, primitiveFill, blend);
    }
#endif
    if (ctx->hudCanvasScaleX != 1.0f) {
        ulx = n64psp_viewport_fit_x(ulx, ctx->hudCanvasAnchorX, ctx->hudCanvasScaleX);
        lrx = n64psp_viewport_fit_x(lrx, ctx->hudCanvasAnchorX, ctx->hudCanvasScaleX);
    }
    if (ctx->hudWidgetActive) {
        ulx = ulx * ctx->hudWidget.scale_x + ctx->hudWidget.offset_x;
        lrx = lrx * ctx->hudWidget.scale_x + ctx->hudWidget.offset_x;
        uly = uly * ctx->hudWidget.scale_y + ctx->hudWidget.offset_y;
        lry = lry * ctx->hudWidget.scale_y + ctx->hudWidget.offset_y;
    }
    if (primitiveFill && blend && activeBackgroundRect && !sPspGfxDlBackgroundFeedbackPrimed) {
        PspGfxBackend_DrawSolidRect(ulx, uly, lrx, lry, sPspGfxDlBackgroundFeedbackSeedColor, 0, viewport);
        sPspGfxDlBackgroundFeedbackPrimed = 1;
    }
    PspGfxBackend_DrawSolidRect(ulx, uly, lrx, lry, color, blend, viewport);
    if (psp_gfx_dl_is_fill_cycle(ctx) && activeBackgroundRect) {
        sPspGfxDlBackgroundFeedbackSeedColor = ctx->fillColor | 0xFF000000u;
        sPspGfxDlBackgroundFeedbackPrimed = 0;
    }
    ctx->stats.fillRectangleCount++;
}

static void psp_gfx_dl_handle_set_scissor(PspGfxDlContext* ctx, const Gfx* gfx) {
    float ulx = (float) ((gfx->words.w0 >> 12) & 0xFFF) * 0.25f;
    float uly = (float) (gfx->words.w0 & 0xFFF) * 0.25f;
    float lrx = (float) ((gfx->words.w1 >> 12) & 0xFFF) * 0.25f;
    float lry = (float) (gfx->words.w1 & 0xFFF) * 0.25f;

    psp_gfx_dl_flush_all(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    PspGfxBackend_SetScissor(ulx, uly, lrx, lry);
#if PSP_GFX_BACKEND_GU
    ctx->scissorLeft = (gfx->words.w0 >> 12) & 0xFFF;
    ctx->scissorTop = gfx->words.w0 & 0xFFF;
    ctx->scissorRight = (gfx->words.w1 >> 12) & 0xFFF;
    ctx->scissorBottom = gfx->words.w1 & 0xFFF;
    psp_gfx_dl_update_clipped_quadrant(ctx);
#endif
}

static void psp_gfx_dl_handle_set_fog_color(PspGfxDlContext* ctx, const Gfx* gfx) {
    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
#if PSP_RENDERER_DIAGNOSTICS
    ctx->fogColorRaw = gfx->words.w1;
#endif
    ctx->fogR = psp_gfx_color_transfer_u8((u8) (gfx->words.w1 >> 24));
    ctx->fogG = psp_gfx_color_transfer_u8((u8) (gfx->words.w1 >> 16));
    ctx->fogB = psp_gfx_color_transfer_u8((u8) (gfx->words.w1 >> 8));
    ctx->fogA = (u8) gfx->words.w1;
    psp_gfx_dl_mark_effective_fog_dirty(ctx);
}

static int psp_gfx_dl_combine_cycle0_matches(u32 mux0, u32 mux1, u32 a, u32 b, u32 c, u32 d, u32 aa, u32 ab,
                                             u32 ac, u32 ad) {
    u32 ca = (mux0 >> 20) & 0xF;
    u32 cc = (mux0 >> 15) & 0x1F;
    u32 caa = (mux0 >> 12) & 0x7;
    u32 cac = (mux0 >> 9) & 0x7;
    u32 cb = (mux1 >> 28) & 0xF;
    u32 cd = (mux1 >> 15) & 0x7;
    u32 cab = (mux1 >> 12) & 0x7;
    u32 cad = (mux1 >> 9) & 0x7;

    return (ca == (a & 0xF)) && (cb == (b & 0xF)) && (cc == (c & 0x1F)) && (cd == (d & 0x7)) &&
           (caa == (aa & 0x7)) && (cab == (ab & 0x7)) && (cac == (ac & 0x7)) && (cad == (ad & 0x7));
}

static int psp_gfx_dl_combine_cycle1_matches(u32 mux0, u32 mux1, u32 a, u32 b, u32 c, u32 d, u32 aa, u32 ab,
                                             u32 ac, u32 ad) {
    u32 ca = (mux0 >> 5) & 0xF;
    u32 cc = mux0 & 0x1F;
    u32 cb = (mux1 >> 24) & 0xF;
    u32 cd = (mux1 >> 6) & 0x7;
    u32 caa = (mux1 >> 21) & 0x7;
    u32 cac = (mux1 >> 18) & 0x7;
    u32 cab = (mux1 >> 3) & 0x7;
    u32 cad = mux1 & 0x7;

    return (ca == (a & 0xF)) && (cb == (b & 0xF)) && (cc == (c & 0x1F)) && (cd == (d & 0x7)) &&
           (caa == (aa & 0x7)) && (cab == (ab & 0x7)) && (cac == (ac & 0x7)) && (cad == (ad & 0x7));
}

static void psp_gfx_dl_apply_combine_effects(PspGfxDlContext* ctx, PspGfxDlCombineMode oldCombineMode,
                                             int oldCombineUsesTextureAlpha) {
    if ((oldCombineMode != ctx->combineMode) && psp_gfx_dl_baked_env_blend_texture_enabled(ctx)) {
        ctx->texture = PspGfxTextureHandle_Null();
        ctx->textureUploadAttempted = 0;
    }
    psp_gfx_dl_mark_effective_material_dirty(ctx);
    if ((oldCombineMode != ctx->combineMode) ||
        (oldCombineUsesTextureAlpha != ctx->combineUsesTextureAlpha)) {
        psp_gfx_dl_mark_material_classification_dirty(ctx);
    }
}

static void psp_gfx_dl_classify_combine(u32 mux0, u32 mux1, PspGfxDlCombineMode* mode, int* usesTextureAlpha) {
    if (psp_gfx_dl_combine_cycle0_matches(mux0, mux1, G_CCMUX_TEXEL0, G_CCMUX_0, G_CCMUX_SHADE,
                                          G_CCMUX_0, G_ACMUX_0, G_ACMUX_0, G_ACMUX_0, G_ACMUX_TEXEL0) &&
        psp_gfx_dl_combine_cycle1_matches(mux0, mux1, G_CCMUX_COMBINED, G_CCMUX_0, G_CCMUX_PRIMITIVE,
                                          G_CCMUX_0, G_ACMUX_COMBINED, G_ACMUX_0, G_ACMUX_PRIMITIVE,
                                          G_ACMUX_0)) {
        *mode = PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA;
        *usesTextureAlpha = 1;
    } else if (psp_gfx_dl_combine_cycle0_matches(mux0, mux1, G_CCMUX_0, G_CCMUX_0, G_CCMUX_0, G_CCMUX_SHADE,
                                          G_ACMUX_0, G_ACMUX_0, G_ACMUX_0, G_ACMUX_SHADE)) {
        *mode = PSP_GFX_DL_COMBINE_SHADE;
        *usesTextureAlpha = 0;
    } else if (psp_gfx_dl_combine_cycle0_matches(mux0, mux1, G_CCMUX_0, G_CCMUX_0, G_CCMUX_0,
                                                 G_CCMUX_PRIMITIVE, G_ACMUX_0, G_ACMUX_0, G_ACMUX_0,
                                                 G_ACMUX_PRIMITIVE)) {
        *mode = PSP_GFX_DL_COMBINE_PRIMITIVE;
        *usesTextureAlpha = 0;
    } else if (psp_gfx_dl_combine_cycle0_matches(mux0, mux1, G_CCMUX_0, G_CCMUX_0, G_CCMUX_0, G_CCMUX_TEXEL0,
                                                 G_ACMUX_0, G_ACMUX_0, G_ACMUX_0, G_ACMUX_SHADE)) {
        *mode = PSP_GFX_DL_COMBINE_DECAL_RGB;
        *usesTextureAlpha = 0;
    } else if (psp_gfx_dl_combine_cycle0_matches(mux0, mux1, G_CCMUX_0, G_CCMUX_0, G_CCMUX_0, G_CCMUX_TEXEL0,
                                                 G_ACMUX_0, G_ACMUX_0, G_ACMUX_0, G_ACMUX_TEXEL0)) {
        *mode = PSP_GFX_DL_COMBINE_DECAL_RGBA;
        *usesTextureAlpha = 1;
    } else if (psp_gfx_dl_combine_cycle0_matches(mux0, mux1, G_CCMUX_TEXEL0, G_CCMUX_0, G_CCMUX_SHADE,
                                                 G_CCMUX_0, G_ACMUX_0, G_ACMUX_0, G_ACMUX_0, G_ACMUX_SHADE)) {
        *mode = PSP_GFX_DL_COMBINE_MODULATE_SHADE_ALPHA;
        *usesTextureAlpha = 0;
    } else if (psp_gfx_dl_combine_cycle0_matches(mux0, mux1, G_CCMUX_TEXEL0, G_CCMUX_0, G_CCMUX_SHADE,
                                                 G_CCMUX_0, G_ACMUX_TEXEL0, G_ACMUX_0, G_ACMUX_SHADE,
                                                 G_ACMUX_0)) {
        *mode = PSP_GFX_DL_COMBINE_MODULATE_SHADE_ALPHA;
        *usesTextureAlpha = 1;
    } else if (psp_gfx_dl_combine_cycle0_matches(mux0, mux1, G_CCMUX_TEXEL0, G_CCMUX_0, G_CCMUX_SHADE,
                                                 G_CCMUX_0, G_ACMUX_0, G_ACMUX_0, G_ACMUX_0, G_ACMUX_TEXEL0)) {
        *mode = PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA;
        *usesTextureAlpha = 1;
    } else if (psp_gfx_dl_combine_cycle0_matches(mux0, mux1, G_CCMUX_TEXEL0, G_CCMUX_0, G_CCMUX_PRIMITIVE,
                                                 G_CCMUX_0, G_ACMUX_0, G_ACMUX_0, G_ACMUX_0,
                                                 G_ACMUX_PRIMITIVE)) {
        *mode = PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA;
        *usesTextureAlpha = 0;
    } else if (psp_gfx_dl_combine_cycle0_matches(mux0, mux1, G_CCMUX_TEXEL0, G_CCMUX_0, G_CCMUX_PRIMITIVE,
                                                 G_CCMUX_0, G_ACMUX_TEXEL0, G_ACMUX_0, G_ACMUX_PRIMITIVE,
                                                 G_ACMUX_0) ||
               psp_gfx_dl_combine_cycle0_matches(mux0, mux1, G_CCMUX_TEXEL0, G_CCMUX_0, G_CCMUX_PRIMITIVE,
                                                 G_CCMUX_0, G_ACMUX_0, G_ACMUX_0, G_ACMUX_0, G_ACMUX_TEXEL0)) {
        *mode = PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA;
        *usesTextureAlpha = 1;
    } else if ((psp_gfx_dl_combine_cycle0_matches(mux0, mux1, G_CCMUX_PRIMITIVE, G_CCMUX_ENVIRONMENT,
                                                  G_CCMUX_TEXEL0, G_CCMUX_ENVIRONMENT, G_ACMUX_TEXEL0,
                                                  G_ACMUX_0, G_ACMUX_PRIMITIVE, G_ACMUX_0) &&
                psp_gfx_dl_combine_cycle1_matches(mux0, mux1, G_CCMUX_PRIMITIVE, G_CCMUX_ENVIRONMENT,
                                                  G_CCMUX_TEXEL0, G_CCMUX_ENVIRONMENT, G_ACMUX_TEXEL0,
                                                  G_ACMUX_0, G_ACMUX_PRIMITIVE, G_ACMUX_0)) ||
               (psp_gfx_dl_combine_cycle0_matches(mux0, mux1, G_CCMUX_PRIMITIVE, G_CCMUX_ENVIRONMENT,
                                                  G_CCMUX_TEXEL0, G_CCMUX_ENVIRONMENT, G_ACMUX_PRIMITIVE,
                                                  G_ACMUX_ENVIRONMENT, G_ACMUX_TEXEL0, G_ACMUX_ENVIRONMENT) &&
                psp_gfx_dl_combine_cycle1_matches(mux0, mux1, G_CCMUX_PRIMITIVE, G_CCMUX_ENVIRONMENT,
                                                  G_CCMUX_TEXEL0, G_CCMUX_ENVIRONMENT, G_ACMUX_PRIMITIVE,
                                                  G_ACMUX_ENVIRONMENT, G_ACMUX_TEXEL0, G_ACMUX_ENVIRONMENT))) {
        *mode = PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND;
        *usesTextureAlpha = 1;
    } else if (psp_gfx_dl_combine_cycle0_matches(mux0, mux1, G_CCMUX_PRIMITIVE, G_CCMUX_ENVIRONMENT,
                                                 G_CCMUX_TEXEL0, G_CCMUX_ENVIRONMENT, G_ACMUX_0, G_ACMUX_0,
                                                 G_ACMUX_0, G_ACMUX_TEXEL0)) {
        // the game always sets a solid primitive alpha for this mode
        *mode = PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND;
        *usesTextureAlpha = 1;
    } else {
        *mode = PSP_GFX_DL_COMBINE_UNKNOWN;
        *usesTextureAlpha = 1;
    }
}

static void psp_gfx_dl_handle_set_combine(PspGfxDlContext* ctx, const Gfx* gfx) {
    u32 mux0 = gfx->words.w0 & 0x00FFFFFF;
    u32 mux1 = gfx->words.w1;
    PspGfxDlCombineMode oldCombineMode = ctx->combineMode;
    int oldCombineUsesTextureAlpha = ctx->combineUsesTextureAlpha;

#if PSP_RENDERER_DIAGNOSTICS
    ctx->combineMux0 = mux0;
    ctx->combineMux1 = mux1;
    psp_gfx_dl_combine_cache_note(mux0, mux1);
#endif

    psp_gfx_dl_classify_combine(mux0, mux1, &ctx->combineMode, &ctx->combineUsesTextureAlpha);
    psp_gfx_dl_apply_combine_effects(ctx, oldCombineMode, oldCombineUsesTextureAlpha);
}

#if PSP_RENDERER_DIAGNOSTICS && PSP_ORIGINAL_FOG
static void psp_gfx_dl_note_fog_transform_sample(PspGfxDlContext* ctx, const Vtx* src,
                                                 const PspGfxDlVertex* out) {
    static const u8 targets[3] = { 32, 128, 224 };
    u32 i;

    if (!ctx->traceActive || !out->state.fields.valid || ((ctx->geometryMode & G_FOG) == 0)) {
        return;
    }
    for (i = 0; i < 3; i++) {
        PspGfxDlFogTransformSample* sample = &ctx->fogTransformSamples[i];
        u32 distance = out->state.fields.fogAlpha > targets[i]
                           ? out->state.fields.fogAlpha - targets[i]
                           : targets[i] - out->state.fields.fogAlpha;

        if (sample->valid && (sample->distance <= distance)) {
            continue;
        }
        sample->valid = 1;
        sample->distance = distance;
        sample->objectX = src->v.ob[0];
        sample->objectY = src->v.ob[1];
        sample->objectZ = src->v.ob[2];
        psp_gfx_dl_mtx_copy(sample->modelview, ctx->alignedMatrices.modelview.m);
        psp_gfx_dl_mtx_copy(sample->projection, ctx->alignedMatrices.projection.m);
        sample->view[0] = out->viewX;
        sample->view[1] = out->viewY;
        sample->view[2] = out->viewZ;
        sample->view[3] = out->viewW;
        sample->clip[0] = out->clipX;
        sample->clip[1] = out->clipY;
        sample->clip[2] = out->clipZ;
        sample->clip[3] = out->clipW;
        sample->fogMul = ctx->fogMul;
        sample->fogOffset = ctx->fogOffset;
        sample->fogAlpha = out->state.fields.fogAlpha;
    }
}
#endif

#ifdef WORLD_GE_WIDE
static unsigned sPspTitaniaLoads;
static int sPspTitaniaCounting;
#endif
static void psp_gfx_dl_load_vertices(PspGfxDlContext* ctx, const Vtx* src, u32 count, s32 v0) {
#ifdef WORLD_GE_WIDE
    if (sPspTitaniaCounting) sPspTitaniaLoads += count;
#endif
    u32 projectionSnapshot;
    u32 i;
    u64 phaseStartUs;
    const n64psp_directional_lightf* lightingLights;
    u32 lightingLightCount;
    n64psp_tnl_output_streams directOutput;

    if (src == NULL) {
        ctx->stats.vertexPointerRejected++;
        return;
    }

    if ((count == 0) || (v0 < 0) || (((u32) v0 + count) > PSP_GFX_DL_MAX_VERTICES)) {
        psp_gfx_dl_count_unsupported(ctx, PSP_GFX_OP_F3D_VTX);
        return;
    }

    PspHwCounterProfile_InnerScopeBegin(PSP_HW_SCOPE_VERTEX);
    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_G_VTX);
    PspProfiler_CountGvtx(count, (ctx->geometryMode & G_LIGHTING) != 0);
#if PSP_GFX_BACKEND_GU
    if (__builtin_expect(sPspGfxDlDeferredSlotsActive, 0)) {
        psp_gfx_dl_deferred_clear(ctx, (u32) v0, count);
    }
#endif

    lightingLights = sPspGfxDlLightingLights;
    lightingLightCount = ctx->lightCount;
    if ((ctx->geometryMode & G_LIGHTING) != 0) {
        psp_gfx_dl_prepare_effective_lights(ctx);
        if (ctx->groupedLightCount != 0) {
            lightingLights = sPspGfxDlGroupedLightingLights;
            lightingLightCount = ctx->groupedLightCount;
        }
    }

#if PSP_RENDERER_DIAGNOSTICS
    ctx->vtxCommandCount++;
    ctx->vtxBatchSizeHistogram[count]++;
    ctx->vtxLightCountHistogram[ctx->lightCount <= 7 ? ctx->lightCount : 7]++;
    if ((ctx->geometryMode & G_LIGHTING) != 0) {
        ctx->litVertexCount += count;
    } else {
        ctx->unlitVertexCount += count;
    }
#endif

    phaseStartUs = PspProfiler_RenderPhaseBegin();
    {

        PspProfiler_RenderPhaseEnd(PSP_PROFILE_PHASE_G_VTX_UNPACK, phaseStartUs);
        phaseStartUs = PspProfiler_RenderPhaseBegin();
        psp_gfx_dl_prepare_batch_matrices(ctx);
        if ((ctx->geometryMode & (G_LIGHTING | G_TEXTURE_GEN)) ==
            (G_LIGHTING | G_TEXTURE_GEN)) {
            n64psp_texgen_snorm8_batch(
                sPspGfxDlTexgenOutput,
                &ctx->alignedMatrices.modelview,
                src,
                (ctx->geometryMode & G_TEXTURE_GEN_LINEAR) != 0
                    ? N64PSP_TEXGEN_LINEAR
                    : N64PSP_TEXGEN_SPHERICAL,
                count
            );
        }
        projectionSnapshot = psp_gfx_dl_prepare_vertex_projection(ctx, count);
        PspProfiler_RenderPhaseEnd(PSP_PROFILE_PHASE_G_VTX_MATRIX_PREPARE, phaseStartUs);
    }

    phaseStartUs = PspProfiler_RenderPhaseBegin();
    {
        PspGfxDlVertex* firstOutput = &ctx->vertices[v0];

        directOutput.view = &firstOutput->viewX;
        directOutput.clip = &firstOutput->clipX;
        directOutput.projected = &firstOutput->x;
        directOutput.lighting = sPspGfxDlLightingOutput;
        directOutput.clip_code = &firstOutput->clipCode;
        directOutput.valid = &firstOutput->state.raw;
        directOutput.vertex_stride = sizeof(*firstOutput);
        directOutput.lighting_stride = sizeof(sPspGfxDlLightingOutput[0]);

        if ((ctx->geometryMode & G_LIGHTING) != 0) {
            n64psp_tnl_transform_project_light_packed_batch(
                &directOutput,
                &ctx->alignedMatrices,
                src,
                lightingLightCount != 0 ? lightingLights : NULL,
                &sPspGfxDlLightingAmbient,
                lightingLightCount,
                ctx->hasProjection,
                count
            );
        } else {
            n64psp_tnl_transform_project_packed_batch(
                &directOutput,
                &ctx->alignedMatrices,
                src,
                ctx->hasProjection,
                count
            );
        }
    }
    PspProfiler_RenderPhaseEnd(PSP_PROFILE_PHASE_G_VTX_TRANSFORM, phaseStartUs);

    phaseStartUs = PspProfiler_RenderPhaseBegin();
    {
        int lit = (ctx->geometryMode & G_LIGHTING) != 0;
        int texgen = (ctx->geometryMode & (G_LIGHTING | G_TEXTURE_GEN)) == (G_LIGHTING | G_TEXTURE_GEN);
        u32 projSerial = ctx->projectionSerial;
        u32 reusedRefs = 0;

        for (i = 0; i < count; i++) {
            const Vtx* in = &src[i];
            PspGfxDlVertex* out = &ctx->vertices[v0 + i];

            if ((out->projectionSnapshot == projectionSnapshot) &&
                (out->projectionSerial == projSerial) &&
                (projectionSnapshot < PSP_GFX_DL_PROJECTION_SNAPSHOTS)) {
                reusedRefs++;
            } else {
                psp_gfx_dl_set_vertex_projection(ctx, out, projectionSnapshot);
            }

#if PSP_ORIGINAL_FOG
            out->state.fields.fogAlpha = psp_gfx_dl_calculate_fog_alpha(ctx, out);
#endif

#if PSP_RENDERER_DIAGNOSTICS && PSP_ORIGINAL_FOG
            psp_gfx_dl_note_fog_transform_sample(ctx, &src[i], out);
#endif

#if PSP_GFX_DL_HOT_STATS
            if (!out->state.fields.valid) {
                ctx->stats.invalidVertexCount++;
            }
#endif
#if PSP_LOG_ENABLED || PSP_RENDERER_DIAGNOSTICS
            else {
                if (!ctx->hasVertexBounds) {
                    ctx->minX = ctx->maxX = out->x;
                    ctx->minY = ctx->maxY = out->y;
                    ctx->minZ = ctx->maxZ = out->z;
                    ctx->hasVertexBounds = 1;
                } else {
                    if (out->x < ctx->minX) ctx->minX = out->x;
                    if (out->x > ctx->maxX) ctx->maxX = out->x;
                    if (out->y < ctx->minY) ctx->minY = out->y;
                    if (out->y > ctx->maxY) ctx->maxY = out->y;
                    if (out->z < ctx->minZ) ctx->minZ = out->z;
                    if (out->z > ctx->maxZ) ctx->maxZ = out->z;
                }
                if ((out->x < -1.0f) || (out->x > 1.0f) || (out->y < -1.0f) || (out->y > 1.0f) ||
                    (out->z < -1.0f) || (out->z > 1.0f)) {
                    ctx->stats.outsideVertexCount++;
                }
            }
#endif
            if (lit) {
                float r = sPspGfxDlLightingOutput[i].x;
                float g = sPspGfxDlLightingOutput[i].y;
                float b = sPspGfxDlLightingOutput[i].z;

                out->r = psp_gfx_dl_remap_lighting(r);
                out->g = psp_gfx_dl_remap_lighting(g);
                out->b = psp_gfx_dl_remap_lighting(b);
#if PSP_LOG_ENABLED || PSP_RENDERER_DIAGNOSTICS
                ctx->lightingVertexCount++;
                if (!ctx->hasLightingRange) {
                    ctx->lightingRawMin = fminf(r, fminf(g, b));
                    ctx->lightingRawMax = fmaxf(r, fmaxf(g, b));
                    ctx->lightingMappedMin = out->r;
                    ctx->lightingMappedMax = out->r;
                    ctx->hasLightingRange = 1;
                } else {
                    ctx->lightingRawMin = fminf(ctx->lightingRawMin, fminf(r, fminf(g, b)));
                    ctx->lightingRawMax = fmaxf(ctx->lightingRawMax, fmaxf(r, fmaxf(g, b)));
                }
                if (out->g < ctx->lightingMappedMin) ctx->lightingMappedMin = out->g;
                if (out->b < ctx->lightingMappedMin) ctx->lightingMappedMin = out->b;
                if (out->r > ctx->lightingMappedMax) ctx->lightingMappedMax = out->r;
                if (out->g > ctx->lightingMappedMax) ctx->lightingMappedMax = out->g;
                if (out->b > ctx->lightingMappedMax) ctx->lightingMappedMax = out->b;
#endif
            } else {
                out->r = psp_gfx_color_transfer_u8(in->v.cn[0]);
                out->g = psp_gfx_color_transfer_u8(in->v.cn[1]);
                out->b = psp_gfx_color_transfer_u8(in->v.cn[2]);
            }
            out->a = in->v.cn[3];
            if (texgen) {
                out->s = sPspGfxDlTexgenOutput[i].s;
                out->t = sPspGfxDlTexgenOutput[i].t;
            } else {
                out->s = in->v.tc[0];
                out->t = in->v.tc[1];
            }
        }
        if (reusedRefs != 0) {
            ctx->projectionSnapshots[projectionSnapshot].refCount -= reusedRefs;
        }
    }
    PspProfiler_RenderPhaseEnd(PSP_PROFILE_PHASE_G_VTX_ATTRIBUTE_COPY, phaseStartUs);

#if PSP_GFX_DL_HOT_STATS || PROFILE_HW_COUNTERS
    /* Loaded vertices normalise counter captures so this add survives without hot stats */
    ctx->stats.vertexCount += count;
#endif
    PspProfiler_CountTransformWork(count,
                                   (ctx->geometryMode & G_LIGHTING) != 0 ? count : 0,
                                   (ctx->geometryMode & G_LIGHTING) != 0 ? count : 0,
                                   (ctx->geometryMode & G_LIGHTING) != 0 ? count : 0,
                                   count,
                                   ctx->hasProjection ? count : 0);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_G_VTX);
    PspHwCounterProfile_InnerScopeEnd(PSP_HW_SCOPE_VERTEX);
}

static void psp_gfx_dl_handle_vtx(PspGfxDlContext* ctx, const Gfx* gfx) {
    psp_gfx_dl_load_vertices(ctx, psp_gfx_dl_resolve_ptr(ctx, gfx->words.w1),
                            (gfx->words.w0 >> 10) & 0x3F, (gfx->words.w0 >> 17) & 0x7F);
}

static void psp_gfx_dl_handle_move_word(PspGfxDlContext* ctx, const Gfx* gfx) {
    u32 offset = (gfx->words.w0 >> 8) & 0xFFFF;
    u32 index = gfx->words.w0 & 0xFF;
    u32 encodedCount;

    if ((index == G_MW_SEGMENT) && ((offset & 3U) == 0)) {
        u32 segment = offset >> 2;

        if (segment < ARRAY_COUNT(ctx->segments)) {
            // later draws would resolve through the old address on a replay
            RUNS_MIXED();
            ctx->segments[segment] = gfx->words.w1;
        }
        return;
    }
    if ((index == G_MW_FOG) && (offset == G_MWO_FOG)) {
    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
        ctx->fogMul = (s16) (gfx->words.w1 >> 16);
        ctx->fogOffset = (s16) gfx->words.w1;
        psp_gfx_dl_mark_effective_fog_dirty(ctx);
        return;
    }
    if ((index != G_MW_NUMLIGHT) || (offset != G_MWO_NUMLIGHT)) {
        return;
    }

    encodedCount = (gfx->words.w1 & 0x7FFFFFFF) / 32U;
    encodedCount = (encodedCount > 0) ? (encodedCount - 1) : 0;
    if (encodedCount > 7) {
        encodedCount = 7;
    }
    if (ctx->lightCount != encodedCount) {
        ctx->lightCount = encodedCount;
        ctx->lightingStateDirty = 1;
    }
}

static void psp_gfx_dl_handle_other_mode_l(PspGfxDlContext* ctx, const Gfx* gfx) {
    u32 shift = (gfx->words.w0 >> 8) & 0xFF;
    u32 length = gfx->words.w0 & 0xFF;
    u32 mask;
    u32 oldMaterialClass;

    if ((length == 0) || (shift >= 32) || (length > (32 - shift))) {
        psp_gfx_dl_count_unsupported(ctx, PSP_GFX_OP_F3D_SETOTHERMODE_L);
        return;
    }
    mask = (length == 32) ? 0xFFFFFFFFU : (((1U << length) - 1U) << shift);
    oldMaterialClass = psp_gfx_dl_material_class_other_mode_l(ctx->otherModeL);
    if (psp_gfx_dl_texture_barrier_has_pending(ctx) &&
        (((ctx->otherModeL ^ gfx->words.w1) & mask &
          (0xC0000000U | 3U | CVG_X_ALPHA | FORCE_BL | Z_UPD)) != 0)) {
        psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    }
    ctx->otherModeL = (ctx->otherModeL & ~mask) | (gfx->words.w1 & mask);
    psp_gfx_dl_mark_effective_state_dirty(ctx);
    if (oldMaterialClass != psp_gfx_dl_material_class_other_mode_l(ctx->otherModeL)) {
        psp_gfx_dl_mark_material_classification_dirty(ctx);
    }
}

static void psp_gfx_dl_handle_other_mode_h(PspGfxDlContext* ctx, const Gfx* gfx) {
    u32 shift = (gfx->words.w0 >> 8) & 0xFF;
    u32 length = gfx->words.w0 & 0xFF;
    u32 mask;
    u32 oldMaterialClass;

    if ((length == 0) || (shift >= 32) || (length > (32 - shift))) {
        psp_gfx_dl_count_unsupported(ctx, PSP_GFX_OP_F3D_SETOTHERMODE_H);
        return;
    }
    mask = (length == 32) ? 0xFFFFFFFFU : (((1U << length) - 1U) << shift);
    oldMaterialClass = psp_gfx_dl_material_class_other_mode_h(ctx->otherModeH);
    ctx->otherModeH = (ctx->otherModeH & ~mask) | (gfx->words.w1 & mask);
    if ((mask & ((3U << G_MDSFT_CYCLETYPE) | (3U << G_MDSFT_TEXTFILT))) != 0) {
        psp_gfx_dl_mark_effective_material_dirty(ctx);
        if (oldMaterialClass != psp_gfx_dl_material_class_other_mode_h(ctx->otherModeH)) {
            psp_gfx_dl_mark_material_classification_dirty(ctx);
        }
    }
}

static void psp_gfx_dl_handle_geometry_mode(PspGfxDlContext* ctx, const Gfx* gfx, int set) {
    u32 nextGeometryMode;

    if (set) {
        nextGeometryMode = ctx->geometryMode | gfx->words.w1;
    } else {
        nextGeometryMode = ctx->geometryMode & ~gfx->words.w1;
    }
    ctx->geometryMode = nextGeometryMode;
    psp_gfx_dl_mark_effective_material_dirty(ctx);
    psp_gfx_dl_mark_effective_depth_dirty(ctx);
}

static void psp_gfx_dl_handle_texture(PspGfxDlContext* ctx, const Gfx* gfx) {
    int enabled = (gfx->words.w0 & 0xFF) != G_OFF;

    if (psp_gfx_dl_texture_barrier_has_pending(ctx) && (ctx->textureEnabled != enabled)) {
        psp_gfx_dl_flush_texture_change(ctx, PSP_PROFILE_TEXTURE_FLUSH_TEXTURE_ENABLE);
    }
    ctx->textureEnabled = enabled;
    ctx->textureScaleS = (gfx->words.w1 >> 16) & 0xFFFF;
    ctx->textureScaleT = gfx->words.w1 & 0xFFFF;
    ctx->textureUvCoefficientsDirty = 1;
    psp_gfx_dl_mark_effective_material_dirty(ctx);
}

static void psp_gfx_dl_set_texture_image(PspGfxDlContext* ctx, const void* image, u32 format, u32 size) {
    u32 oldFormat = ctx->textureFormat;
    u32 oldSize = ctx->textureSize;
    int oldTrainingBackdrop = psp_gfx_dl_is_training_backdrop_texture(ctx->textureImage);

    ctx->textureFormat = format;
    ctx->textureSize = size;
    ctx->textureImage = image;
    ctx->texture = PspGfxTextureHandle_Null();
    ctx->textureUploadWidth = 0;
    ctx->textureUploadHeight = 0;
    ctx->textureUploadX = 0;
    ctx->textureUploadY = 0;
    ctx->textureUploadAttempted = 0;
    ctx->textureUvCoefficientsDirty = 1;
    psp_gfx_dl_mark_effective_material_dirty(ctx);
    if ((oldFormat != ctx->textureFormat) || (oldSize != ctx->textureSize) ||
        (oldTrainingBackdrop != psp_gfx_dl_is_training_backdrop_texture(ctx->textureImage))) {
        psp_gfx_dl_mark_material_classification_dirty(ctx);
    }
}

static void psp_gfx_dl_handle_set_texture_image(PspGfxDlContext* ctx, const Gfx* gfx) {
    psp_gfx_dl_set_texture_image(ctx, psp_gfx_dl_resolve_ptr(ctx, gfx->words.w1),
                                (gfx->words.w0 >> 21) & 0x7, (gfx->words.w0 >> 19) & 0x3);
}

static void psp_gfx_dl_handle_set_color_image(PspGfxDlContext* ctx, const Gfx* gfx) {
    const void* image = psp_gfx_dl_resolve_ptr(ctx, gfx->words.w1);

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    ctx->colorImageFormat = (gfx->words.w0 >> 21) & 0x7;
    ctx->colorImageSize = (gfx->words.w0 >> 19) & 0x3;
    ctx->colorImageWidth = (gfx->words.w0 & 0xFFF) + 1U;
    ctx->colorImage = image;
    ctx->colorImageIsDisplay = psp_gfx_dl_is_display_color_image(image);
}

static void psp_gfx_dl_handle_load_tlut(PspGfxDlContext* ctx) {
    if ((ctx->textureFormat == G_IM_FMT_RGBA) && (ctx->textureSize == G_IM_SIZ_16b) &&
        (ctx->textureImage != NULL)) {
        ctx->texturePalette = (const u16*) ctx->textureImage;
        ctx->textureUploadAttempted = 0;
        psp_gfx_dl_mark_effective_material_dirty(ctx);
    }
}

static void psp_gfx_dl_set_render_tile(PspGfxDlContext* ctx, u32 format, u32 size, u32 palette,
                                      u32 cmt, u32 maskT, u32 cms, u32 maskS, u32 shiftT, u32 shiftS) {
    int oldMirrorS = ((ctx->textureCms & G_TX_MIRROR) != 0) && (ctx->textureMaskS != G_TX_NOMASK);
    int oldMirrorT = ((ctx->textureCmt & G_TX_MIRROR) != 0) && (ctx->textureMaskT != G_TX_NOMASK);
    u32 oldFormat = ctx->textureFormat;
    u32 oldSize = ctx->textureSize;

    ctx->textureFormat = format;
    ctx->textureSize = size;
    ctx->texturePaletteIndex = palette;
    ctx->textureCmt = cmt;
    ctx->textureMaskT = maskT;
    ctx->textureCms = cms;
    ctx->textureMaskS = maskS;
    if ((oldMirrorS != (((ctx->textureCms & G_TX_MIRROR) != 0) && (ctx->textureMaskS != G_TX_NOMASK))) ||
        (oldMirrorT != (((ctx->textureCmt & G_TX_MIRROR) != 0) && (ctx->textureMaskT != G_TX_NOMASK)))) {
        ctx->texture = PspGfxTextureHandle_Null();
    }
#if PSP_RENDERER_DIAGNOSTICS
    ctx->textureShiftT = shiftT;
    ctx->textureShiftS = shiftS;
#else
    (void) shiftT;
    (void) shiftS;
#endif
    ctx->textureUploadAttempted = 0;
    psp_gfx_dl_mark_effective_material_dirty(ctx);
    if ((oldFormat != ctx->textureFormat) || (oldSize != ctx->textureSize)) {
        psp_gfx_dl_mark_material_classification_dirty(ctx);
    }
}

static void psp_gfx_dl_handle_set_tile(PspGfxDlContext* ctx, const Gfx* gfx) {
    u32 w0 = gfx->words.w0;
    u32 w1 = gfx->words.w1;

    if (((w1 >> 24) & 0x7) == G_TX_RENDERTILE) {
        psp_gfx_dl_set_render_tile(ctx, (w0 >> 21) & 0x7, (w0 >> 19) & 0x3, (w1 >> 20) & 0xF,
                                   (w1 >> 18) & 0x3, (w1 >> 14) & 0xF, (w1 >> 8) & 0x3,
                                   (w1 >> 4) & 0xF, (w1 >> 10) & 0xF, w1 & 0xF);
    }
}

static int psp_gfx_dl_prepare_texture(PspGfxDlContext* ctx, int premultiply) {
    int result;
    int hit = 0;
    int supported = 1;
    PspHwTextureCacheClass cache = PSP_HW_TEXTURE_CACHE_COUNT;
    PspGfxTextureRequest request = { 0 };
    PspGfxTextureResult textureResult = { 0 };
    int mirrorS;
    int mirrorT;
    u32 feasibilityKey;

#if PROFILE_TRIVIAL_REJECTS
    if (ctx->trivialRejectDiagnosticActive) {
        PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_TEXTURE_PREPARE_CALLS, 1);
    }
#endif
    if (PspGfxTextureHandle_IsValid(ctx->texture)) {
        return 1;
    }
    if (ctx->textureUploadAttempted) {
        /* Already attempted this generation; avoid retrying on every subsequent triangle. */
        return 0;
    }
    if (ctx->textureImage == NULL) {
        return 0;
    }
    if ((ctx->textureWidth == 0) || (ctx->textureHeight == 0)) {
        return 0;
    }
    if ((ctx->textureFormat == G_IM_FMT_CI) && (ctx->texturePalette == NULL)) {
        return 0;
    }

    mirrorS = ((ctx->textureCms & G_TX_MIRROR) != 0) && (ctx->textureMaskS != G_TX_NOMASK);
    mirrorT = ((ctx->textureCmt & G_TX_MIRROR) != 0) && (ctx->textureMaskT != G_TX_NOMASK);
    request.pixels = ctx->textureImage;
    request.width = ctx->textureWidth;
    request.height = ctx->textureHeight;
    request.premultiply = premultiply;
    request.mirrorS = mirrorS;
    request.mirrorT = mirrorT;
    if ((ctx->textureFormat == G_IM_FMT_CI) && (ctx->textureSize == G_IM_SIZ_8b)) {
        request.format = PSP_GFX_TEXTURE_CI8;
        request.palette = ctx->texturePalette;
        cache = PSP_HW_TEXTURE_CACHE_CI8;
    } else if ((ctx->textureFormat == G_IM_FMT_CI) && (ctx->textureSize == G_IM_SIZ_4b)) {
        request.format = PSP_GFX_TEXTURE_CI4;
        request.palette = ctx->texturePalette + (ctx->texturePaletteIndex * 16);
        cache = PSP_HW_TEXTURE_CACHE_CONVERTED;
    } else if ((ctx->textureFormat == G_IM_FMT_RGBA) && (ctx->textureSize == G_IM_SIZ_16b)) {
        request.format = PSP_GFX_TEXTURE_RGBA16;
        cache = PSP_HW_TEXTURE_CACHE_RGBA16;
    } else if ((ctx->textureFormat == G_IM_FMT_RGBA) && (ctx->textureSize == G_IM_SIZ_32b)) {
        request.format = PSP_GFX_TEXTURE_RGBA32;
        request.envBlend = psp_gfx_dl_baked_env_blend_texture_enabled(ctx);
        if (request.envBlend) {
            request.premultiply = 0;
            request.primitiveColor = psp_gfx_dl_primitive_color(ctx) & 0x00FFFFFFU;
            request.environmentColor = psp_gfx_dl_environment_color(ctx) & 0x00FFFFFFU;
        }
        cache = PSP_HW_TEXTURE_CACHE_RGBA32;
    } else if ((ctx->textureFormat == G_IM_FMT_IA) && (ctx->textureSize == G_IM_SIZ_8b)) {
        request.format = PSP_GFX_TEXTURE_IA8;
        request.envBlend = psp_gfx_dl_baked_env_blend_texture_enabled(ctx);
        request.softCoverage = !request.envBlend && psp_gfx_dl_soft_coverage_texture_enabled(ctx);
        if (request.envBlend) {
            request.primitiveColor = psp_gfx_dl_primitive_color(ctx) & 0x00FFFFFFU;
            request.environmentColor = psp_gfx_dl_environment_color(ctx) & 0x00FFFFFFU;
        }
        cache = PSP_HW_TEXTURE_CACHE_CONVERTED;
    } else if ((ctx->textureFormat == G_IM_FMT_IA) && (ctx->textureSize == G_IM_SIZ_16b)) {
        request.format = PSP_GFX_TEXTURE_IA16;
        request.softCoverage = psp_gfx_dl_soft_coverage_texture_enabled(ctx);
        cache = PSP_HW_TEXTURE_CACHE_CONVERTED;
    } else {
        supported = 0;
    }

    feasibilityKey = 2166136261U;
    feasibilityKey = (feasibilityKey ^ ctx->textureWidth) * 16777619U;
    feasibilityKey = (feasibilityKey ^ ctx->textureHeight) * 16777619U;
    feasibilityKey = (feasibilityKey ^ (u32) mirrorS) * 16777619U;
    feasibilityKey = (feasibilityKey ^ (u32) mirrorT) * 16777619U;
    if (feasibilityKey != ctx->textureMirrorFeasibilityKey) {
        ctx->textureMirrorFeasibilityKey = feasibilityKey;
        ctx->textureMirrorFallback = (mirrorS || mirrorT) && !PspGfxBackend_TextureSupported(&request);
        if (ctx->textureMirrorFallback) {
            PspProfiler_CountMirrorEncodedTexture(mirrorS, mirrorT, 0, 0, 0, 0, 1, 0, 0, 0);
        }
    }
    request.mirrorS = !ctx->textureMirrorFallback && mirrorS;
    request.mirrorT = !ctx->textureMirrorFallback && mirrorT;

    ctx->textureUploadAttempted = 1;
    PspHwCounterProfile_InnerScopeBegin(PSP_HW_SCOPE_TEXTURE);
    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_TEXTURE_PREPARE);
    if (supported) {
        unsigned lookupStart = HUD_START();
        HUD_COUNT(prepares);
        hit = PspGfxBackend_FindTexture(&request, &textureResult);
        HUD_TIME(lookupUs, lookupStart);
        if (!hit) {
            psp_gfx_dl_flush_texture_change(ctx, PSP_PROFILE_TEXTURE_FLUSH_CACHE_MISS_UPLOAD);
            unsigned convertStart = HUD_START();
            HUD_COUNT(converts);
            PspGfxBackend_CreateTexture(&request, &textureResult);
#ifdef WORLD_HUD_CAPTURE
            if (convertStart) {
                unsigned elapsed = sceKernelGetSystemTimeLow() - convertStart;
                gHudCapture.convertUs += elapsed;
                if (elapsed > gHudCapture.largestUploadUs) {
                    gHudCapture.largestUploadUs = elapsed;
                    gHudCapture.largestUpload = (unsigned)(uintptr_t)ctx->textureImage;
                }
            }
#endif
            (void) convertStart;
        }
        ctx->texture = textureResult.handle;
        ctx->textureUploadWidth = textureResult.uploadWidth;
        ctx->textureUploadHeight = textureResult.uploadHeight;
        ctx->textureUploadX = textureResult.uploadX;
        ctx->textureUploadY = textureResult.uploadY;
    }
    ctx->textureUvCoefficientsDirty = 1;
    if (supported && PspGfxTextureHandle_IsValid(ctx->texture)) {
        ctx->stats.textureCount++;
        if ((ctx->textureFormat == G_IM_FMT_CI) && (ctx->textureSize == G_IM_SIZ_4b)) {
            ctx->stats.ci4TextureCount++;
        } else if ((ctx->textureFormat == G_IM_FMT_RGBA) && (ctx->textureSize == G_IM_SIZ_16b)) {
            ctx->stats.rgba16TextureCount++;
        } else if ((ctx->textureFormat == G_IM_FMT_RGBA) && (ctx->textureSize == G_IM_SIZ_32b)) {
            ctx->stats.rgba32TextureCount++;
        } else if ((ctx->textureFormat == G_IM_FMT_IA) && (ctx->textureSize == G_IM_SIZ_8b)) {
            ctx->stats.ia8TextureCount++;
        } else if ((ctx->textureFormat == G_IM_FMT_IA) && (ctx->textureSize == G_IM_SIZ_16b)) {
            ctx->stats.ia16TextureCount++;
        }
        result = 1;
    } else {
        if (supported) {
            ctx->stats.textureRejected++;
        } else {
            ctx->stats.textureRejected++;
        }
        result = 0;
    }
    if (cache != PSP_HW_TEXTURE_CACHE_COUNT) {
        PspHwCounterProfile_CountTextureCacheLookup(cache, hit);
        if (!hit && PspGfxTextureHandle_IsValid(ctx->texture)) {
            PspHwCounterProfile_CountTextureUpload(cache, ctx->textureUploadWidth * ctx->textureUploadHeight * 4U);
        }
    }
#if PROFILE_TRIVIAL_REJECTS
    if (ctx->trivialRejectDiagnosticActive && supported) {
        if (hit) {
            PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_TEXTURE_CACHE_HITS, 1);
        } else {
            PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_TEXTURE_CACHE_MISSES, 1);
            if (PspGfxTextureHandle_IsValid(ctx->texture)) {
                u32 bytesUploaded = ctx->textureUploadWidth * ctx->textureUploadHeight * 4U;

                PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_TEXTURE_DECODES, 1);
                PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_TEXTURE_UPLOADS, 1);
                PspProfiler_CountTrivialRejectCost(PSP_PROFILE_TRIVIAL_REJECT_COST_TEXTURE_BYTES_UPLOADED,
                                                   bytesUploaded);
            }
        }
    }
#endif
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_TEXTURE_PREPARE);
    PspHwCounterProfile_InnerScopeEnd(PSP_HW_SCOPE_TEXTURE);
    return result;
}

static void psp_gfx_dl_set_render_tile_size(PspGfxDlContext* ctx, u32 uls, u32 ult, u32 lrs, u32 lrt) {
    ctx->textureTileUls = uls;
    ctx->textureTileUlt = ult;
    /*
     * textureWidth/Height intentionally ignore uls/ult: for the ground/water
     * scroll technique (fox_bg.c gDPSetupTile) and the fox_end2.c ending
     * scroll, lrs/lrt are held constant at (width-1)<<2 while uls/ult alone
     * carry the scroll phase, so (lrs-uls) is not the tile's real pixel
     * width -- it would shrink toward zero as the scroll phase advances.
     * Every static asset in the codebase issues G_SETTILESIZE with
     * uls=ult=0, so this is equivalent to (lrs-uls) for all of them anyway.
     */
    ctx->textureWidth = (lrs >> G_TEXTURE_IMAGE_FRAC) + 1;
    ctx->textureHeight = (lrt >> G_TEXTURE_IMAGE_FRAC) + 1;
    ctx->textureUploadAttempted = 0;
    ctx->textureUvCoefficientsDirty = 1;
    // Resolve textures when geometry consumes them after pending material changes
    psp_gfx_dl_mark_effective_material_dirty(ctx);
}

static void psp_gfx_dl_handle_set_tile_size(PspGfxDlContext* ctx, const Gfx* gfx) {
    if (((gfx->words.w1 >> 24) & 0x7) == G_TX_RENDERTILE) {
        psp_gfx_dl_set_render_tile_size(ctx, (gfx->words.w0 >> 12) & 0xFFF, gfx->words.w0 & 0xFFF,
                                        (gfx->words.w1 >> 12) & 0xFFF, gfx->words.w1 & 0xFFF);
    }
}

#if PSP_GFX_BACKEND_GU
#include "src/psp/gfx/gfx_psp_radio_glyph.inc.c"

static __attribute__((noinline)) void psp_gfx_dl_submit_hud_gauges(PspGfxDlContext* ctx, const Gfx* record) {
    PspGfxDrawState state = { 0 };
    u32 count = record->words.w0 & 0xFFFF;
    u32 width, height;
    const void* atlas = PspHudGauges_Atlas(&width, &height);

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
    state.texture = PspGfxGuTexture_Resident(atlas, width, height, GU_PSM_8888);
    state.textureEnv = PSP_GFX_TEX_MODULATE;
    state.blend = 1;
    state.pretransformed = 1;
    state.viewport = ctx->viewportPolicy;
    PspGfxBackendGu_DrawPersistentSprites((const PspGfxVertex*) record->words.w1, count, &state);
    ctx->stats.textureRectangleCount += count / 2;
}
#endif

#include "src/psp/gfx/gfx_psp_native_assets.inc.c"
#if PSP_GFX_BACKEND_GU
#include "src/psp/gfx/gfx_psp_replay_runs.inc.c"
#endif
#include "src/psp/gfx/gfx_psp_retained_mesh.inc.c"

static void psp_gfx_dl_set_hud_anchor(const Gfx* param) {
    PspGfxBackend_SetHudAnchor((s16) (param->words.w1 >> 16), (s16) param->words.w1);
}

static int psp_gfx_dl_run_internal(PspGfxDlContext* ctx, const Gfx* dl, u32 depth);

#if PSP_GFX_BACKEND_GU && !defined(WORLD_GE_LEGACY)
#include "src/psp/gfx/gfx_psp_titania.inc.c"
#include "src/psp/gfx/gfx_psp_dynafloor.inc.c"
#endif

#if PSP_GFX_BACKEND_GU && !PROFILE_HW_COUNTERS
#include "gfx_psp_radar.inc.c"
#endif

#if PSP_GFX_BACKEND_GU
#include "gfx_psp_aquas_particles.inc.c"
#include "gfx_psp_titania_dust.inc.c"
#include "gfx_psp_skinned.inc.c"
#include "src/psp/gfx/gfx_psp_retained_chain.inc.c"
#endif

#if PSP_GFX_BACKEND_GU && !PROFILE_HW_COUNTERS
enum { PSP_IA_ROW_LIST = 10, PSP_IA_ROW_LIMIT = 48 };

static int psp_gfx_dl_match_ia_row(const Gfx* cmd, const Gfx* load, u32 source, u32 xy, u32 right) {
    unsigned i;

    if (cmd->words.w0 != load->words.w0 || cmd->words.w1 != source) return 0;
    for (i = 1; i < 7; i++) {
        if (cmd[i].words.w0 != load[i].words.w0 || cmd[i].words.w1 != load[i].words.w1) return 0;
    }
    return cmd[7].words.w0 == ((G_TEXRECT << 24) | right) && cmd[7].words.w1 == xy &&
           psp_gfx_dl_opcode(cmd + 8) == PSP_GFX_OP_F3D_RDPHALF_1 && !cmd[8].words.w1 &&
           psp_gfx_dl_opcode(cmd + 9) == PSP_GFX_OP_F3D_RDPHALF_2 && cmd[9].words.w1 == 0x04000400;
}

static unsigned psp_gfx_dl_submit_ia_rows(PspGfxDlContext* ctx, const Gfx* cmd) {
    Gfx load[7], *out = load;
    PspGfxTextureResult result = {0};
    unsigned remaining = (PSP_GFX_DL_MAX_COMMANDS - ctx->stats.commandCount + 1) / PSP_IA_ROW_LIST;
    unsigned count = 0;
    unsigned row;
    u32 source = cmd->words.w1;
    u32 xy, right, width;
    float x0, y0, x1, u0, u1;

    if (((cmd->words.w0 >> 21) & 7) != G_IM_FMT_IA || !PSP_IS_NATIVE_PTR(source) ||
        !PspGfxBackend_IsGu() || !PspSettings_UseFastGraphics()
#ifdef WORLD_HUD_CAPTURE
        || !gHudNative
#endif
        || remaining < 4 || ctx->combineMode == PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND ||
        (ctx->hudWidgetActive && (ctx->hudWidget.scale_x <= 0.0f || ctx->hudWidget.scale_y <= 0.0f))) return 0;
    if (psp_gfx_dl_opcode(cmd + 1) != G_SETTILE || psp_gfx_dl_opcode(cmd + 2) != G_RDPLOADSYNC ||
        psp_gfx_dl_opcode(cmd + 3) != G_LOADBLOCK || psp_gfx_dl_opcode(cmd + 4) != G_RDPPIPESYNC ||
        psp_gfx_dl_opcode(cmd + 5) != G_SETTILE || psp_gfx_dl_opcode(cmd + 6) != G_SETTILESIZE ||
        psp_gfx_dl_opcode(cmd + 7) != G_TEXRECT) return 0;
    xy = cmd[7].words.w1;
    right = cmd[7].words.w0 & 0x00ffffffU;
    if (xy >> 24 || (right & 0xfff) != (xy & 0xfff) + 4 ||
        (right >> 12) <= (xy >> 12)) return 0;
    width = ((right >> 12) - (xy >> 12)) / 4;
    if (width < 8 || width > 256 || (width & 7) ||
        (right >> 12) - (xy >> 12) != width * 4 || ((xy ^ right) & 0x00800000U)) return 0;

    gDPLoadTextureBlock(out++, NULL, G_IM_FMT_IA, G_IM_SIZ_8b, width, 1, 0, G_TX_WRAP, G_TX_WRAP,
                        G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
    if (remaining > PSP_IA_ROW_LIMIT) remaining = PSP_IA_ROW_LIMIT;
    while (count < remaining && (right & 0xfff) + count * 4 < 0x1000 &&
           psp_gfx_dl_match_ia_row(cmd + count * PSP_IA_ROW_LIST, load, source + count * width,
                                   xy + count * 4, right + count * 4)) {
        count++;
    }
    if (count < 4) return 0;

    PspGfxTextureRequest request = {
        .pixels = (const void*)source, .width = width, .height = count, .format = PSP_GFX_TEXTURE_IA8,
        .softCoverage = psp_gfx_dl_soft_coverage_material(ctx),
    };
    unsigned lookupStart = HUD_START();
    HUD_COUNT(prepares);
    int hit = PspGfxBackend_FindTexture(&request, &result);
    HUD_TIME(lookupUs, lookupStart);
    if (!hit) {
        psp_gfx_dl_flush_texture_change(ctx, PSP_PROFILE_TEXTURE_FLUSH_CACHE_MISS_UPLOAD);
        unsigned start = HUD_START();
        HUD_COUNT(converts);
        int created = PspGfxBackend_CreateTexture(&request, &result);
        HUD_TIME(convertUs, start);
        if (!created) return 0;
    }

    // Restore the last row as the inherited texture state
    const Gfx* last = cmd + (count - 1) * PSP_IA_ROW_LIST;
    psp_gfx_dl_handle_set_texture_image(ctx, last);
    psp_gfx_dl_handle_set_tile(ctx, last + 5);
    psp_gfx_dl_handle_set_tile_size(ctx, last + 6);
    psp_gfx_dl_set_batch_sprites(ctx, 1);
    psp_gfx_dl_set_batch_depth(ctx, 0, 0, 0);
    psp_gfx_dl_set_batch_fog(ctx, 0, NULL);
    psp_gfx_dl_set_batch_transform(ctx, 1, 1, 0, NULL);
    psp_gfx_dl_set_batch_texture(ctx, result.handle, PSP_GFX_TEX_MODULATE, 0, ctx->combineMode,
                                 psp_gfx_dl_primitive_color(ctx), psp_gfx_dl_environment_color(ctx),
                                 PSP_GFX_WRAP_CLAMP, PSP_GFX_WRAP_CLAMP, psp_gfx_dl_alpha_test_enabled(ctx),
                                 psp_gfx_dl_blend_enabled(ctx), 0,
                                 psp_gfx_dl_effective_point_filter(ctx) || ctx->uiLayout == PSP_GFX_DL_UI_LAYOUT_NATIVE);
    psp_gfx_dl_mark_effective_state_dirty(ctx);

    s32 x = xy >> 12;
    if (ctx->uiLayout != PSP_GFX_DL_UI_LAYOUT_AUTO && (x & 0x800)) x -= 0x1000;
    x0 = x * 0.25f;
    x1 = x0 + width;
    y0 = (xy & 0xfff) * 0.25f;
    u0 = (float)result.uploadX / result.uploadWidth;
    u1 = (float)(result.uploadX + width) / result.uploadWidth;
    unsigned emitStart = HUD_START();
    for (row = 0; row < count; row++) {
        // Sample each row at its centre to avoid filtering into adjacent rows
        float t = (result.uploadY + row + 0.5f) / result.uploadHeight;
        psp_gfx_dl_emit_sprite_pair(ctx, x0, y0 + row, x1, y0 + row + 1, u0, t, u1, t);
    }
    HUD_TIME(emitUs, emitStart);
#ifdef WORLD_HUD_CAPTURE
    if (gHudCaptureEnabled) {
        gHudCapture.rectangles += count;
        gHudCapture.sprites += count;
        gHudCapture.stripRows += count;
    }
#endif
    ctx->stats.textureRectangleCount += count;
    ctx->stats.commandCount += count * PSP_IA_ROW_LIST - 1;
    return count * PSP_IA_ROW_LIST;
}
#endif

#if !PROFILE_HW_COUNTERS && !PSP_RENDERER_DIAGNOSTICS
typedef struct {
    u32 clearGeom;
    u32 setGeom;
    u32 otherModeLMask;
    u32 otherModeLVal;
    u32 otherModeHMask;
    u32 otherModeHVal;
    u16 texScaleS;
    u16 texScaleT;
    u8 texEnabled;
    u8 hasTex;
    u8 hasCombine;
    u8 combineMode;
    u8 combineUsesTextureAlpha;
    u8 commands;
    u8 valid;
} PspGfxDlRcpSetupEntry;

static PspGfxDlRcpSetupEntry sPspGfxDlRcpSetupTable[SETUPDL_MAX];
static int sPspGfxDlRcpSetupReady;

static void psp_gfx_dl_init_rcp_setup_table(void) {
    u32 row;

    for (row = 0; row < SETUPDL_MAX; row++) {
        PspGfxDlRcpSetupEntry* entry = &sPspGfxDlRcpSetupTable[row];
        u32 i;
        int ok = 0;

        *entry = (PspGfxDlRcpSetupEntry) { 0 };
        for (i = 0; i < 9; i++) {
            const Gfx* cmd = &gRcpSetupDLs[row][i];
            u8 op = psp_gfx_dl_opcode(cmd);

            if (psp_gfx_dl_is_end(op)) {
                entry->commands = (u8) (i + 1);
                ok = 1;
                break;
            }
            if (op == G_RDPPIPESYNC) {
                continue;
            } else if (op == PSP_GFX_OP_F3D_CLEARGEOMETRYMODE) {
                entry->clearGeom |= cmd->words.w1;
                entry->setGeom &= ~cmd->words.w1;
            } else if (op == PSP_GFX_OP_F3D_SETGEOMETRYMODE) {
                entry->setGeom |= cmd->words.w1;
            } else if (op == PSP_GFX_OP_F3D_TEXTURE) {
                entry->hasTex = 1;
                entry->texEnabled = (cmd->words.w0 & 0xFF) != G_OFF;
                entry->texScaleS = (u16) ((cmd->words.w1 >> 16) & 0xFFFF);
                entry->texScaleT = (u16) (cmd->words.w1 & 0xFFFF);
            } else if (op == G_SETCOMBINE) {
                PspGfxDlCombineMode mode;
                int usesAlpha;

                psp_gfx_dl_classify_combine(cmd->words.w0 & 0x00FFFFFF, cmd->words.w1, &mode, &usesAlpha);
                entry->hasCombine = 1;
                entry->combineMode = (u8) mode;
                entry->combineUsesTextureAlpha = (u8) usesAlpha;
            } else if (op == PSP_GFX_OP_F3D_SETOTHERMODE_L) {
                u32 shift = (cmd->words.w0 >> 8) & 0xFF;
                u32 length = cmd->words.w0 & 0xFF;
                u32 mask;

                if ((length == 0) || (shift >= 32) || (length > (32 - shift))) break;
                mask = (length == 32) ? 0xFFFFFFFFU : (((1U << length) - 1U) << shift);
                entry->otherModeLMask |= mask;
                entry->otherModeLVal = (entry->otherModeLVal & ~mask) | (cmd->words.w1 & mask);
            } else if (op == PSP_GFX_OP_F3D_SETOTHERMODE_H) {
                u32 shift = (cmd->words.w0 >> 8) & 0xFF;
                u32 length = cmd->words.w0 & 0xFF;
                u32 mask;

                if ((length == 0) || (shift >= 32) || (length > (32 - shift))) break;
                mask = (length == 32) ? 0xFFFFFFFFU : (((1U << length) - 1U) << shift);
                entry->otherModeHMask |= mask;
                entry->otherModeHVal = (entry->otherModeHVal & ~mask) | (cmd->words.w1 & mask);
            } else {
                break;
            }
        }
        entry->valid = (u8) ok;
    }
    sPspGfxDlRcpSetupReady = 1;
}

static int psp_gfx_dl_try_rcp_setup(PspGfxDlContext* ctx, const Gfx* child, u32 depth) {
    uintptr_t offset = (uintptr_t) child - (uintptr_t) gRcpSetupDLs;
    u32 row;
    const PspGfxDlRcpSetupEntry* entry;
    u32 nextGeom;
    u32 nextOtherL;
    u32 nextOtherH;

    if ((offset >= sizeof(gRcpSetupDLs)) || ((offset % sizeof(gRcpSetupDLs[0])) != 0)) {
        return 0;
    }
    if (!sPspGfxDlRcpSetupReady) {
        psp_gfx_dl_init_rcp_setup_table();
    }
    row = (u32) (offset / sizeof(gRcpSetupDLs[0]));
    entry = &sPspGfxDlRcpSetupTable[row];
    if (!entry->valid || (depth >= PSP_GFX_DL_MAX_DEPTH) ||
        (ctx->stats.commandCount > PSP_GFX_DL_MAX_COMMANDS - entry->commands)) {
        return 0;
    }
    if (depth > ctx->stats.maxDepthReached) {
        ctx->stats.maxDepthReached = depth;
    }
    ctx->stats.commandCount += entry->commands;

    if (entry->hasTex) {
        if (psp_gfx_dl_texture_barrier_has_pending(ctx) && (ctx->textureEnabled != entry->texEnabled)) {
            psp_gfx_dl_flush_texture_change(ctx, PSP_PROFILE_TEXTURE_FLUSH_TEXTURE_ENABLE);
        }
        if ((ctx->textureEnabled != entry->texEnabled) || (ctx->textureScaleS != entry->texScaleS) ||
            (ctx->textureScaleT != entry->texScaleT)) {
            ctx->textureEnabled = entry->texEnabled;
            ctx->textureScaleS = entry->texScaleS;
            ctx->textureScaleT = entry->texScaleT;
            ctx->textureUvCoefficientsDirty = 1;
            psp_gfx_dl_mark_effective_material_dirty(ctx);
        }
    }

    if (entry->hasCombine && ((ctx->combineMode != (PspGfxDlCombineMode) entry->combineMode) ||
                              (ctx->combineUsesTextureAlpha != entry->combineUsesTextureAlpha))) {
        PspGfxDlCombineMode oldCombineMode = ctx->combineMode;
        int oldUsesAlpha = ctx->combineUsesTextureAlpha;

        ctx->combineMode = (PspGfxDlCombineMode) entry->combineMode;
        ctx->combineUsesTextureAlpha = entry->combineUsesTextureAlpha;
        psp_gfx_dl_apply_combine_effects(ctx, oldCombineMode, oldUsesAlpha);
    }

    nextGeom = (ctx->geometryMode & ~entry->clearGeom) | entry->setGeom;
    if (nextGeom != ctx->geometryMode) {
        ctx->geometryMode = nextGeom;
        psp_gfx_dl_mark_effective_material_dirty(ctx);
        psp_gfx_dl_mark_effective_depth_dirty(ctx);
    }

    if (entry->otherModeLMask) {
        nextOtherL = (ctx->otherModeL & ~entry->otherModeLMask) | entry->otherModeLVal;
        if (nextOtherL != ctx->otherModeL) {
            u32 oldMatClass = psp_gfx_dl_material_class_other_mode_l(ctx->otherModeL);

            if (psp_gfx_dl_texture_barrier_has_pending(ctx) &&
                (((ctx->otherModeL ^ nextOtherL) & (0xC0000000U | 3U | CVG_X_ALPHA | FORCE_BL | Z_UPD)) != 0)) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
            }
            ctx->otherModeL = nextOtherL;
            psp_gfx_dl_mark_effective_state_dirty(ctx);
            if (oldMatClass != psp_gfx_dl_material_class_other_mode_l(nextOtherL)) {
                psp_gfx_dl_mark_material_classification_dirty(ctx);
            }
        }
    }

    if (entry->otherModeHMask) {
        nextOtherH = (ctx->otherModeH & ~entry->otherModeHMask) | entry->otherModeHVal;
        if (nextOtherH != ctx->otherModeH) {
            u32 diff = ctx->otherModeH ^ nextOtherH;
            u32 oldMatClass = psp_gfx_dl_material_class_other_mode_h(ctx->otherModeH);

            ctx->otherModeH = nextOtherH;
            if ((diff & ((3U << G_MDSFT_CYCLETYPE) | (3U << G_MDSFT_TEXTFILT))) != 0) {
                psp_gfx_dl_mark_effective_material_dirty(ctx);
                if (oldMatClass != psp_gfx_dl_material_class_other_mode_h(nextOtherH)) {
                    psp_gfx_dl_mark_material_classification_dirty(ctx);
                }
            }
        }
    }
    return 1;
}
#endif

static int psp_gfx_dl_run_internal(PspGfxDlContext* ctx, const Gfx* dl, u32 depth) {
    const Gfx* pc = dl;
#if PSP_GFX_BACKEND_GU && !PROFILE_HW_COUNTERS
    const Gfx* radarEnd = NULL;
#endif
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
    int worldReported = 0;
#endif

    if (dl == NULL) {
        return 0;
    }
    if (depth >= PSP_GFX_DL_MAX_DEPTH) {
        ctx->stats.depthLimitHit++;
        return 0;
    }
    if (depth > ctx->stats.maxDepthReached) {
        ctx->stats.maxDepthReached = depth;
    }

    while (ctx->stats.commandCount < PSP_GFX_DL_MAX_COMMANDS) {
        const Gfx* cmd = pc++;
        u8 opcode = psp_gfx_dl_opcode(cmd);
        u32 triangleProjectionSerial = 0;

#ifdef PSP_NATIVE_WORLD_EXPERIMENT
        if (ctx->worldRegion && !worldReported &&
            (opcode == PSP_GFX_OP_F3D_TRI1 || opcode == PSP_GFX_OP_F3D_TRI2)) {
            World_CompatibilityLeaf(ctx, dl, cmd, "interpreted");
            worldReported = 1;
        }
#endif
        // Consume adjacent triangles without repeating state command dispatch
        while ((opcode == PSP_GFX_OP_F3D_TRI1) || (opcode == PSP_GFX_OP_F3D_TRI2)) {
#if PROFILE_HW_COUNTERS
            ctx->commandSources[ctx->commandSource].commands++;
            ctx->commandSources[ctx->commandSource].triangleCommands++;
#endif
            ctx->stats.commandCount++;
            PspProfiler_CountOpcode(opcode);

            if (opcode == PSP_GFX_OP_F3D_TRI1) {
#if PROFILE_HW_COUNTERS
                if (ctx->waterTile != 0) {
                    ctx->waterInputTriangles++;
                }
#endif
                u32 w1 = cmd->words.w1;
                u8 a = psp_gfx_dl_decode_tri_index((w1 >> 16) & 0xFF);
                u8 b = psp_gfx_dl_decode_tri_index((w1 >> 8) & 0xFF);
                u8 c = psp_gfx_dl_decode_tri_index(w1 & 0xFF);
                PspProfiler_CountTriangleCommand(1, 1, 0);
                PspHwCounterProfile_InnerScopeBegin(PSP_HW_SCOPE_TRIANGLE);
                PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_TRIANGLE);
#if PSP_RENDERER_DIAGNOSTICS
                psp_gfx_dl_trace_triangle(ctx, cmd, depth, a, b, c);
#endif
                triangleProjectionSerial = 0;
                psp_gfx_dl_emit_tri(ctx, a, b, c);
                PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_TRIANGLE);
                PspHwCounterProfile_InnerScopeEnd(PSP_HW_SCOPE_TRIANGLE);
            } else {
#if PROFILE_HW_COUNTERS
                if (ctx->waterTile != 0) {
                    ctx->waterInputTriangles += 2;
                }
#endif
                u32 w0 = cmd->words.w0;
                u32 w1 = cmd->words.w1;
                u8 a0 = psp_gfx_dl_decode_tri_index((w0 >> 16) & 0xFF);
                u8 b0 = psp_gfx_dl_decode_tri_index((w0 >> 8) & 0xFF);
                u8 c0 = psp_gfx_dl_decode_tri_index(w0 & 0xFF);
                u8 a1 = psp_gfx_dl_decode_tri_index((w1 >> 16) & 0xFF);
                u8 b1 = psp_gfx_dl_decode_tri_index((w1 >> 8) & 0xFF);
                u8 c1 = psp_gfx_dl_decode_tri_index(w1 & 0xFF);

                PspProfiler_CountTriangleCommand(2, 0, 1);
                PspHwCounterProfile_InnerScopeBegin(PSP_HW_SCOPE_TRIANGLE);
                PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_TRIANGLE);
#if PSP_RENDERER_DIAGNOSTICS
                psp_gfx_dl_trace_triangle(ctx, cmd, depth, a0, b0, c0);
                psp_gfx_dl_trace_triangle(ctx, cmd, depth, a1, b1, c1);
#endif
#if PROFILE_TRIVIAL_REJECTS
                PspProfiler_CountTri2OutcomeMatrix(psp_gfx_dl_classify_triangle_outcome(ctx, a0, b0, c0),
                                                   psp_gfx_dl_classify_triangle_outcome(ctx, a1, b1, c1));
#endif
                if (!psp_gfx_dl_try_emit_tri2_direct_pair(ctx, a0, b0, c0, a1, b1, c1,
                                                          &triangleProjectionSerial)) {
                    triangleProjectionSerial = 0;
                    psp_gfx_dl_emit_tri(ctx, a0, b0, c0);
                    psp_gfx_dl_emit_tri(ctx, a1, b1, c1);
                }
                PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_TRIANGLE);
                PspHwCounterProfile_InnerScopeEnd(PSP_HW_SCOPE_TRIANGLE);
            }

            if (ctx->stats.commandCount >= PSP_GFX_DL_MAX_COMMANDS) {
                goto command_limit;
            }
            cmd = pc++;
            opcode = psp_gfx_dl_opcode(cmd);
        }

#ifdef PSP_NATIVE_WORLD_EXPERIMENT
        if (World_TryRegionMarker(ctx, cmd)) continue;
#endif
#if PSP_GFX_BACKEND_GU && !PROFILE_HW_COUNTERS
        if (!depth && opcode == G_NOOP && (cmd->words.w1 & 0xffff0000u) == PSP_RENDERER_DL_RADAR_TAG &&
            PspGfxBackend_IsGu()) {
            radarEnd = pc + (u16)cmd->words.w1;
            continue;
        }
        if (radarEnd != NULL) {
            if (cmd >= radarEnd) {
                radarEnd = NULL;
            } else {
                unsigned count = psp_gfx_dl_radar_count(cmd, radarEnd);
                if (count > 1 && count * PSP_RADAR_ORB_COMMAND_BUDGET <=
                                     PSP_GFX_DL_MAX_COMMANDS - ctx->stats.commandCount) {
#ifdef NATIVE_WORLD_CENSUS
                    WorldCensusScope radarScope;
                    if (sCensusMode) World_CensusOpen(&radarScope, ctx, aOrbDL, depth, WC_NATIVE_2D);
#endif
                    psp_gfx_dl_submit_radar(ctx, cmd, count);
#ifdef NATIVE_WORLD_CENSUS
                    if (sCensusMode) World_CensusClose(&radarScope, depth, count);
#endif
                    pc = cmd + count * PSP_RADAR_ORB_COMMANDS;
                    continue;
                }
            }
        }
#endif
#if PSP_GFX_BACKEND_GU
        if (PSP_RENDERER_DL_RADIO_GLYPH_MATCH(cmd->words.w0) && PspGfxBackend_IsGu()) {
            pc = psp_gfx_dl_submit_radio_glyphs(ctx, cmd);
            continue;
        }
        if (PSP_HUD_GAUGES_MATCH(cmd->words.w0) && PspGfxBackend_IsGu()) {
            psp_gfx_dl_submit_hud_gauges(ctx, cmd);
            continue;
        }
        if (PSP_SKINNED_MATCH(cmd->words.w0) && PspGfxBackend_IsGu()) {
            psp_gfx_dl_submit_skinned(ctx, cmd, depth);
            continue;
        }
#endif
#if PSP_GFX_BACKEND_GU && !defined(WORLD_GE_LEGACY)
        if ((cmd->words.w0 & 0xFFFFFFF0U) == 0x00544900U) {
            if (cmd->words.w0 == PSP_TITANIA_BEGIN) {
#ifdef WORLD_GE_WIDE
                Pace_TitaniaBegin(ctx);
#endif
                if (cmd->words.w1) {
                    const PspTitaniaPool* pool = (const PspTitaniaPool*)cmd->words.w1;
                    if (psp_titania_render(ctx, pc, pool, depth)) {
#ifdef WORLD_GE_WIDE
                        gPaceTitaniaRuns++;
#endif
                    } else {
                        psp_titania_render_compat(ctx, pc, pool, depth);
                    }
                    pc += 1;
                }
                continue;
            }
            if (cmd->words.w0 == PSP_DYNAFLOOR_BIND) {
                RUNS_MIXED();
                sActiveDynaFloor = (const PspDynaFloorPool*) cmd->words.w1;
                continue;
            }
            if (cmd->words.w0 == PSP_BOLSE_ARC_BIND || cmd->words.w0 == PSP_BOLSE_GROUND_DRAW) {
                pc = psp_bolse_noop_dispatch(ctx, cmd, pc, depth);
                continue;
            }
            if (cmd->words.w0 == PSP_HUD_SUBLIST_BEGIN) {
                pc = psp_hud_sublist_begin(ctx, pc, depth);
                continue;
            }
            if (cmd->words.w0 == PSP_HUD_SUBLIST_END) {
                pc = psp_hud_sublist_end(ctx, pc, depth);
                continue;
            }
#ifdef WORLD_GE_WIDE
            if (cmd->words.w0 == PSP_TITANIA_END) {
                Pace_TitaniaEnd(ctx);
                continue;
            }
#endif
        }
#endif
#if PSP_GFX_BACKEND_GU
        if ((cmd->words.w0 & PSP_EFFECT_BATCH_MASK) == PSP_EFFECT_BATCH_BASE) {
            RUNS_MIXED();
            pc = psp_effect_batch_dispatch(ctx, cmd, depth);
            continue;
        }
#endif
        if ((opcode == G_NOOP) && PSP_RENDERER_DL_MARKER_MATCH(cmd->words.w1)) {
#if PSP_GFX_BACKEND_GU
            if (cmd->words.w1 == PSP_AQUAS_PARTICLE_MARKER) {
                RUNS_MIXED();
                pc = psp_gfx_dl_aquas_particles(ctx, cmd, depth);
                continue;
            }
#endif
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_STARFIELD) {
    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                RUNS_MIXED();
                PspStarfield_DrawPending();
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_HISTORY_BEGIN) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                RUNS_MIXED();
                PspGfxBackend_BeginReplayCache();
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_HISTORY_END) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                RUNS_MIXED();
                PspGfxBackend_EndReplayCache();
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_HISTORY_REPLAY) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                RUNS_MIXED();
                PspGfxBackend_ReplayCache();
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_FULL) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                ctx->hudWidgetActive = 0;
                ctx->hudCanvasScaleX = 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_AUTO;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_FULL;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_AUTO) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                ctx->hudWidgetActive = 0;
                ctx->hudCanvasScaleX = 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_AUTO;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_AUTO;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_WIDE_UI) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                ctx->hudWidgetActive = 0;
                ctx->hudCanvasScaleX = 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_WIDE;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_WIDE_UI;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_SQUARE_TEXT_UI) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                ctx->hudWidgetActive = 0;
                ctx->hudCanvasScaleX = 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_SQUARE_TEXT;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_WIDE_UI;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_NATIVE_HUD) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                ctx->hudWidgetActive = 0;
                ctx->hudCanvasScaleX = 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_AUTO;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_NATIVE_HUD;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_NATIVE_UI) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                ctx->hudWidgetActive = 0;
                ctx->hudCanvasScaleX = 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_NATIVE;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_NATIVE_HUD;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_HUD_TOP_LEFT) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                psp_gfx_dl_set_hud_anchor(pc++);
                ctx->hudWidgetActive = 0;
                ctx->hudCanvasScaleX = 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_AUTO;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_HUD_TOP_LEFT;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_HUD_TOP_RIGHT) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                psp_gfx_dl_set_hud_anchor(pc++);
                ctx->hudWidgetActive = 0;
                ctx->hudCanvasScaleX = 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_AUTO;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_HUD_TOP_RIGHT;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_HUD_BOTTOM_LEFT) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                psp_gfx_dl_set_hud_anchor(pc++);
                ctx->hudWidgetActive = 0;
                ctx->hudCanvasScaleX = 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_AUTO;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_HUD_BOTTOM_LEFT;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_HUD_BOTTOM_RIGHT) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                psp_gfx_dl_set_hud_anchor(pc++);
                ctx->hudWidgetActive = 0;
                ctx->hudCanvasScaleX = 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_AUTO;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_HUD_BOTTOM_RIGHT;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_HUD_TOP_CENTER) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                psp_gfx_dl_set_hud_anchor(pc++);
                ctx->hudWidgetActive = 0;
                ctx->hudCanvasScaleX = 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_AUTO;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_HUD_TOP_CENTER;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_HUD_SCALED_TOP_LEFT) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                psp_gfx_dl_set_hud_anchor(pc++);
                ctx->hudWidgetActive = 0;
                ctx->hudCanvasScaleX = 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_AUTO;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_HUD_SCALED_TOP_LEFT;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_HUD_SCALED_BOTTOM_RIGHT) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                psp_gfx_dl_set_hud_anchor(pc++);
                ctx->hudWidgetActive = 0;
                ctx->hudCanvasScaleX = 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_AUTO;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_HUD_SCALED_BOTTOM_RIGHT;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_HUD_CANVAS) {
                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                ctx->hudWidgetActive = 0;
                ctx->hudCanvasAnchorX = (s16) (pc++->words.w1 >> 16);
                ctx->hudCanvasScaleX = PspDisplay_IsWidescreen() ?
                    (4.0f / 3.0f) / PspDisplay_GetProjectionAspect() : 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_AUTO;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_FULL;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_VIEWPORT_HUD_WIDGET) {
                const Gfx* anchor = pc++;
                u32 detail = pc++->words.w1;
                u32 player = detail & 0xffu;
                float left = player < 4 ? (player & 1) * 160.0f : 0;
                float top = player < 4 ? (player >> 1) * 120.0f : 0;

                psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
                n64psp_hud_region_fit(&ctx->hudWidget, PspDisplay_GetConfig(), left, top,
                    player < 4 ? 160 : 320, player < 4 ? 120 : 240,
                    (s16) (anchor->words.w1 >> 16), (s16) anchor->words.w1,
                    detail >> 8, PspDisplay_IsUiScalingEnabled());
                ctx->hudWidgetActive = PspDisplay_IsWidescreen();
                ctx->hudCanvasScaleX = 1.0f;
                ctx->uiLayout = PSP_GFX_DL_UI_LAYOUT_AUTO;
                ctx->viewportPolicy = PSP_GFX_VIEWPORT_FULL;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_TERRAIN_DEPTH_BIAS_ON) {
                ctx->terrainDepthBias = 1;
                continue;
            }
            if (PSP_RENDERER_DL_MARKER_ID(cmd->words.w1) == PSP_RENDERER_DL_MARKER_TERRAIN_DEPTH_BIAS_OFF) {
                ctx->terrainDepthBias = 0;
                continue;
            }
        }

#if PROFILE_COMPONENTS
        if ((opcode == G_NOOP) && PSP_PROFILE_DL_COMPONENT_TAG_MATCH(cmd->words.w1)) {
            PspProfiler_ComponentMarker(PSP_PROFILE_DL_COMPONENT_TAG_ID(cmd->words.w1));
            continue;
        }
#endif

        if ((opcode == G_NOOP) && PSP_WATER_GROUP_MARKER_MATCH(cmd->words.w0)) {
            const PspWaterRebatchBounds* bounds =
                (const PspWaterRebatchBounds*) psp_gfx_dl_resolve_ptr(ctx, cmd->words.w1);

            PspHwCounterProfile_CountWaterGroupSeen();
            if (psp_gfx_dl_water_group_outside(ctx, bounds)) {
                u32 skip = cmd->words.w0 & 0xffU;

                pc += skip;
                PspHwCounterProfile_CountWaterGroupSkipped(bounds->pairs, skip);
            }
            continue;
        }
#ifdef WORLD_GE_WIDE
        if ((opcode == G_NOOP) && PSP_COMMAND_SOURCE_TAG_MATCH(cmd->words.w1)) {
            if (gPaceActive) Pace_TitaniaSource(PSP_COMMAND_SOURCE_TAG_ID(cmd->words.w1));
            continue;
        }
#endif
#if PROFILE_HW_COUNTERS
        if ((opcode == G_NOOP) && PSP_COMMAND_SOURCE_TAG_MATCH(cmd->words.w1)) {
            u32 source = PSP_COMMAND_SOURCE_TAG_ID(cmd->words.w1);

            if (ctx->commandSourceTimingActive) {
                u32 now = sceKernelGetSystemTimeLow();

                ctx->commandSources[ctx->commandSource].frontendUs += now - ctx->commandSourceStartUs;
                ctx->commandSourceStartUs = now;
            }
            ctx->commandSource = source < PSP_COMMAND_SOURCE_COUNT ? source : PSP_COMMAND_SOURCE_UNATTRIBUTED;
            continue;
        }
        if ((opcode == G_NOOP) && PSP_WATER_TILE_TAG_MATCH(cmd->words.w1)) {
            ctx->waterTile = PSP_WATER_TILE_TAG_ID(cmd->words.w1);
            continue;
        }
        if ((opcode == G_NOOP) && PSP_EFFECT_TYPE_TAG_MATCH(cmd->words.w1)) {
            u32 id = PSP_EFFECT_TYPE_TAG_ID(cmd->words.w1);
            u32 now = 0;

            if (ctx->commandSourceTimingActive) {
                now = sceKernelGetSystemTimeLow();
                if (ctx->effectTimingActive) {
                    PspHwCounterProfile_RecordEffectType(ctx->effectType, now - ctx->effectStartUs,
                                                         ctx->stats.commandCount - ctx->effectStartCommands);
                }
            }
            ctx->effectTimingActive = ctx->commandSourceTimingActive && (id != PSP_EFFECT_TYPE_END);
            if (ctx->effectTimingActive) {
                ctx->effectType = id;
                ctx->effectStartUs = now;
                ctx->effectStartCommands = ctx->stats.commandCount;
            }
            continue;
        }
        ctx->commandSources[ctx->commandSource].commands++;
        if (opcode == PSP_GFX_OP_F3D_VTX) {
            ctx->commandSources[ctx->commandSource].vertexCommands++;
        } else if (opcode == PSP_GFX_OP_F3D_DL) {
            ctx->commandSources[ctx->commandSource].displayListCalls++;
        }
#endif

        ctx->stats.commandCount++;
        PspProfiler_CountOpcode(opcode);

        if (psp_gfx_dl_is_end(opcode)) {
            return 1;
        }

        if (opcode == PSP_GFX_OP_F3D_DL) {
            const Gfx* child = (const Gfx*) psp_gfx_dl_resolve_ptr(ctx, cmd->words.w1);
            int noPush = ((cmd->words.w0 >> 16) & 0xFF) == G_DL_NOPUSH;
#if PSP_GFX_BACKEND_GU && !defined(WORLD_GE_LEGACY)
            if (!noPush && sActiveDynaFloor && child == sActiveDynaFloor->sourceDl &&
                psp_dynafloor_render(ctx, sActiveDynaFloor, depth)) {
                continue;
            }
#endif
#if PROFILE_HW_COUNTERS
            u32 source = ctx->commandSource;
            u32 beforeChildCommands = ctx->stats.commandCount;
            u32 waterTile = ctx->waterTile;
            u32 beforeWaterVertices = ctx->stats.vertexCount;
            u32 beforeWaterInputs = ctx->waterInputTriangles;
            u32 beforeWaterEmitted = ctx->waterEmittedTriangles;
            u32 waterStartUs = (waterTile != 0 && waterTile <= PSP_WATER_TILE_COUNT &&
                                ctx->waterDlDepth == 0 && ctx->commandSourceTimingActive)
                                   ? sceKernelGetSystemTimeLow() : 0;
#endif
#if PSP_LOG_ENABLED || PSP_RENDERER_DIAGNOSTICS
            int childHasEnd = (child != NULL) && psp_gfx_dl_has_bounded_end(child);
#else
            int childHasEnd = child != NULL;
#endif

#if PSP_RENDERER_DIAGNOSTICS
            if ((child != NULL) && !sMapExplosionDlProbeDone &&
                psp_gfx_dl_same_address(child, aMapPlanetExplosionDL)) {
                psp_gfx_dl_probe_map_asset_dl("expl", child, cmd->words.w1, noPush, childHasEnd, depth + 1,
                                              (const void*) &ast_map_seg6_vtx_47A28[0]);
                sMapExplosionDlProbeDone = 1;
            }
            if ((child != NULL) && !sMapVenomDlProbeDone &&
                psp_gfx_dl_same_address(child, gMapVenomCloudRuntimeDL)) {
                psp_gfx_dl_probe_map_asset_dl("venom", child, cmd->words.w1, noPush, childHasEnd, depth + 1,
                                              (const void*) &ast_map_seg6_vtx_47F00[0]);
                sMapVenomDlProbeDone = 1;
            }
            if ((child != NULL) && !sMapCursorDlProbeDone && psp_gfx_dl_same_address(child, aMapCursorDL)) {
                psp_gfx_dl_probe_map_asset_dl("cursor", child, cmd->words.w1, noPush, childHasEnd, depth + 1,
                                              (const void*) &ast_map_seg6_vtx_1DD98[0]);
                sMapCursorDlProbeDone = 1;
            }
#endif

            if (!childHasEnd) {
                ctx->stats.nestedDlRejected++;
                ctx->stats.displayListPointerRejected++;
#if PSP_LOG_ENABLED || PSP_RENDERER_DIAGNOSTICS
                if (sLoggedRejectedDlTargets < 8) {
                    char line[192];

                    snprintf(line, sizeof(line),
                             "[psp-dl] rejected target task=%lu depth=%lu cmd=%p w0=%08lx w1=%08lx target=%p",
                             (unsigned long) ctx->taskIndex, (unsigned long) depth, (const void*) cmd,
                             (unsigned long) cmd->words.w0, (unsigned long) cmd->words.w1,
                             (const void*) child);
                    PspPlatform_LogLine(line);
                    sLoggedRejectedDlTargets++;
                }
#endif
                continue;
            }

            ctx->stats.nestedDlFollowed++;
            PspProfiler_CountNestedDisplayListCall();
#if PROFILE_HW_COUNTERS
            if (waterStartUs != 0) {
                ctx->waterDlDepth = 1;
            }
#endif
#if !PROFILE_HW_COUNTERS && !PSP_RENDERER_DIAGNOSTICS
            if (psp_gfx_dl_try_rcp_setup(ctx, child, depth + 1)) {
                // Handled directly without nested DL dispatch or redundant dirtying
            } else
#endif
#if PSP_GFX_BACKEND_GU
            if (PspGfxBackend_IsGu()) {
                u32 texturePrefix = ((cmd->words.w0 & 0xFFF0u) == PSP_RENDERER_DL_REUSE_TEXTURE_TAG)
                                        ? cmd->words.w0 & 0xFu : 0;

#if !PROFILE_HW_COUNTERS && !PSP_RENDERER_DIAGNOSTICS && !PSP_ORIGINAL_FOG
                if (depth == 0) {
                    const Gfx* next = psp_gfx_dl_retained_chain(ctx, cmd);

                    if (next) {
                        pc = next;
                        continue;
                    }
                }
#endif
                if (texturePrefix < 5 || texturePrefix > 8) texturePrefix = 0;
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
                if (ctx->worldRegion && gWorldStats.corneriaTrial == WORLD_CORNERIA_LOG)
                    World_TrackCall(ctx, cmd, child);
#endif
                sRetainedContinuations[depth] = noPush ? NULL : (const n64psp_mesh_command*) pc;
                sRetainedCallerLevels |= 1u << depth;
                sRetainedReplaySite = cmd;
                if (!psp_gfx_dl_retained_dispatch(ctx, child, depth + 1, texturePrefix)) {
                    if ((child == aVenomFighter1DL) && psp_gfx_dl_native_fighter_eligible(ctx, depth + 1)) {
                        psp_gfx_dl_native_fighter_run(ctx, depth + 1);
                    } else if (!psp_gfx_dl_native_leaf_dispatch(ctx, child, depth + 1)) {
                        psp_gfx_dl_run_internal(ctx, child + texturePrefix, depth + 1);
                    }
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
                    else if (ctx->worldRegion) {
                        World_CompatibilityLeaf(ctx, child, cmd, "compiled-compatibility");
                    }
#endif
                }
                sRetainedCallerLevels &= ~(1u << depth);
            } else
#endif
            if ((child == aVenomFighter1DL) && psp_gfx_dl_native_fighter_eligible(ctx, depth + 1)) {
                psp_gfx_dl_native_fighter_run(ctx, depth + 1);
            } else if (!psp_gfx_dl_native_leaf_dispatch(ctx, child, depth + 1)) {
                psp_gfx_dl_run_internal(ctx, child, depth + 1);
            }
#if PROFILE_HW_COUNTERS
            if (waterStartUs != 0 && waterTile <= PSP_WATER_TILE_COUNT) {
                ctx->waterDlDepth = 0;
                PspHwCounterProfile_RecordWaterTile(waterTile - 1, sceKernelGetSystemTimeLow() - waterStartUs,
                                                    ctx->stats.commandCount - beforeChildCommands,
                                                    ctx->stats.vertexCount - beforeWaterVertices,
                                                    ctx->waterInputTriangles - beforeWaterInputs,
                                                    ctx->waterEmittedTriangles - beforeWaterEmitted);
            }
            PspHwCounterProfile_RecordDisplayList(source, cmd->words.w1, child,
                                                  ctx->stats.commandCount - beforeChildCommands);
#endif
            if (noPush) {
                return 1;
            }
            continue;
        }

        if (opcode == PSP_GFX_OP_F3D_MTX) {
            RUNS_MIXED();
            psp_gfx_dl_handle_mtx(ctx, cmd, 0);
            continue;
        }

        if (opcode == PSP_GFX_OP_PORT_MTXF) {
#if PSP_GFX_BACKEND_GU
            if (sRun.mode) {
                const Gfx* next = runs_matrix(ctx, cmd, depth);

                if (next) {
                    pc = next;
                    continue;
                }
            }
#if !PROFILE_HW_COUNTERS && !PSP_RENDERER_DIAGNOSTICS && !PSP_ORIGINAL_FOG
            if (depth == 0 && PspGfxBackend_IsGu()) {
                const Gfx* next = psp_gfx_dl_retained_chain(ctx, cmd);

                if (next) {
                    pc = next;
                    continue;
                }
            }
#endif
#endif
            psp_gfx_dl_handle_mtx(ctx, cmd, 1);
            continue;
        }

        if (opcode == PSP_GFX_OP_PORT_INVALIDATE_RGBA16) {
            const u16* pixels = psp_gfx_dl_resolve_ptr(ctx, cmd->words.w1);

#if PSP_GFX_BACKEND_GU && !defined(WORLD_GE_LEGACY)
            if (psp_hud_skip_invalidate_rgba16()) {
                continue;
            }
#endif

            psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_RENDER_STATE_CHANGE);
            PspGfxBackend_InvalidateRgba16Texture(pixels);
            if (ctx->textureImage == pixels) {
                ctx->texture = PspGfxTextureHandle_Null();
                ctx->textureUploadAttempted = 0;
                psp_gfx_dl_mark_effective_material_dirty(ctx);
            }
            continue;
        }

        if (opcode == PSP_GFX_OP_F3D_POPMTX) {
            RUNS_MIXED();
            psp_gfx_dl_handle_pop_mtx(ctx);
            continue;
        }

        if (opcode == PSP_GFX_OP_F3D_MOVEMEM) {
            psp_gfx_dl_handle_movemem(ctx, cmd);
            continue;
        }

        if (opcode == PSP_GFX_OP_F3D_MOVEWORD) {
            psp_gfx_dl_handle_move_word(ctx, cmd);
            continue;
        }

        if (opcode == PSP_GFX_OP_F3D_SETOTHERMODE_L) {
            HUD_STATE(psp_gfx_dl_handle_other_mode_l(ctx, cmd));
            continue;
        }

        if (opcode == PSP_GFX_OP_F3D_SETOTHERMODE_H) {
            HUD_STATE(psp_gfx_dl_handle_other_mode_h(ctx, cmd));
            continue;
        }

        if (opcode == PSP_GFX_OP_F3D_SETGEOMETRYMODE) {
            psp_gfx_dl_handle_geometry_mode(ctx, cmd, 1);
            continue;
        }

        if (opcode == PSP_GFX_OP_F3D_CLEARGEOMETRYMODE) {
            psp_gfx_dl_handle_geometry_mode(ctx, cmd, 0);
            continue;
        }

        if (opcode == PSP_GFX_OP_F3D_TEXTURE) {
            psp_gfx_dl_handle_texture(ctx, cmd);
            continue;
        }

        if (opcode == PSP_GFX_OP_F3D_VTX) {
            psp_gfx_dl_handle_vtx(ctx, cmd);
            continue;
        }

        if (opcode == G_SETTIMG) {
#if PSP_GFX_BACKEND_GU && !PROFILE_HW_COUNTERS
            if (depth == 0) {
                unsigned start = HUD_START();
                unsigned rows = psp_gfx_dl_submit_ia_rows(ctx, cmd);
                if (rows) {
                    HUD_TIME(rectUs, start);
                    pc = cmd + rows;
                    continue;
                }
            }
#endif
            HUD_STATE(psp_gfx_dl_handle_set_texture_image(ctx, cmd));
            continue;
        }

        if (opcode == G_SETCIMG) {
            psp_gfx_dl_handle_set_color_image(ctx, cmd);
            continue;
        }

        if (opcode == G_SETPRIMCOLOR) {
            HUD_STATE(psp_gfx_dl_handle_set_primitive_color(ctx, cmd));
            continue;
        }

        if (opcode == G_SETENVCOLOR) {
            HUD_STATE(psp_gfx_dl_handle_set_environment_color(ctx, cmd));
            continue;
        }

        if (opcode == G_SETFILLCOLOR) {
            psp_gfx_dl_handle_set_fill_color(ctx, cmd);
            continue;
        }

        if (opcode == G_SETFOGCOLOR) {
            psp_gfx_dl_handle_set_fog_color(ctx, cmd);
            continue;
        }

        if (opcode == G_SETCOMBINE) {
            HUD_STATE(psp_gfx_dl_handle_set_combine(ctx, cmd));
            continue;
        }

        if (opcode == G_LOADTLUT) {
            HUD_STATE(psp_gfx_dl_handle_load_tlut(ctx));
            continue;
        }

        if (opcode == G_SETTILE) {
            HUD_STATE(psp_gfx_dl_handle_set_tile(ctx, cmd));
            continue;
        }

        if (opcode == G_SETTILESIZE) {
            HUD_STATE(psp_gfx_dl_handle_set_tile_size(ctx, cmd));
            continue;
        }

        if ((opcode == G_TEXRECT) || (opcode == G_TEXRECTFLIP)) {
            const Gfx* half1;
            const Gfx* half2;

            if ((ctx->stats.commandCount + 2) > PSP_GFX_DL_MAX_COMMANDS) {
                ctx->stats.commandLimitHit++;
                return 0;
            }
            half1 = pc++;
            half2 = pc++;
            ctx->stats.commandCount += 2;
#if PROFILE_HW_COUNTERS
            ctx->commandSources[ctx->commandSource].commands += 2;
#endif
#if PSP_RENDERER_DIAGNOSTICS
            psp_gfx_dl_trace_rectangle(ctx, cmd, depth, 1);
#endif
            unsigned rectStart = HUD_START();
            psp_gfx_dl_handle_texture_rectangle(ctx, cmd, half1, half2, opcode == G_TEXRECTFLIP);
            HUD_TIME(rectUs, rectStart);
            continue;
        }

        if (opcode == G_FILLRECT) {
#if PSP_RENDERER_DIAGNOSTICS
            psp_gfx_dl_trace_rectangle(ctx, cmd, depth, 0);
#endif
            psp_gfx_dl_handle_fill_rectangle(ctx, cmd);
            continue;
        }

        if (opcode == G_SETSCISSOR) {
            RUNS_MIXED();
            psp_gfx_dl_handle_set_scissor(ctx, cmd);
            continue;
        }

        if (!psp_gfx_dl_is_noop_state(opcode)) {
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
            if (ctx->worldRegion && gWorldStats.corneriaTrial == WORLD_CORNERIA_LOG)
                World_Fallback(ctx->worldLevel, "unsupported-opcode", NULL, dl,
                               cmd->words.w0, cmd->words.w1, ctx->worldSetup);
#endif
            psp_gfx_dl_count_unsupported(ctx, opcode);
        }
    }

command_limit:
    ctx->stats.commandLimitHit++;
    return 0;
}

static void psp_gfx_dl_reset_context(PspGfxDlContext* ctx) {
    u8* bytes = (u8*) ctx;
    u32 i;

#if PSP_GFX_BACKEND_GU
    sPspGfxDlRetainedLightingValid = 0;
    psp_gfx_dl_deferred_reset();
#endif
    for (i = 0; i < offsetof(PspGfxDlContext, vertices); i++) {
        bytes[i] = 0;
    }
    for (i = 0; i < ARRAY_COUNT(ctx->vertices); i++) {
        ctx->vertices[i].projectionSerial = 0;
        ctx->vertices[i].state.raw = 0;
    }
    for (i = 0; i < ARRAY_COUNT(ctx->projectionSnapshots); i++) {
        ctx->projectionSnapshots[i].refCount = 0;
    }
    bytes = (u8*) &ctx->batchCount;
    for (i = 0; i < (sizeof(*ctx) - offsetof(PspGfxDlContext, batchCount)); i++) {
        bytes[i] = 0;
    }
    psp_gfx_dl_identity(ctx->modelview);
    psp_gfx_dl_identity(ctx->projection);
    psp_gfx_dl_identity(ctx->fogProjection);
    ctx->primitiveR = 255;
    ctx->primitiveG = 255;
    ctx->primitiveB = 255;
    ctx->primitiveA = 255;
    ctx->environmentR = 255;
    ctx->environmentG = 255;
    ctx->environmentB = 255;
    ctx->environmentA = 255;
#if PSP_RENDERER_DIAGNOSTICS
    ctx->primitiveColorRaw = 0xFFFFFFFFU;
    ctx->environmentColorRaw = 0xFFFFFFFFU;
    ctx->fogColorRaw = 0x000000FFU;
#endif
    ctx->fillColor = psp_gfx_dl_pack_rgba_u8(0, 0, 0, 255, 0);
    ctx->colorImage = NULL;
    ctx->colorImageWidth = SCREEN_WIDTH;
    ctx->colorImageFormat = G_IM_FMT_RGBA;
    ctx->colorImageSize = G_IM_SIZ_16b;
    ctx->colorImageIsDisplay = 1;
    ctx->textureScaleS = 0xFFFF;
    ctx->textureScaleT = 0xFFFF;
    ctx->textureUvCoefficientsDirty = 1;
    ctx->hudCanvasScaleX = 1.0f;
    ctx->viewportScaleX = ctx->viewportTransX = SCREEN_WIDTH * 2;
    ctx->viewportScaleY = ctx->viewportTransY = SCREEN_HEIGHT * 2;
    ctx->viewportPolicy = PSP_GFX_VIEWPORT_AUTO;
    ctx->fogA = 255;
    ctx->combineUsesTextureAlpha = 1;
    ctx->modelviewSerial = 1;
    ctx->projectionSerial = 1;
    ctx->currentProjectionSnapshot = PSP_GFX_DL_NO_PROJECTION_SNAPSHOT;
    ctx->cachedModelviewSerial = 0;
    ctx->cachedModelviewSerial = 0;
    ctx->cachedProjectionSerial = 0;
    psp_gfx_dl_stage_ambient_light(ctx);
    for (i = 0; i < ARRAY_COUNT(ctx->lights); i++) {
        psp_gfx_dl_stage_directional_light(ctx, i);
    }
}

#if PSP_RENDERER_DIAGNOSTICS
// reports the accumulated corpus ranked by triangle coverage, since coverage by
// triangle count is what decides whether a template path is worth having
#define PSP_GFX_DL_MATERIAL_CORPUS_REPORT_TOP 24

static u8 sPspGfxDlMaterialCorpusReported[PSP_GFX_DL_MATERIAL_CORPUS_ENTRIES];

static u32 psp_gfx_dl_diagnostic_permille(u32 numerator, u32 denominator) {
    if (denominator == 0) {
        return 0;
    }
    return (u32) (((u64) numerator * 1000U) / denominator);
}

static void psp_gfx_dl_material_class_cache_report_line(u32 taskIndex, const char* policy,
                                                        u32 entries, u32 ways,
                                                        u32 hits, u32 misses) {
    char line[256];
    u32 total = hits + misses;

    snprintf(line, sizeof(line),
             "[psp-material-class-cache] task=%lu policy=%s entries=%lu ways=%lu "
             "nonImmediateHits=%lu trueMisses=%lu hitPermille=%lu",
             (unsigned long) taskIndex, policy, (unsigned long) entries, (unsigned long) ways,
             (unsigned long) hits, (unsigned long) misses,
             (unsigned long) psp_gfx_dl_diagnostic_permille(hits, total));
    PspPlatform_LogLine(line);
}

static void psp_gfx_dl_material_class_cache_report(u32 taskIndex) {
    const PspGfxDlMaterialClassStats* material = &sPspGfxDlMaterialClassStats;
    const PspGfxDlCombineCacheStats* combine = &sPspGfxDlCombineCacheStats;
    char line[512];

    snprintf(line, sizeof(line),
             "[psp-material-class] task=%lu dirty=%lu immediate=%lu immediatePermille=%lu "
             "unique=%lu seenOverflow=%lu signatureMismatches=%lu",
             (unsigned long) taskIndex, (unsigned long) material->dirtyResolves,
             (unsigned long) material->immediateHits,
             (unsigned long) psp_gfx_dl_diagnostic_permille(material->immediateHits,
                                                            material->dirtyResolves),
             (unsigned long) material->uniqueKeys, (unsigned long) material->seenOverflow,
             (unsigned long) material->signatureMismatches);
    PspPlatform_LogLine(line);

    snprintf(line, sizeof(line),
             "[psp-material-class-reuse] task=%lu d1=%lu d2_4=%lu d5_8=%lu d9_16=%lu "
             "d17_32=%lu d33plus=%lu",
             (unsigned long) taskIndex, (unsigned long) material->reuseDistance[0],
             (unsigned long) material->reuseDistance[1], (unsigned long) material->reuseDistance[2],
             (unsigned long) material->reuseDistance[3], (unsigned long) material->reuseDistance[4],
             (unsigned long) material->reuseDistance[5]);
    PspPlatform_LogLine(line);

    if (material->signatureMismatches != 0) {
        snprintf(line, sizeof(line),
                 "[psp-material-class-mismatch] task=%lu key=0x%08lx expected=0x%08lx actual=0x%08lx",
                 (unsigned long) taskIndex, (unsigned long) material->firstMismatchKey,
                 (unsigned long) material->firstMismatchExpected,
                 (unsigned long) material->firstMismatchActual);
        PspPlatform_LogLine(line);
    }

    psp_gfx_dl_material_class_cache_report_line(taskIndex, "direct", 16, 1,
                                                material->direct16Hits, material->direct16Misses);
    psp_gfx_dl_material_class_cache_report_line(taskIndex, "set", 16, 4,
                                                material->assoc16Hits, material->assoc16Misses);
    psp_gfx_dl_material_class_cache_report_line(taskIndex, "direct", 32, 1,
                                                material->direct32Hits, material->direct32Misses);
    psp_gfx_dl_material_class_cache_report_line(taskIndex, "set", 32, 4,
                                                material->assoc32Hits, material->assoc32Misses);
    psp_gfx_dl_material_class_cache_report_line(taskIndex, "set", 128, 4,
                                                material->assoc128Hits, material->assoc128Misses);

    snprintf(line, sizeof(line),
             "[psp-combine-cache] task=%lu commands=%lu immediate=%lu immediatePermille=%lu "
             "unique=%lu seenOverflow=%lu direct32Hits=%lu direct32Misses=%lu "
             "assoc32Hits=%lu assoc32Misses=%lu",
             (unsigned long) taskIndex, (unsigned long) combine->commands,
             (unsigned long) combine->immediateHits,
             (unsigned long) psp_gfx_dl_diagnostic_permille(combine->immediateHits, combine->commands),
             (unsigned long) combine->uniqueKeys, (unsigned long) combine->seenOverflow,
             (unsigned long) combine->direct32Hits, (unsigned long) combine->direct32Misses,
             (unsigned long) combine->assoc32Hits, (unsigned long) combine->assoc32Misses);
    PspPlatform_LogLine(line);
}

static void psp_gfx_dl_material_corpus_report(u32 taskIndex) {
    char line[768];
    u32 total = sPspGfxDlMaterialCorpusTriangles;
    u32 cumulative = 0;
    u32 rank;
    u32 i;

    snprintf(line, sizeof(line),
             "[psp-material-corpus] task=%lu keys=%lu overflow=%lu tris=%lu unattributed=%lu",
             (unsigned long) taskIndex, (unsigned long) sPspGfxDlMaterialCorpusCount,
             (unsigned long) sPspGfxDlMaterialCorpusOverflow, (unsigned long) total,
             (unsigned long) sPspGfxDlMaterialCorpusUnattributed);
    PspPlatform_LogLine(line);

    if (total == 0) {
        return;
    }

    for (i = 0; i < sPspGfxDlMaterialCorpusCount; i++) {
        sPspGfxDlMaterialCorpusReported[i] = 0;
    }

    for (rank = 0; rank < PSP_GFX_DL_MATERIAL_CORPUS_REPORT_TOP; rank++) {
        const PspGfxDlMaterialCorpusEntry* entry;
        u32 best = PSP_GFX_DL_MATERIAL_CORPUS_NONE;
        u32 bestTriangles = 0;
        u32 permille;

        for (i = 0; i < sPspGfxDlMaterialCorpusCount; i++) {
            if (sPspGfxDlMaterialCorpusReported[i]) {
                continue;
            }
            if ((best == PSP_GFX_DL_MATERIAL_CORPUS_NONE) ||
                (sPspGfxDlMaterialCorpus[i].triangleCount > bestTriangles)) {
                best = i;
                bestTriangles = sPspGfxDlMaterialCorpus[i].triangleCount;
            }
        }
        if (best == PSP_GFX_DL_MATERIAL_CORPUS_NONE) {
            break;
        }
        sPspGfxDlMaterialCorpusReported[best] = 1;
        entry = &sPspGfxDlMaterialCorpus[best];
        cumulative += entry->triangleCount;
        // permille avoids relying on float formatting in log output
        permille = (u32) (((u64) entry->triangleCount * 1000U) / total);

        snprintf(line, sizeof(line),
                 "[psp-material-key] rank=%lu key=0x%08lx tris=%lu permille=%lu cumPermille=%lu applies=%lu "
                 "combine=%lu omH=0x%08lx omL=0x%08lx geom=0x%08lx tex=%u fmt=%lu size=%lu env=%u wrap=%u,%u "
                 "aTest=%u blend=%u premul=%u point=%u zTest=%u zWrite=%u fog=%u",
                 (unsigned long) rank, (unsigned long) entry->key, (unsigned long) entry->triangleCount,
                 (unsigned long) permille, (unsigned long) (((u64) cumulative * 1000U) / total),
                 (unsigned long) entry->applyCount, (unsigned long) entry->combineMode,
                 (unsigned long) entry->otherModeH, (unsigned long) entry->otherModeL,
                 (unsigned long) entry->geometryMode, entry->textured, (unsigned long) entry->textureFormat,
                 (unsigned long) entry->textureSize, entry->textureEnv, entry->wrapS, entry->wrapT,
                 entry->alphaTest, entry->blend, entry->premultiplied, entry->pointFilter, entry->depthTest,
                 entry->depthWrite, entry->fog);
        PspPlatform_LogLine(line);
    }
}
#endif

#if PSP_LOG_ENABLED
static void psp_gfx_dl_pool_report(u32 taskIndex) {
    char line[320];

    snprintf(line, sizeof(line),
             "[psp-pool] task=%lu slots=%u cap=%u hits=%lu opens=%lu evictions=%lu capFlush=%lu "
             "drained=%lu unpooled=%lu peakOpen=%lu",
             (unsigned long) taskIndex, PSP_BATCH_POOL_SLOTS, PSP_BATCH_POOL_VERTICES,
             (unsigned long) sPspGfxDlPoolHits, (unsigned long) sPspGfxDlPoolOpens,
             (unsigned long) sPspGfxDlPoolEvictions, (unsigned long) sPspGfxDlPoolCapacityFlushes,
             (unsigned long) sPspGfxDlPoolDrained, (unsigned long) sPspGfxDlPoolUnpooled,
             (unsigned long) sPspGfxDlPoolPeakOpen);
    PspPlatform_LogLine(line);
}
#endif

#if PSP_LOG_ENABLED && PROFILE_POOL_LOOKUP
static void psp_gfx_dl_pool_lookup_report(u32 taskIndex) {
    char line[1024];
    u32 i;
    u32 lineUsed;

    snprintf(line, sizeof(line),
             "[psp-pool-lookup] task=%lu lookups=%lu hits=%lu misses=%lu hitCmp=%lu missCmp=%lu "
             "lastFast=%lu currentReuse=%lu lastReuse=%lu peakOpen=%lu",
             (unsigned long) taskIndex, (unsigned long) sPspGfxDlPoolLookupCount,
             (unsigned long) sPspGfxDlPoolLookupHits, (unsigned long) sPspGfxDlPoolLookupMisses,
             (unsigned long) sPspGfxDlPoolLookupHitComparisons,
             (unsigned long) sPspGfxDlPoolLookupMissComparisons,
             (unsigned long) sPspGfxDlPoolLookupLastHitFast,
             (unsigned long) sPspGfxDlPoolLookupCurrentReuse,
             (unsigned long) sPspGfxDlPoolLookupLastReuse,
             (unsigned long) sPspGfxDlPoolPeakOpen);
    PspPlatform_LogLine(line);

    lineUsed = (u32) snprintf(line, sizeof(line), "[psp-pool-open-hist] task=%lu",
                              (unsigned long) taskIndex);
    for (i = 0; i <= PSP_BATCH_POOL_SLOTS; i++) {
        if (sPspGfxDlPoolLookupOpenHistogram[i] == 0) {
            continue;
        }
        if (lineUsed > (sizeof(line) - 32)) {
            PspPlatform_LogLine(line);
            lineUsed = (u32) snprintf(line, sizeof(line), "[psp-pool-open-hist] task=%lu",
                                      (unsigned long) taskIndex);
        }
        lineUsed += (u32) snprintf(line + lineUsed, sizeof(line) - lineUsed, " %lu:%lu",
                                   (unsigned long) i,
                                   (unsigned long) sPspGfxDlPoolLookupOpenHistogram[i]);
    }
    PspPlatform_LogLine(line);

    snprintf(line, sizeof(line),
             "[psp-pool-hit-pos] task=%lu scan0=%lu scan1=%lu scan2_3=%lu scan4_7=%lu "
             "scan8_15=%lu scan16plus=%lu",
             (unsigned long) taskIndex, (unsigned long) sPspGfxDlPoolLookupHitPosition[0],
             (unsigned long) sPspGfxDlPoolLookupHitPosition[1],
             (unsigned long) sPspGfxDlPoolLookupHitPosition[2],
             (unsigned long) sPspGfxDlPoolLookupHitPosition[3],
             (unsigned long) sPspGfxDlPoolLookupHitPosition[4],
             (unsigned long) sPspGfxDlPoolLookupHitPosition[5]);
    PspPlatform_LogLine(line);
}
#endif

#if PSP_RENDERER_DIAGNOSTICS
void PspGfxDl_TraceRequest(void) {
    sPspGfxDlTraceArmed = 1;
}

int PspGfxDl_TracePending(void) {
    return sPspGfxDlTraceArmed;
}
#endif

#if PSP_RENDERER_DIAGNOSTICS
static void psp_gfx_dl_report_fog_investigation(PspGfxDlContext* ctx) {
    static const char* sampleNames[3] = { "near", "middle", "far" };
    char line[512];
    u32 i;
    u32 row;

    for (i = 0; i < 3; i++) {
        const PspGfxDlFogTransformSample* sample = &ctx->fogTransformSamples[i];
        float zOverW;

        if (!sample->valid) {
            continue;
        }
        zOverW = sample->clip[3] > 0.0f ? sample->clip[2] / sample->clip[3] : 0.0f;
        snprintf(line, sizeof(line),
                 "[fog-transform] sample=%s object=%d,%d,%d view=%.6f,%.6f,%.6f,%.6f "
                 "clip=%.6f,%.6f,%.6f,%.6f zOverW=%.9f mul=%d offset=%d alpha=%u",
                 sampleNames[i], sample->objectX, sample->objectY, sample->objectZ,
                 sample->view[0], sample->view[1], sample->view[2], sample->view[3],
                 sample->clip[0], sample->clip[1], sample->clip[2], sample->clip[3], zOverW,
                 sample->fogMul, sample->fogOffset, (unsigned int) sample->fogAlpha);
        PspPlatform_LogLine(line);
        for (row = 0; row < 4; row++) {
            snprintf(line, sizeof(line),
                     "[fog-transform-mv] sample=%s row=%lu %.9f %.9f %.9f %.9f",
                     sampleNames[i], (unsigned long) row, sample->modelview[row][0],
                     sample->modelview[row][1], sample->modelview[row][2], sample->modelview[row][3]);
            PspPlatform_LogLine(line);
        }
        for (row = 0; row < 4; row++) {
            snprintf(line, sizeof(line),
                     "[fog-transform-proj] sample=%s row=%lu %.9f %.9f %.9f %.9f",
                     sampleNames[i], (unsigned long) row, sample->projection[row][0],
                     sample->projection[row][1], sample->projection[row][2], sample->projection[row][3]);
            PspPlatform_LogLine(line);
        }
    }
}
#endif

int PspGfxDl_Run(const Gfx* dl, u32 taskIndex, PspGfxDlStats* outStats) {
    PspGfxDlContext* ctx = &sPspGfxDlContext;
#if PSP_LOG_ENABLED || PSP_RENDERER_DIAGNOSTICS
    // sized so the widest stats lines cannot truncate at large counter values
    char line[768];
#endif

#if PSP_NATIVE_COVERAGE_AB
    psp_gfx_dl_native_coverage_begin();
#endif
    PspGfxColor_Init();
#if PSP_GFX_BACKEND_GU
#ifndef WORLD_GE_LEGACY
    sActiveDynaFloor = NULL;
#endif
#if !PROFILE_HW_COUNTERS && !PSP_RENDERER_DIAGNOSTICS && !PSP_ORIGINAL_FOG
    // the chain keeps its own copy of the bounds
    if (PspGfxBackend_IsGu() && PspGfxRetainedSource_Prepare()) chain_reset();
#else
    if (PspGfxBackend_IsGu()) PspGfxRetainedSource_Prepare();
#endif
#endif
    psp_gfx_dl_reset_context(ctx);
    ctx->taskIndex = taskIndex;
#if PSP_RENDERER_DIAGNOSTICS
    if (sPspGfxDlTraceArmed) {
        ctx->traceActive = 1;
        sPspGfxDlTraceArmed = 0;
        snprintf(line, sizeof(line), "[rdp-trace] begin task=%lu dl=%p cap=%u",
                 (unsigned long) taskIndex, (const void*) dl, PSP_GFX_DL_TRACE_MAX_RECORDS);
        PspPlatform_LogLine(line);
    }
#endif
    PspProfiler_CountDisplayListTask();
    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_DL_TRAVERSAL);
#if PROFILE_HW_COUNTERS
    ctx->commandSourceTimingActive = PspHwCounterProfile_IsCapturingTask();
    if (ctx->commandSourceTimingActive) {
        ctx->commandSourceStartUs = sceKernelGetSystemTimeLow();
    }
#endif
#ifdef WORLD_GE_WIDE
    if (gPaceActive) {
        __builtin_memset(sTitaniaSourceUs, 0, sizeof(sTitaniaSourceUs));
        sTitaniaSource = PSP_COMMAND_SOURCE_UNATTRIBUTED;
        sTitaniaSourceStart = sceKernelGetSystemTimeLow();
    }
#endif
#if PSP_GFX_BACKEND_GU
    retained_replay_begin(dl);
    runs_begin(dl);
#endif
    psp_gfx_dl_run_internal(ctx, dl, 0);
#if PSP_GFX_BACKEND_GU
    retained_replay_end();
    runs_end();
#ifndef WORLD_GE_LEGACY
    psp_hud_sublist_reset_frame();
#endif
#endif
#if PROFILE_HW_COUNTERS
    if (ctx->commandSourceTimingActive) {
        ctx->commandSources[ctx->commandSource].frontendUs +=
            sceKernelGetSystemTimeLow() - ctx->commandSourceStartUs;
    }
    PspHwCounterProfile_RecordCommandSources(ctx->commandSources);
#endif
#if PROFILE_TRIVIAL_REJECTS
    psp_gfx_dl_trivial_reject_scope_clear_for_task(ctx);
#endif
    psp_gfx_dl_flush_all(ctx, PSP_PROFILE_FLUSH_END_OF_TASK);
#ifdef WORLD_GE_WIDE
    if (gPaceActive) Pace_TitaniaSourcesEnd();
#endif
#if PSP_GFX_BACKEND_GU && PROFILE_CENSUS
    if (ctx->censusQuadrantChainDraws || ctx->censusQuadrantMeshDraws || ctx->censusQuadrantHudReplays) {
        PspCensus_Event(10, ctx->censusQuadrantChainDraws, ctx->censusQuadrantMeshDraws,
                        ctx->censusQuadrantHudReplays, 0, 0, 0, 0, 0);
    }
#endif
    PspGfxBackend_ClearScissor();
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_DL_TRAVERSAL);

#if PSP_LOG_ENABLED
    if ((taskIndex != 0) && ((taskIndex % 300) == 0)) {
        psp_gfx_dl_pool_report(taskIndex);
#if PROFILE_POOL_LOOKUP
        psp_gfx_dl_pool_lookup_report(taskIndex);
#endif
    }
#endif

    if (outStats != NULL) {
        *outStats = ctx->stats;
    }

#if PSP_LOG_ENABLED || PSP_RENDERER_DIAGNOSTICS
#if PSP_RENDERER_DIAGNOSTICS
    if (ctx->traceActive) {
        psp_gfx_dl_report_fog_investigation(ctx);
        snprintf(line, sizeof(line), "[rdp-trace] end task=%lu draws=%lu records=%lu dropped=%lu",
                 (unsigned long) taskIndex, (unsigned long) ctx->traceDrawIndex,
                 (unsigned long) ctx->traceRecordCount, (unsigned long) ctx->traceDroppedCount);
        PspPlatform_LogLine(line);
    }
#endif

    if ((taskIndex < 4) || ((taskIndex % 30) == 0) || (ctx->stats.commandLimitHit != 0) ||
        (ctx->stats.depthLimitHit != 0)) {
        snprintf(line, sizeof(line),
                 "[psp-dl] task=%lu cmds=%lu vtx=%lu tri=%lu drawv=%lu dl=%lu reject=%lu mtx=%lu unsup=%lu "
                 "push=%lu pop=%lu mtxReject=%lu vp=%lu invalid=%lu outside=%lu tex=%lu texReject=%lu "
                 "rgba16=%lu rgba32=%lu ci4=%lu ia8=%lu ia16=%lu texTri=%lu alphaTestTri=%lu blendTri=%lu "
                 "texRect=%lu rectReject=%lu fillRect=%lu fillPrim=%lu fillUnsup=%lu "
                 "origFogDraw=%lu origFogTri=%lu origFogBytes=%lu origFogCopies=%lu "
                 "firstUnsup=0x%02lx "
                 "cmdLimit=%lu depthLimit=%lu",
                 (unsigned long) taskIndex, (unsigned long) ctx->stats.commandCount,
                 (unsigned long) ctx->stats.vertexCount, (unsigned long) ctx->stats.triangleCount,
                 (unsigned long) ctx->stats.drawVertexCount, (unsigned long) ctx->stats.nestedDlFollowed,
                 (unsigned long) ctx->stats.nestedDlRejected, (unsigned long) ctx->stats.mtxCount,
                 (unsigned long) ctx->stats.unsupportedCount, (unsigned long) ctx->stats.mtxPushCount,
                 (unsigned long) ctx->stats.mtxPopCount, (unsigned long) ctx->stats.mtxStackRejected,
                 (unsigned long) ctx->stats.viewportCount, (unsigned long) ctx->stats.invalidVertexCount,
                 (unsigned long) ctx->stats.outsideVertexCount, (unsigned long) ctx->stats.textureCount,
                 (unsigned long) ctx->stats.textureRejected, (unsigned long) ctx->stats.rgba16TextureCount,
                 (unsigned long) ctx->stats.rgba32TextureCount,
                 (unsigned long) ctx->stats.ci4TextureCount, (unsigned long) ctx->stats.ia8TextureCount,
                 (unsigned long) ctx->stats.ia16TextureCount, (unsigned long) ctx->stats.texturedTriangleCount,
                 (unsigned long) ctx->stats.alphaTestTriangleCount,
                 (unsigned long) ctx->stats.blendTriangleCount,
                 (unsigned long) ctx->stats.textureRectangleCount,
                 (unsigned long) ctx->stats.textureRectangleRejected,
                 (unsigned long) ctx->stats.fillRectangleCount,
                 (unsigned long) ctx->stats.fillRectanglePrimitiveColorCount,
                 (unsigned long) ctx->stats.fillRectangleUnsupportedCount,
                 (unsigned long) ctx->stats.originalFogDrawCount,
                 (unsigned long) ctx->stats.originalFogTriangleCount,
                 (unsigned long) ctx->stats.originalFogVertexBytes,
                 (unsigned long) ctx->stats.originalFogVertexCopies,
                 (unsigned long) ctx->stats.firstUnsupportedOpcode,
                 (unsigned long) ctx->stats.commandLimitHit, (unsigned long) ctx->stats.depthLimitHit);
        PspPlatform_LogLine(line);
        if (ctx->hasFogDepthRange) {
            snprintf(line, sizeof(line),
                     "[psp-fog] task=%lu color=%u,%u,%u,%u factor=%d,%d range=%.2f..%.2f depth=%.2f..%.2f",
                     (unsigned long) taskIndex, ctx->fogR, ctx->fogG, ctx->fogB, ctx->fogA, ctx->fogMul,
                     ctx->fogOffset, ctx->fogRangeStart, ctx->fogRangeEnd, ctx->fogDepthMin, ctx->fogDepthMax);
            PspPlatform_LogLine(line);
        }
    }

    if (((taskIndex < 4) || ((taskIndex % 30) == 0) || (ctx->stats.commandLimitHit != 0) ||
         (ctx->stats.depthLimitHit != 0)) &&
        ((ctx->stats.vertexCount != 0) || (ctx->stats.invalidTriangleCount != 0) ||
         (ctx->stats.displayListPointerRejected != 0))) {
        snprintf(line, sizeof(line),
                 "[psp-geom] task=%lu nearW=%lu behindVtx=%lu invalidTri=%lu sharedClipTri=%lu "
                 "eyeCrossTri=%lu behindTri=%lu clippedTri=%lu nearClipTri=%lu clipRejectTri=%lu "
                 "clipGenTri=%lu clipTex=%lu/%lu clipGenVtx=%lu clipPolyMax=%lu wRatioMax=%.2f "
                 "perspSplit=%lu perspTri=%lu gpuProjTri=%lu preXformTri=%lu "
                 "degenerateTri=%lu depthTestTri=%lu depthWriteTri=%lu fogTri=%lu "
                 "ptrReject=%lu/%lu/%lu maxDlDepth=%lu",
                 (unsigned long) taskIndex, (unsigned long) ctx->stats.nearZeroWCount,
                 (unsigned long) ctx->stats.behindEyeVertexCount, (unsigned long) ctx->stats.invalidTriangleCount,
                 (unsigned long) ctx->stats.sharedClipTriangleCount,
                 (unsigned long) ctx->stats.eyePlaneCrossingTriangleCount,
                 (unsigned long) ctx->stats.behindEyeTriangleCount,
                 (unsigned long) ctx->stats.clippedTriangleCount,
                 (unsigned long) ctx->stats.nearPlaneClippedTriangleCount,
                 (unsigned long) ctx->stats.clipRejectedTriangleCount,
                 (unsigned long) ctx->stats.clipGeneratedTriangleCount,
                 (unsigned long) ctx->stats.texturedClippedTriangleCount,
                 (unsigned long) ctx->stats.untexturedClippedTriangleCount,
                 (unsigned long) ctx->stats.clipGeneratedVertexCount,
                 (unsigned long) ctx->stats.clipMaxPolygonVertexCount,
                 ctx->clipLargestWRatio,
                 (unsigned long) ctx->stats.perspectiveSplitCount,
                 (unsigned long) ctx->stats.perspectiveTriangleCount,
                 (unsigned long) ctx->stats.projectedTriangleCount,
                 (unsigned long) ctx->stats.pretransformedTriangleCount,
                 (unsigned long) ctx->stats.degenerateTriangleCount,
                 (unsigned long) ctx->stats.depthTestTriangleCount,
                 (unsigned long) ctx->stats.depthWriteTriangleCount,
                 (unsigned long) ctx->stats.fogTriangleCount,
                 (unsigned long) ctx->stats.matrixPointerRejected,
                 (unsigned long) ctx->stats.vertexPointerRejected,
                 (unsigned long) ctx->stats.displayListPointerRejected,
                 (unsigned long) ctx->stats.maxDepthReached);
        PspPlatform_LogLine(line);
    }

    if (!sLoggedTexturedClipSample && ctx->hasClipSample) {
        snprintf(line, sizeof(line),
                 "[psp-clip-sample] task=%lu verts=%lu generated=%lu w=%.3f..%.3f "
                 "ndc=%.3f..%.3f,%.3f..%.3f,%.3f..%.3f uv=%.3f..%.3f,%.3f..%.3f",
                 (unsigned long) taskIndex, (unsigned long) ctx->clipSampleVertexCount,
                 (unsigned long) ctx->clipSampleGeneratedCount, ctx->clipSampleMinW, ctx->clipSampleMaxW,
                 ctx->clipSampleMinX, ctx->clipSampleMaxX, ctx->clipSampleMinY, ctx->clipSampleMaxY,
                 ctx->clipSampleMinZ, ctx->clipSampleMaxZ, ctx->clipSampleMinU, ctx->clipSampleMaxU,
                 ctx->clipSampleMinV, ctx->clipSampleMaxV);
        PspPlatform_LogLine(line);
        sLoggedTexturedClipSample = 1;
    }

    if ((ctx->lightingVertexCount != 0) &&
        (!sLoggedFirstLightingTask || (taskIndex < 4) || ((taskIndex % 30) == 0))) {
        snprintf(line, sizeof(line),
                 "[psp-light] task=%lu vertices=%lu lights=%lu ambient=%u,%u,%u "
                 "linear=%.1f..%.1f mapped=%u..%u",
                 (unsigned long) taskIndex, (unsigned long) ctx->lightingVertexCount,
                 (unsigned long) ctx->lightCount, ctx->ambientR, ctx->ambientG, ctx->ambientB,
                 ctx->lightingRawMin, ctx->lightingRawMax, ctx->lightingMappedMin,
                 ctx->lightingMappedMax);
        PspPlatform_LogLine(line);
        sLoggedFirstLightingTask = 1;
    }

#if PSP_RENDERER_DIAGNOSTICS
    if ((taskIndex < 4) || ((taskIndex % 30) == 0) || (ctx->stats.commandLimitHit != 0) ||
        (ctx->stats.depthLimitHit != 0)) {
        u32 i;
        u32 lineUsed;

        snprintf(line, sizeof(line),
                 "[psp-vtx-hist] task=%lu cmds=%lu lit=%lu unlit=%lu",
                 (unsigned long) taskIndex,
                 (unsigned long) ctx->vtxCommandCount,
                 (unsigned long) ctx->litVertexCount,
                 (unsigned long) ctx->unlitVertexCount);
        PspPlatform_LogLine(line);

        lineUsed = (u32) snprintf(line, sizeof(line),
                                  "[psp-vtx-sizes] task=%lu",
                                  (unsigned long) taskIndex);
        for (i = 1; i <= PSP_GFX_DL_MAX_VERTICES; i++) {
            if (ctx->vtxBatchSizeHistogram[i] == 0) {
                continue;
            }
            if (lineUsed > 430) {
                PspPlatform_LogLine(line);
                lineUsed = (u32) snprintf(line, sizeof(line),
                                          "[psp-vtx-sizes] task=%lu",
                                          (unsigned long) taskIndex);
            }
            lineUsed += (u32) snprintf(line + lineUsed, sizeof(line) - lineUsed,
                                       " %lu:%lu",
                                       (unsigned long) i,
                                       (unsigned long) ctx->vtxBatchSizeHistogram[i]);
        }
        PspPlatform_LogLine(line);

        lineUsed = (u32) snprintf(line, sizeof(line),
                                  "[psp-vtx-lights] task=%lu",
                                  (unsigned long) taskIndex);
        for (i = 0; i <= 7; i++) {
            if (ctx->vtxLightCountHistogram[i] == 0) {
                continue;
            }
            lineUsed += (u32) snprintf(line + lineUsed, sizeof(line) - lineUsed,
                                       " %lu:%lu",
                                       (unsigned long) i,
                                       (unsigned long) ctx->vtxLightCountHistogram[i]);
        }
        PspPlatform_LogLine(line);
    }
#endif

#if PSP_RENDERER_DIAGNOSTICS
    // accumulated corpus, reported sparsely since it grows across tasks
    if ((taskIndex != 0) && ((taskIndex % 300) == 0)) {
        psp_gfx_dl_material_class_cache_report(taskIndex);
        psp_gfx_dl_material_corpus_report(taskIndex);
    }
#endif

    if (!sLoggedFirstDrawableTask && (ctx->stats.triangleCount != 0)) {
        snprintf(line, sizeof(line),
                 "[psp-dl-bounds] task=%lu x=%.3f..%.3f y=%.3f..%.3f z=%.3f..%.3f mtxFlags=0x%02lx "
                 "vpScale=%d,%d vpTrans=%d,%d",
                 (unsigned long) taskIndex, ctx->minX, ctx->maxX, ctx->minY, ctx->maxY, ctx->minZ, ctx->maxZ,
                 (unsigned long) ctx->matrixFlagsSeen, ctx->viewportScaleX, ctx->viewportScaleY,
                 ctx->viewportTransX, ctx->viewportTransY);
        PspPlatform_LogLine(line);
        sLoggedFirstDrawableTask = 1;
    }
#endif

    return ctx->stats.commandCount > 0;
}

#if PROFILE_HW_COUNTERS
void PspGfxDl_GetLastWork(u32* commands, u32* loadedVertices, u32* submittedVertices) {
    const PspGfxDlStats* stats = &sPspGfxDlContext.stats;

    if (commands != NULL) {
        *commands = stats->commandCount;
    }
    if (loadedVertices != NULL) {
        *loadedVertices = stats->vertexCount;
    }
    if (submittedVertices != NULL) {
        *submittedVertices = stats->drawVertexCount;
    }
}
#endif
