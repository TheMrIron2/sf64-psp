#ifndef PSP_GFX_RETAINED_SOURCES_H
#define PSP_GFX_RETAINED_SOURCES_H

#include "gfx_psp_dl.h"
#include "gfx_psp_backend.h"
#include "sf64dma.h"
#include <n64psp/lighting.h>
#include <n64psp/native_mesh.h>

#include "retained_assets.h"
#define PSP_RETAINED_CACHE_BYTES (3 * 1024 * 1024)

typedef struct {
    const Gfx* commands;
    u32 count;
} PspGfxDlRetainedSource;

typedef struct {
    u16 first, count;
} PspGfxDlRetainedFile;

typedef struct {
    const Scene* scene;
    u64 files;
} PspGfxDlRetainedScene;

typedef struct {
    n64psp_mesh_packet mesh;
    float bounds[2][3];
} PspGfxDlRetainedCache;
typedef char PspGfxDlRetainedPrefixCheck[
    (((sizeof(PspGfxDlRetainedCache) + 15) & ~(size_t) 15) == 192) ? 1 : -1
];

extern PspGfxDlRetainedStats sRetainedStats;
int PspGfxRetainedSource_Prepare(void);
PspGfxDlRetainedCache* PspGfxRetainedSource_Get(u32 slot);

typedef n64psp_lit_stream_src PspGfxRetainedCpuVertex;

typedef struct {
    PspGfxTextureHandle handle;
    const void* palette;
    PspGfxGuMeshUv uv;
    u32 otherModeL;
    u32 otherModeH;
    s32 scaleS;
    s32 scaleT;
    u8 combineMode;
    u8 combineUsesTextureAlpha;
    u8 textureEnv;
    u8 alphaTest;
    u8 blend;
    u8 premultiplied;
    u8 pointFilter;
    u8 wrapS;
    u8 wrapT;
    u8 valid;
    u8 complete;
    u8 needsExternalPalette;
    // the texture scale and generated coordinates set by the mesh itself
    u8 ownScale, texgen;
    u16 ownScaleS, ownScaleT;
} PspGfxRetainedSpanCache;

typedef struct {
    const PspGfxGuCompactLitVertex* geVertices;
    const PspGfxGuCompactLitVertex* opaqueGeVertices;
    const PspGfxGuCompactColorVertex* colorVertices;
    const PspGfxRetainedCpuVertex* cpuVertices;
    const PspGfxGuCompactPosUvVertex* posUvVertices;
    const PspGfxGuCompactColorVertex* decalVertices;
    PspGfxRetainedSpanCache* spanCache;
    n64psp_mesh_material exitMaterial;
    float boundsCenter[3];
    float boundsExtent[3];
    s16 uvOrigin[2];
    u16 count;
    u8 support, palette;
    u8 hasZeroNormal, hasVertexAlpha;
    u8 hasExitMaterial;
    u8 texgen;
    u8 geAttempted, opaqueGeAttempted, colorAttempted;
    u8 cpuAttempted, posUvAttempted, decalAttempted;
    n64psp_mesh_span spans[];
} PspGfxRetainedProgram;
extern PspGfxRetainedProgram* sRetainedPrograms[PSP_RETAINED_CACHE_SLOTS];
const PspGfxGuCompactLitVertex* PspGfxRetainedSource_GetGeVertices(u32 slot, int opaqueAlpha);
const PspGfxGuCompactColorVertex* PspGfxRetainedSource_GetColorVertices(u32 slot);
const PspGfxRetainedCpuVertex* PspGfxRetainedSource_GetCpuVertices(u32 slot);
const PspGfxGuCompactPosUvVertex* PspGfxRetainedSource_GetPosUvVertices(u32 slot);
const PspGfxGuCompactColorVertex* PspGfxRetainedSource_GetDecalVertices(u32 slot);
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
extern const char* const sRetainedExperimentNames[PSP_RETAINED_CACHE_SLOTS];
extern const u8 sRetainedExperimentOnly[PSP_RETAINED_CACHE_SLOTS];
#endif

extern const PspGfxDlRetainedSource sRetainedSources[PSP_RETAINED_CACHE_SLOTS];
extern const u8 sRetainedPersistentActors[PSP_RETAINED_CACHE_SLOTS];
typedef struct { u32 slots[2], count; } PspGfxDlRetainedWrites;
extern const PspGfxDlRetainedWrites sRetainedWrites[PSP_RETAINED_CACHE_SLOTS];
extern const n64psp_mesh_command* sRetainedContinuations[32];
extern u32 sRetainedCallerLevels;
int PspGfxRetainedSource_OutputsDead(u32 slot, u32 depth, u32 budget, int allowExperiment);
void* PspGfxRetainedSource_Allocate(u32 bytes);
u32 PspGfxRetainedSource_Find(const Gfx* commands, u32* count);

#endif
