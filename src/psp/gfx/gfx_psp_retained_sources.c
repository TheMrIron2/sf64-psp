#include "gfx_psp_retained_sources.h"
#include <malloc.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include "gfx_psp_backend.h"
#include "gfx_psp_color.h"
#include "macros.h"
#include "../renderer.h"
#include "../settings.h"

#include "retained_assets.inc.c"

static u32 sRetainedAllocatedBytes;

void* PspGfxRetainedSource_Allocate(u32 bytes) {
    void* allocation;
    if (bytes > PSP_RETAINED_CACHE_BYTES - sRetainedAllocatedBytes) return NULL;
    allocation = memalign(16, bytes);
    if (allocation) sRetainedAllocatedBytes += bytes;
    return allocation;
}

typedef struct {
    const Gfx* commands;
    u16 slot;
    u16 count;
} PspGfxRetainedFindCache;

static PspGfxRetainedFindCache sRetainedFindCache[64];

u32 PspGfxRetainedSource_Find(const Gfx* commands, u32* count) {
    u32 key = (((uintptr_t) commands >> 3) ^ ((uintptr_t) commands >> 9)) & 63U;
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
    int supported = 1, complete = 1, hasExit = 0;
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
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
    program->colorVertices = NULL;
    program->opaqueGeVertices = NULL;
#endif
    program->hasZeroNormal = 0;
    program->hasVertexAlpha = 0;
    for (i = 0; i < mesh->stream_count; i++) {
        const uint8_t* normal = mesh->vertices[i].color;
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

const PspGfxGuPosUvVertex* PspGfxRetainedSource_GetPosUvVertices(u32 slot) {
    PspGfxRetainedProgram* program;
    const PspGfxDlRetainedCache* cache;
    PspGfxGuPosUvVertex* vertices;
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
        vertices[i] = (PspGfxGuPosUvVertex) {
            (float) src->uv[0], (float) src->uv[1],
            (float) src->position[0], (float) src->position[1], (float) src->position[2],
        };
    }
    PspGfxBackendGu_SealMeshData(vertices, bytes);
    program->posUvVertices = vertices;
    return vertices;
}

const PspGfxVertex* PspGfxRetainedSource_GetDecalVertices(u32 slot) {
    PspGfxRetainedProgram* program;
    const PspGfxDlRetainedCache* cache;
    PspGfxVertex* vertices;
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
        vertices[i] = (PspGfxVertex) {
            (float) src->uv[0], (float) src->uv[1],
            ((u32) src->color[3] << 24) | 0x00FFFFFFU,
            (float) src->position[0], (float) src->position[1], (float) src->position[2],
        };
    }
    PspGfxBackendGu_SealMeshData(vertices, bytes);
    program->decalVertices = vertices;
    return vertices;
}

static int psp_gfx_dl_retained_build(const Gfx* child, u32 commandsCount, u32 slot) {
    u32 i;
    PspGfxDlRetainedCache* cache;
    size_t bytes, prefix = (sizeof(PspGfxDlRetainedCache) + 15) & ~(size_t) 15;
    n64psp_mesh* mesh;
    n64psp_mesh_command commands[N64PSP_MESH_COMMAND_LIMIT];

    sRetainedBuilt[slot] = -1;
    mesh = malloc(sizeof(*mesh));
    if (!mesh) return 0;
    for (i = 0; i < commandsCount; i++) {
        commands[i].w0 = child[i].words.w0;
        commands[i].w1 = child[i].words.w1;
    }
    if (!n64psp_mesh_build(mesh, commands, commandsCount, 1, psp_gfx_dl_retained_resolve, NULL)) {
        free(mesh);
        return 0;
    }
    bytes = n64psp_mesh_packet_bytes(mesh);
    cache = bytes ? PspGfxRetainedSource_Allocate(prefix + bytes) : NULL;
    if (!cache || !n64psp_mesh_packet_pack(&cache->mesh,
        (u8*) cache + prefix, bytes, mesh)) {
        free(mesh);
        return 0;
    }
    free(mesh);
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

static void psp_gfx_retained_prepare_ge_vertices(void) {
    u32 slot, remaining = 512 * 1024;
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
    u32 opaqueRemaining = 64 * 1024;
#endif
    for (slot = 0; slot < PSP_RETAINED_CACHE_SLOTS; slot++) {
        const PspGfxDlRetainedCache* cache = sRetainedCaches[slot];
        PspGfxRetainedProgram* program = sRetainedPrograms[slot];
        PspGfxGuLitVertex* vertices;
        u32 i, bytes;

        if (!program || program->hasZeroNormal) continue;
        bytes = cache->mesh.stream_count * sizeof(*vertices);
        if (bytes > remaining) continue;
        vertices = PspGfxRetainedSource_Allocate(bytes);
        if (!vertices) continue;
        for (i = 0; i < cache->mesh.stream_count; i++) {
            const n64psp_mesh_vertex* vertex = &cache->mesh.vertices[i];
            vertices[i] = (PspGfxGuLitVertex) {
                vertex->uv[0], vertex->uv[1], ((u32) vertex->color[3] << 24) | 0xFFFFFFU,
                (s8) vertex->color[0], (s8) vertex->color[1], (s8) vertex->color[2], 0,
                vertex->position[0], vertex->position[1], vertex->position[2],
            };
            if (sRetainedPersistentActors[slot]) vertices[i].color |= 0xFF000000U;
        }
        PspGfxBackendGu_SealMeshData(vertices, bytes);
        program->geVertices = vertices;
        remaining -= bytes;
    }
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
    for (slot = 0; slot < PSP_RETAINED_CACHE_SLOTS; slot++) {
        PspGfxRetainedProgram* program = sRetainedPrograms[slot];
        PspGfxGuLitVertex* vertices;
        u32 i, count, bytes;

        if (!sRetainedExperimentNames[slot] || !program || !program->geVertices || !program->hasVertexAlpha) continue;
        count = sRetainedCaches[slot]->mesh.stream_count;
        bytes = count * sizeof(*vertices);
        if (bytes > opaqueRemaining) continue;
        vertices = PspGfxRetainedSource_Allocate(bytes);
        if (!vertices) continue;
        for (i = 0; i < count; i++) {
            vertices[i] = program->geVertices[i];
            vertices[i].color |= 0xFF000000U;
        }
        PspGfxBackendGu_SealMeshData(vertices, bytes);
        program->opaqueGeVertices = vertices;
        opaqueRemaining -= bytes;
    }

    for (slot = 0; slot < PSP_RETAINED_CACHE_SLOTS; slot++) {
        const PspGfxDlRetainedCache* cache = sRetainedCaches[slot];
        PspGfxRetainedProgram* program = sRetainedPrograms[slot];
        PspGfxVertex* vertices;
        u32 i, bytes;

        if (!sRetainedExperimentNames[slot] || !program) continue;
        bytes = cache->mesh.stream_count * sizeof(*vertices);
        if (bytes > remaining) continue;
        vertices = PspGfxRetainedSource_Allocate(bytes);
        if (!vertices) continue;
        for (i = 0; i < cache->mesh.stream_count; i++) {
            const n64psp_mesh_vertex* vertex = &cache->mesh.vertices[i];
            const u8* color = vertex->color;
            vertices[i] = (PspGfxVertex) {
                vertex->uv[0], vertex->uv[1],
                (u32) psp_gfx_color_transfer_u8(color[0]) |
                    ((u32) psp_gfx_color_transfer_u8(color[1]) << 8) |
                    ((u32) psp_gfx_color_transfer_u8(color[2]) << 16) | ((u32) color[3] << 24),
                vertex->position[0], vertex->position[1], vertex->position[2],
            };
        }
        PspGfxBackendGu_SealMeshData(vertices, bytes);
        program->colorVertices = vertices;
        remaining -= bytes;
    }
#endif
}

void PspGfxRetainedSource_Prepare(void) {
    static int prepared;
    static int geVerticesPrepared;
    u32 slot;
    if (!prepared) {
        for (slot = 0; slot < PSP_RETAINED_CACHE_SLOTS; slot++) {
            PspGfxRetainedSource_Get(slot);
        }
        prepared = 1;
    }
    if (!geVerticesPrepared && PspSettings_PrepareGePersistentVertices()) {
        psp_gfx_retained_prepare_ge_vertices();
        geVerticesPrepared = 1;
    }
    sRetainedCallerLevels = 0;
    sRetainedStats = (PspGfxDlRetainedStats) { 0 };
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
