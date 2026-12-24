#include "gfx_psp_retained_sources.h"
#include <malloc.h>
#include <pspthreadman.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include "gfx_psp_backend.h"
#include "gfx_psp_color.h"
#include "macros.h"
#include "../renderer.h"
#include "../settings.h"

#include "retained_assets.inc.c"

#define RETAINED_CHUNK_BYTES (32 * 1024)
// time spent on each image while a scene still has meshes to build
#define RETAINED_AHEAD_US 1000
// the rest is kept for meshes that are drawn
#define RETAINED_AHEAD_BYTES (PSP_RETAINED_CACHE_BYTES / 2)

static u32 sRetainedAllocatedBytes;

// nothing is freed so small requests share a chunk
void* PspGfxRetainedSource_Allocate(u32 bytes) {
    static u8* sChunk;
    static u32 sChunkLeft;
    void* allocation;

    bytes = (bytes + 15) & ~15U;
    if (bytes > PSP_RETAINED_CACHE_BYTES - sRetainedAllocatedBytes) return NULL;
    if (bytes > sChunkLeft && bytes < RETAINED_CHUNK_BYTES / 4) {
        u8* chunk = memalign(64, RETAINED_CHUNK_BYTES);

        if (chunk) {
            sChunk = chunk;
            sChunkLeft = RETAINED_CHUNK_BYTES;
        }
    }
    if (bytes <= sChunkLeft) {
        allocation = sChunk;
        sChunk += bytes;
        sChunkLeft -= bytes;
    } else {
        allocation = memalign(16, bytes);
    }
    if (allocation) sRetainedAllocatedBytes += bytes;
    return allocation;
}

typedef struct {
    const Gfx* commands;
    u16 slot;
    u16 count;
} PspGfxRetainedFindCache;

static PspGfxRetainedFindCache sRetainedFindCache[256];

u32 PspGfxRetainedSource_Find(const Gfx* commands, u32* count) {
    u32 key = (((uintptr_t) commands >> 3) ^ ((uintptr_t) commands >> 11)) & 255U;
    PspGfxRetainedFindCache* entry = &sRetainedFindCache[key];
    u32 first = 0, last = PSP_RETAINED_CACHE_SLOTS;

    if (entry->commands == commands) {
        if (entry->slot != PSP_RETAINED_CACHE_SLOTS) {
            *count = entry->count;
        }
        return entry->slot;
    }
    while (first < last) {
        u32 slot = first + (last - first) / 2;
        uintptr_t target = (uintptr_t) sRetainedSources[slot].commands;
        if ((uintptr_t) commands < target) last = slot;
        else if ((uintptr_t) commands > target) first = slot + 1;
        else {
            if (!sRetainedSources[slot].count) break;
            *count = sRetainedSources[slot].count;
            entry->commands = commands;
            entry->slot = (u16) slot;
            entry->count = (u16) sRetainedSources[slot].count;
            return slot;
        }
    }
    entry->commands = commands;
    entry->slot = PSP_RETAINED_CACHE_SLOTS;
    entry->count = 0;
    return PSP_RETAINED_CACHE_SLOTS;
}

static PspGfxDlRetainedCache* sRetainedCaches[PSP_RETAINED_CACHE_SLOTS];
PspGfxRetainedProgram* sRetainedPrograms[PSP_RETAINED_CACHE_SLOTS];
static int sRetainedBuilt[PSP_RETAINED_CACHE_SLOTS];
PspGfxDlRetainedStats sRetainedStats;

void PspGfxDl_GetRetainedStats(PspGfxDlRetainedStats* stats) {
    *stats = sRetainedStats;
}
static const void* psp_gfx_dl_retained_resolve(void* user, uint32_t raw, size_t bytes, int* immutable) {
    (void) user;
    if (!PSP_IS_NATIVE_PTR(raw) || (raw & 7) || !bytes || bytes > 64 * sizeof(Vtx)) return NULL;
    // The qualified leaf and its vertex ranges are qualified from the frozen asset object
    *immutable = 1;
    return (const void*) (uintptr_t) raw;
}

static void psp_gfx_retained_program_support(PspGfxRetainedProgram* program) {
    PspGfxTextureRequest request = {0};
    const void* palette = NULL;
    n64psp_mesh_material exitMat = {0};
    u32 i, known = 0, format = 0, size = 0;
    int supported = 1, complete = 1, hasExit = 0, ownScale = 0;
    u16 scaleS = 0, scaleT = 0;
    u8 texgen = 0;
    program->palette = 0;
    for (i = 0; i < program->count; i++) {
        const n64psp_mesh_span* span = &program->spans[i];
        const n64psp_mesh_material* material = &span->material;
        PspGfxRetainedSpanCache* cache = program->spanCache ? &program->spanCache[i] : NULL;
        int spanComplete = 1;

        if (material->flags) {
            hasExit = 1;
            if (material->flags & N64PSP_MESH_IMAGE) {
                exitMat.image = material->image;
                exitMat.flags |= N64PSP_MESH_IMAGE;
            }
            if (material->flags & N64PSP_MESH_LOAD_PALETTE) {
                exitMat.palette_image = material->palette_image;
                exitMat.flags |= N64PSP_MESH_LOAD_PALETTE;
            }
            if (material->flags & N64PSP_MESH_TEXTURE_LUT) {
                exitMat.texture_lut = material->texture_lut;
                exitMat.flags |= N64PSP_MESH_TEXTURE_LUT;
            }
            if (material->flags & N64PSP_MESH_TEXTURE_SCALE) {
                exitMat.scale_s = scaleS = material->scale_s;
                exitMat.scale_t = scaleT = material->scale_t;
                exitMat.flags |= N64PSP_MESH_TEXTURE_SCALE;
                ownScale = 1;
            }
            if (material->flags & N64PSP_MESH_TEXGEN) {
                exitMat.texgen = texgen = material->texgen;
                exitMat.flags |= N64PSP_MESH_TEXGEN;
            }
            if (material->flags & (N64PSP_MESH_IMAGE | N64PSP_MESH_TILE)) {
                exitMat.format = material->format;
                exitMat.size = material->size;
            }
            if (material->flags & N64PSP_MESH_TILE) {
                if ((exitMat.flags & N64PSP_MESH_TILE) &&
                    ((((exitMat.cms & G_TX_MIRROR) && exitMat.mask_s) !=
                      ((material->cms & G_TX_MIRROR) && material->mask_s)) ||
                     (((exitMat.cmt & G_TX_MIRROR) && exitMat.mask_t) !=
                      ((material->cmt & G_TX_MIRROR) && material->mask_t)))) {
                    exitMat.flags |= N64PSP_MESH_MIRROR_CHANGED;
                }
                exitMat.cms = material->cms;
                exitMat.cmt = material->cmt;
                exitMat.mask_s = material->mask_s;
                exitMat.mask_t = material->mask_t;
                exitMat.palette = material->palette;
                exitMat.shift_s = material->shift_s;
                exitMat.shift_t = material->shift_t;
                exitMat.flags |= N64PSP_MESH_TILE;
            }
            if (material->flags & N64PSP_MESH_SIZE) {
                exitMat.width = material->width;
                exitMat.height = material->height;
                exitMat.uls = material->uls;
                exitMat.ult = material->ult;
                exitMat.flags |= N64PSP_MESH_SIZE;
            }
        }
        if (material->flags & N64PSP_MESH_IMAGE) {
            request.pixels = (const void*) (uintptr_t) material->image;
            if (!PSP_IS_NATIVE_PTR(material->image)) {
                complete = 0;
                spanComplete = 0;
            }
        }
        if (material->flags & N64PSP_MESH_LOAD_PALETTE) {
            if (PSP_IS_NATIVE_PTR(material->palette_image)) {
                palette = (const void*) (uintptr_t) material->palette_image;
            } else {
                palette = NULL;
                program->palette = 1;
            }
        }
        if (material->flags & (N64PSP_MESH_IMAGE | N64PSP_MESH_TILE)) {
            format = material->format;
            size = material->size;
        }
        if (material->flags & N64PSP_MESH_TILE) {
            request.mirrorS = (material->cms & G_TX_MIRROR) && material->mask_s;
            request.mirrorT = (material->cmt & G_TX_MIRROR) && material->mask_t;
        }
        if (material->flags & N64PSP_MESH_SIZE) {
            request.width = material->width;
            request.height = material->height;
        }
        known |= material->flags;
        if (!span->count) continue;
        if (cache) {
            cache->ownScale = ownScale;
            cache->ownScaleS = scaleS;
            cache->ownScaleT = scaleT;
            cache->texgen = texgen;
        }
        if (texgen & N64PSP_MESH_TEXGEN_ON) program->texgen |= texgen;
        if ((known & 7) != 7 || !spanComplete) {
            complete = 0;
            continue;
        }
        request.palette = NULL;
        if (format == G_IM_FMT_RGBA && size == G_IM_SIZ_16b) request.format = PSP_GFX_TEXTURE_RGBA16;
        else if (format == G_IM_FMT_RGBA && size == G_IM_SIZ_32b) request.format = PSP_GFX_TEXTURE_RGBA32;
        else if (format == G_IM_FMT_IA && size == G_IM_SIZ_8b) request.format = PSP_GFX_TEXTURE_IA8;
        else if (format == G_IM_FMT_IA && size == G_IM_SIZ_16b) request.format = PSP_GFX_TEXTURE_IA16;
        else if (format == G_IM_FMT_CI && (size == G_IM_SIZ_4b || size == G_IM_SIZ_8b)) {
            program->palette |= palette == NULL;
            request.palette = palette ? palette : request.pixels;
            request.format = size == G_IM_SIZ_4b ? PSP_GFX_TEXTURE_CI4 : PSP_GFX_TEXTURE_CI8;
            if (cache) cache->needsExternalPalette = palette == NULL;
        } else { supported = 0; continue; }
        if (!PspGfxBackend_TextureSupported(&request)) supported = 0;
        else if (cache) cache->complete = 1;
    }
    program->exitMaterial = exitMat;
    program->hasExitMaterial = (u8) hasExit;
    program->support = complete ? (supported ? 1 : 2) : 0;
}

static void psp_gfx_retained_program_build(u32 slot, const PspGfxDlRetainedCache* cache) {
    const n64psp_mesh_packet* mesh = &cache->mesh;
    u32 count = mesh->span_count + 1;
    u32 i;
    u32 headerBytes = (sizeof(PspGfxRetainedProgram) + count * sizeof(n64psp_mesh_span) + 15U) & ~15U;
    u32 cacheBytes = count * sizeof(PspGfxRetainedSpanCache);
    PspGfxRetainedProgram* program = PspGfxRetainedSource_Allocate(headerBytes + cacheBytes);
    if (!program) return;
    for (i = 0; i < headerBytes + cacheBytes; i++) {
        ((u8*) program)[i] = 0;
    }
    program->spanCache = (PspGfxRetainedSpanCache*) ((u8*) program + headerBytes);
    program->count = n64psp_mesh_compile_spans(mesh, program->spans, count);
    if (!program->count) return;
    psp_gfx_retained_program_support(program);
    for (i = 0; i < 3; i++) {
        program->boundsCenter[i] = (cache->bounds[0][i] + cache->bounds[1][i]) * 0.5f;
        program->boundsExtent[i] = (cache->bounds[1][i] - cache->bounds[0][i]) * 0.5f + 1.0f;
    }
    program->geVertices = NULL;
    program->opaqueGeVertices = NULL;
    program->colorVertices = NULL;
    program->hasZeroNormal = 0;
    program->hasVertexAlpha = 0;
    program->uvOrigin[0] = 0;
    program->uvOrigin[1] = 0;
    for (i = 0; i < mesh->stream_count; i++) {
        const uint8_t* normal = mesh->vertices[i].color;
        s32 u = (s32) mesh->vertices[i].uv[0];
        s32 v = (s32) mesh->vertices[i].uv[1];

        if (!i || u < program->uvOrigin[0]) program->uvOrigin[0] = (s16) u;
        if (!i || v < program->uvOrigin[1]) program->uvOrigin[1] = (s16) v;
        if (!(normal[0] | normal[1] | normal[2])) program->hasZeroNormal = 1;
        if (normal[3] != 255) program->hasVertexAlpha = 1;
    }
    sRetainedPrograms[slot] = program;
}

const PspGfxRetainedCpuVertex* PspGfxRetainedSource_GetCpuVertices(u32 slot) {
    PspGfxRetainedProgram* program;
    const PspGfxDlRetainedCache* cache;
    PspGfxRetainedCpuVertex* vertices;
    u32 i, count, bytes;

    if (slot >= PSP_RETAINED_CACHE_SLOTS) return NULL;
    program = sRetainedPrograms[slot];
    cache = sRetainedCaches[slot];
    if (!program || !cache) return NULL;
    if (program->cpuVertices || program->cpuAttempted) return program->cpuVertices;
    program->cpuAttempted = 1;
    count = cache->mesh.stream_count;
    bytes = count * sizeof(*vertices);
    vertices = PspGfxRetainedSource_Allocate(bytes);
    if (!vertices) return NULL;
    for (i = 0; i < count; i++) {
        const n64psp_mesh_vertex* src = &cache->mesh.vertices[i];
        float nx = (float) (s8) src->color[0];
        float ny = (float) (s8) src->color[1];
        float nz = (float) (s8) src->color[2];
        float lenSq = nx * nx + ny * ny + nz * nz;
        if (lenSq > 0.000001f) {
            float inv = 1.0f / sqrtf(lenSq);
            nx *= inv;
            ny *= inv;
            nz *= inv;
        } else {
            nx = ny = nz = 0.0f;
        }
        vertices[i] = (PspGfxRetainedCpuVertex) {
            (float) src->uv[0], (float) src->uv[1],
            (float) src->position[0], (float) src->position[1],
            nx, ny, nz,
            (float) src->position[2],
        };
    }
    program->cpuVertices = vertices;
    return vertices;
}

const PspGfxGuCompactPosUvVertex* PspGfxRetainedSource_GetPosUvVertices(u32 slot) {
    PspGfxRetainedProgram* program;
    const PspGfxDlRetainedCache* cache;
    PspGfxGuCompactPosUvVertex* vertices;
    u32 i, count, bytes;

    if (slot >= PSP_RETAINED_CACHE_SLOTS) return NULL;
    program = sRetainedPrograms[slot];
    cache = sRetainedCaches[slot];
    if (!program || !cache) return NULL;
    if (program->posUvVertices || program->posUvAttempted) return program->posUvVertices;
    program->posUvAttempted = 1;
    count = cache->mesh.stream_count;
    bytes = count * sizeof(*vertices);
    vertices = PspGfxRetainedSource_Allocate(bytes);
    if (!vertices) return NULL;
    for (i = 0; i < count; i++) {
        const n64psp_mesh_vertex* src = &cache->mesh.vertices[i];
        vertices[i] = (PspGfxGuCompactPosUvVertex) {
            (u16) ((s32) src->uv[0] - program->uvOrigin[0]),
            (u16) ((s32) src->uv[1] - program->uvOrigin[1]),
            (s16) src->position[0], (s16) src->position[1], (s16) src->position[2],
        };
    }
    PspGfxBackendGu_SealMeshData(vertices, bytes);
    program->posUvVertices = vertices;
    return vertices;
}

const PspGfxGuCompactColorVertex* PspGfxRetainedSource_GetDecalVertices(u32 slot) {
    PspGfxRetainedProgram* program;
    const PspGfxDlRetainedCache* cache;
    PspGfxGuCompactColorVertex* vertices;
    u32 i, count, bytes;

    if (slot >= PSP_RETAINED_CACHE_SLOTS) return NULL;
    program = sRetainedPrograms[slot];
    cache = sRetainedCaches[slot];
    if (!program || !cache) return NULL;
    if (program->decalVertices || program->decalAttempted) return program->decalVertices;
    program->decalAttempted = 1;
    count = cache->mesh.stream_count;
    bytes = count * sizeof(*vertices);
    vertices = PspGfxRetainedSource_Allocate(bytes);
    if (!vertices) return NULL;
    for (i = 0; i < count; i++) {
        const n64psp_mesh_vertex* src = &cache->mesh.vertices[i];
        vertices[i] = (PspGfxGuCompactColorVertex) {
            (u16) ((s32) src->uv[0] - program->uvOrigin[0]),
            (u16) ((s32) src->uv[1] - program->uvOrigin[1]),
            ((u32) src->color[3] << 24) | 0x00FFFFFFU,
            (s16) src->position[0], (s16) src->position[1], (s16) src->position[2], 0,
        };
    }
    PspGfxBackendGu_SealMeshData(vertices, bytes);
    program->decalVertices = vertices;
    return vertices;
}

static n64psp_mesh* psp_gfx_retained_scratch(void) {
    static n64psp_mesh* sScratch;

    if (!sScratch) sScratch = malloc(sizeof(*sScratch));
    return sScratch;
}

static int psp_gfx_dl_retained_build(const Gfx* child, u32 commandsCount, u32 slot) {
    u32 i;
    PspGfxDlRetainedCache* cache;
    size_t prefix = (sizeof(PspGfxDlRetainedCache) + 15) & ~(size_t) 15;
    n64psp_mesh* mesh = psp_gfx_retained_scratch();
    n64psp_mesh_packet_plan plan;
    n64psp_mesh_command commands[N64PSP_MESH_COMMAND_LIMIT];

    sRetainedBuilt[slot] = -1;
    if (!mesh) return 0;
    for (i = 0; i < commandsCount; i++) {
        commands[i].w0 = child[i].words.w0;
        commands[i].w1 = child[i].words.w1;
    }
    if (!n64psp_mesh_build(mesh, commands, commandsCount, 1, psp_gfx_dl_retained_resolve, NULL) ||
        !n64psp_mesh_packet_plan_make(&plan, mesh)) {
        return 0;
    }
    cache = PspGfxRetainedSource_Allocate(prefix + plan.bytes);
    if (!cache || !n64psp_mesh_packet_pack_planned(&cache->mesh, (u8*) cache + prefix, plan.bytes, mesh, &plan)) {
        return 0;
    }
    sRetainedCaches[slot] = cache;
    for (i = 0; i < cache->mesh.vertex_count; i++) {
        u32 axis;
        for (axis = 0; axis < 3; axis++) {
            float value = cache->mesh.vertices[i].position[axis];
            if (!i || value < cache->bounds[0][axis]) cache->bounds[0][axis] = value;
            if (!i || value > cache->bounds[1][axis]) cache->bounds[1][axis] = value;
        }
    }
    PspGfxBackendGu_SealMeshData(cache->mesh.indices, cache->mesh.index_count * sizeof(u16));
    psp_gfx_retained_program_build(slot, cache);
    sRetainedBuilt[slot] = 1;
    return 1;
}

const n64psp_mesh_command* sRetainedContinuations[32];
u32 sRetainedCallerLevels;

const PspGfxGuCompactLitVertex* PspGfxRetainedSource_GetGeVertices(u32 slot, int opaqueAlpha) {
    PspGfxRetainedProgram* program;
    const PspGfxDlRetainedCache* cache;
    PspGfxGuCompactLitVertex* vertices;
    u32 i, count, bytes;

    if (slot >= PSP_RETAINED_CACHE_SLOTS) return NULL;
    program = sRetainedPrograms[slot];
    cache = sRetainedCaches[slot];
    if (!program || !cache || program->hasZeroNormal) return NULL;
    if (opaqueAlpha && program->hasVertexAlpha && !sRetainedPersistentActors[slot]) {
        if (program->opaqueGeVertices || program->opaqueGeAttempted) return program->opaqueGeVertices;
        program->opaqueGeAttempted = 1;
        count = cache->mesh.stream_count;
        bytes = count * sizeof(*vertices);
        vertices = PspGfxRetainedSource_Allocate(bytes);
        if (!vertices) return NULL;
        for (i = 0; i < count; i++) {
            const n64psp_mesh_vertex* vertex = &cache->mesh.vertices[i];
            vertices[i] = (PspGfxGuCompactLitVertex) {
                (u16) ((s32) vertex->uv[0] - program->uvOrigin[0]),
                (u16) ((s32) vertex->uv[1] - program->uvOrigin[1]),
                0xFFFFFFFFU,
                (s8) vertex->color[0], (s8) vertex->color[1], (s8) vertex->color[2], 0,
                (s16) vertex->position[0], (s16) vertex->position[1], (s16) vertex->position[2], 0,
            };
        }
        PspGfxBackendGu_SealMeshData(vertices, bytes);
        program->opaqueGeVertices = vertices;
        return vertices;
    }
    if (program->geVertices || program->geAttempted) return program->geVertices;
    program->geAttempted = 1;
    count = cache->mesh.stream_count;
    bytes = count * sizeof(*vertices);
    vertices = PspGfxRetainedSource_Allocate(bytes);
    if (!vertices) return NULL;
    for (i = 0; i < count; i++) {
        const n64psp_mesh_vertex* vertex = &cache->mesh.vertices[i];
        u32 alpha = sRetainedPersistentActors[slot] ? 255U : (u32) vertex->color[3];
        vertices[i] = (PspGfxGuCompactLitVertex) {
            (u16) ((s32) vertex->uv[0] - program->uvOrigin[0]),
            (u16) ((s32) vertex->uv[1] - program->uvOrigin[1]),
            (alpha << 24) | 0xFFFFFFU,
            (s8) vertex->color[0], (s8) vertex->color[1], (s8) vertex->color[2], 0,
            (s16) vertex->position[0], (s16) vertex->position[1], (s16) vertex->position[2], 0,
        };
    }
    PspGfxBackendGu_SealMeshData(vertices, bytes);
    program->geVertices = vertices;
    return vertices;
}

const PspGfxGuCompactColorVertex* PspGfxRetainedSource_GetColorVertices(u32 slot) {
    PspGfxRetainedProgram* program;
    const PspGfxDlRetainedCache* cache;
    PspGfxGuCompactColorVertex* vertices;
    u32 i, count, bytes;

    if (slot >= PSP_RETAINED_CACHE_SLOTS) return NULL;
    program = sRetainedPrograms[slot];
    cache = sRetainedCaches[slot];
    if (!program || !cache) return NULL;
    if (program->colorVertices || program->colorAttempted) return program->colorVertices;
    program->colorAttempted = 1;
    count = cache->mesh.stream_count;
    bytes = count * sizeof(*vertices);
    vertices = PspGfxRetainedSource_Allocate(bytes);
    if (!vertices) return NULL;
    for (i = 0; i < count; i++) {
        const n64psp_mesh_vertex* vertex = &cache->mesh.vertices[i];
        const u8* color = vertex->color;
        vertices[i] = (PspGfxGuCompactColorVertex) {
            (u16) ((s32) vertex->uv[0] - program->uvOrigin[0]),
            (u16) ((s32) vertex->uv[1] - program->uvOrigin[1]),
            (u32) psp_gfx_color_transfer_u8(color[0]) |
                ((u32) psp_gfx_color_transfer_u8(color[1]) << 8) |
                ((u32) psp_gfx_color_transfer_u8(color[2]) << 16) | ((u32) color[3] << 24),
            (s16) vertex->position[0], (s16) vertex->position[1], (s16) vertex->position[2], 0,
        };
    }
    PspGfxBackendGu_SealMeshData(vertices, bytes);
    program->colorVertices = vertices;
    return vertices;
}

static const Gfx* sRetainedMoved[4];

void PspRenderer_MeshMoved(const Gfx* list) {
    u32 i;

    for (i = 0; i < ARRAY_COUNT(sRetainedMoved) - 1 && sRetainedMoved[i] && sRetainedMoved[i] != list; i++) {}
    sRetainedMoved[i] = list;
}

#define RETAINED_MOVE_COMPACT(stream, type) \
    if (program->stream) { \
        type* out = (type*) program->stream; \
        for (i = 0; i < count; i++) { \
            out[i].x = (s16) moved.vertices[i].position[0]; \
            out[i].y = (s16) moved.vertices[i].position[1]; \
            out[i].z = (s16) moved.vertices[i].position[2]; \
        } \
        PspGfxBackendGu_SealMeshData(out, count * sizeof(type)); \
    }

#define RETAINED_MOVE(stream, type, x, y, z) \
    if (program->stream) { \
        type* out = (type*) program->stream; \
        for (i = 0; i < count; i++) { \
            out[i].x = moved.vertices[i].position[0]; \
            out[i].y = moved.vertices[i].position[1]; \
            out[i].z = moved.vertices[i].position[2]; \
        } \
        PspGfxBackendGu_SealMeshData(out, count * sizeof(type)); \
    }

// the order of the vertices only depends on the commands so every position keeps its place
static int psp_gfx_retained_move(u32 slot) {
    PspGfxRetainedProgram* program = sRetainedPrograms[slot];
    PspGfxDlRetainedCache* cache = sRetainedCaches[slot];
    n64psp_mesh_command commands[N64PSP_MESH_COMMAND_LIMIT];
    n64psp_mesh_packet moved;
    n64psp_mesh* mesh = psp_gfx_retained_scratch();
    void* storage = NULL;
    u32 i, axis, count;
    size_t bytes;
    int grew = 0;

    if (!mesh) return 0;
    for (i = 0; i < sRetainedSources[slot].count; i++) {
        commands[i].w0 = sRetainedSources[slot].commands[i].words.w0;
        commands[i].w1 = sRetainedSources[slot].commands[i].words.w1;
    }
    if (n64psp_mesh_build(mesh, commands, sRetainedSources[slot].count, 1, psp_gfx_dl_retained_resolve, NULL) &&
        (bytes = n64psp_mesh_packet_bytes(mesh)) != 0 && (storage = memalign(16, bytes)) != NULL &&
        n64psp_mesh_packet_pack(&moved, storage, bytes, mesh) && moved.vertex_count == cache->mesh.vertex_count) {
        count = moved.stream_count;
        for (i = 0; i < moved.vertex_count; i++) {
            for (axis = 0; axis < 3; axis++) {
                float value = moved.vertices[i].position[axis];

                cache->mesh.vertices[i].position[axis] = moved.vertices[i].position[axis];
                if (value < cache->bounds[0][axis]) {
                    cache->bounds[0][axis] = value;
                    grew = 1;
                } else if (value > cache->bounds[1][axis]) {
                    cache->bounds[1][axis] = value;
                    grew = 1;
                }
            }
        }
        RETAINED_MOVE_COMPACT(posUvVertices, PspGfxGuCompactPosUvVertex)
        RETAINED_MOVE_COMPACT(decalVertices, PspGfxGuCompactColorVertex)
        RETAINED_MOVE_COMPACT(colorVertices, PspGfxGuCompactColorVertex)
        RETAINED_MOVE_COMPACT(geVertices, PspGfxGuCompactLitVertex)
        RETAINED_MOVE_COMPACT(opaqueGeVertices, PspGfxGuCompactLitVertex)
        RETAINED_MOVE(cpuVertices, PspGfxRetainedCpuVertex, x, y, z)
        for (axis = 0; axis < 3; axis++) {
            program->boundsCenter[axis] = (cache->bounds[0][axis] + cache->bounds[1][axis]) * 0.5f;
            program->boundsExtent[axis] = (cache->bounds[1][axis] - cache->bounds[0][axis]) * 0.5f + 1.0f;
        }
    }
    free(storage);
    return grew;
}

static const Scene* volatile sRetainedScene;

// may be called while an image is drawn
void PspRenderer_SceneFiles(const Scene* scene) {
    sRetainedScene = scene;
}

// build the meshes of the files a scene loads before anything draws them
static void psp_gfx_retained_build_ahead(void) {
    static const Scene* sScene;
    static u64 sFiles;
    static u32 sNext;
    const Scene* scene = sRetainedScene;
    u32 i, started;

    if (scene != sScene) {
        sScene = scene;
        sFiles = 0;
        sNext = 0;
        for (i = 0; i < ARRAY_COUNT(sRetainedScenes); i++) {
            if (sRetainedScenes[i].scene == scene) sFiles = sRetainedScenes[i].files;
        }
    }
    if (!sFiles || sRetainedAllocatedBytes > RETAINED_AHEAD_BYTES) return;
    started = sceKernelGetSystemTimeLow();
    for (i = 0; i < ARRAY_COUNT(sRetainedFiles); i++, sNext = 0) {
        if (!(sFiles >> i & 1)) continue;
        while (sNext < sRetainedFiles[i].count) {
            u32 slot = sRetainedFiles[i].first + sNext;

            if (!sRetainedBuilt[slot] && sceKernelGetSystemTimeLow() - started >= RETAINED_AHEAD_US) return;
            PspGfxRetainedSource_Get(slot);
            sNext++;
        }
        sFiles &= ~(1ULL << i);
    }
}

// returns whether any mesh now reaches further than before
int PspGfxRetainedSource_Prepare(void) {
    u32 i, count;
    int grew = 0;

    // the last image is complete so the buffers can change
    for (i = 0; i < ARRAY_COUNT(sRetainedMoved) && sRetainedMoved[i]; i++) {
        u32 slot = PspGfxRetainedSource_Find(sRetainedMoved[i], &count);

        if (slot != PSP_RETAINED_CACHE_SLOTS && sRetainedBuilt[slot] > 0 && sRetainedPrograms[slot]) {
            grew |= psp_gfx_retained_move(slot);
        }
        sRetainedMoved[i] = NULL;
    }
    psp_gfx_retained_build_ahead();
    sRetainedCallerLevels = 0;
    sRetainedStats = (PspGfxDlRetainedStats) { 0 };
    return grew;
}

PspGfxDlRetainedCache* PspGfxRetainedSource_Get(u32 slot) {
    if (slot >= PSP_RETAINED_CACHE_SLOTS) return NULL;
    if (!sRetainedSources[slot].count) return NULL;
    if (!sRetainedBuilt[slot]) {
        psp_gfx_dl_retained_build(sRetainedSources[slot].commands, sRetainedSources[slot].count, slot);
    }
    return sRetainedBuilt[slot] > 0 ? sRetainedCaches[slot] : NULL;
}

extern Gfx gRcpSetupDLs[][9];

static int psp_gfx_retained_effect(void* user, const n64psp_mesh_command* command,
                                    n64psp_mesh_vertex_effect* effect) {
    u32 op = command->w0 >> 24;
    (void) user;
    if (op == 6) {
        u32 count, slot;
        uintptr_t address = command->w1, setup = (uintptr_t) gRcpSetupDLs;
        *effect = (n64psp_mesh_vertex_effect) { {0,0}, {0,0}, 0 };
        slot = PspGfxRetainedSource_Find((const Gfx*) address, &count);
        if (slot != PSP_RETAINED_CACHE_SLOTS) {
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
            if (!user && sRetainedExperimentOnly[slot]) return 0;
#endif
            effect->writes[0] = sRetainedWrites[slot].slots[0];
            effect->writes[1] = sRetainedWrites[slot].slots[1];
            effect->commands = count;
            return 1;
        }
        if (address >= setup && address - setup < PSP_RETAINED_SETUP_ROWS * 72U &&
            (address - setup) % 72U == 0) {
            effect->commands = 9;
            return 1;
        }
        return 0;
    }
    if (op == 4 && (!PSP_IS_NATIVE_PTR(command->w1) || (command->w1 & 7))) {
        return 0;
    }
    if (op == PSP_RENDERER_DL_OP_MTXF || op == PSP_RENDERER_DL_OP_INVALIDATE_RGBA16 ||
        (command->w0 == 0xc0000000 && !command->w1)) {
        *effect = (n64psp_mesh_vertex_effect) { {0,0}, {0,0}, 0 };
        return 1;
    }
    {
        int known = n64psp_mesh_command_effect(command, effect);
        return known;
    }
}
int PspGfxRetainedSource_OutputsDead(u32 slot, u32 depth, u32 budget, int allowExperiment) {
    u32 required;
    if (!depth || depth > 32 || slot >= PSP_RETAINED_CACHE_SLOTS) return 0;
    required = depth == 32 ? UINT32_MAX : (1u << depth) - 1;
    if ((sRetainedCallerLevels & required) != required) return 0;
    return n64psp_mesh_outputs_dead(sRetainedContinuations, depth - 1,
        sRetainedWrites[slot].slots, budget, 32, 32, psp_gfx_retained_effect,
        allowExperiment ? &allowExperiment : NULL);
}
