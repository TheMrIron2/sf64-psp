#if PSP_GFX_BACKEND_GU
#include <n64psp/native_mesh.h>

#include "gfx_psp_retained_sources.h"

#ifdef PSP_NATIVE_WORLD_EXPERIMENT
#include "experiments/native-bolse/regions.inc.c"
#define RETAINED_REJECT(reason) World_RejectLeaf(ctx, child, experiment, reason)
#else
#define RETAINED_REJECT(reason) 0
#endif

static PspGfxDlRetainedCache* sRetainedCache;

#define PSP_DEFERRED_POOL_SIZE 16

typedef struct {
    const PspGfxDlRetainedCache* cache;
    u32 mask[2];
    float modelview[4][4];
    u32 projectionSnapshot;
    u32 projectionSerial;
    u32 geometryMode;
    u32 lightCount;
    u32 groupedLightCount;
    int hasProjection;
    u8 refCount;
    n64psp_vec4f ambient;
    n64psp_directional_lightf lights[7];
} PspGfxDlDeferredEntry;

static PspGfxDlDeferredEntry sDeferredPool[PSP_DEFERRED_POOL_SIZE];
static u8 sDeferredSlotOwner[64];
static u32 sDeferredUsedMask;

static void psp_gfx_dl_deferred_reset(void) {
    u32 i;
    sPspGfxDlDeferredSlotsActive = 0;
    sDeferredUsedMask = 0;
    for (i = 0; i < 64; i++) {
        sDeferredSlotOwner[i] = 0xFF;
    }
    for (i = 0; i < PSP_DEFERRED_POOL_SIZE; i++) {
        sDeferredPool[i].refCount = 0;
        sDeferredPool[i].projectionSnapshot = PSP_GFX_DL_NO_PROJECTION_SNAPSHOT;
    }
}

static void psp_gfx_dl_deferred_release_entry(PspGfxDlContext* ctx, u32 idx) {
    u32 snap = sDeferredPool[idx].projectionSnapshot;
    if (snap < PSP_GFX_DL_PROJECTION_SNAPSHOTS && ctx->projectionSnapshots[snap].refCount != 0) {
        ctx->projectionSnapshots[snap].refCount--;
    }
    sDeferredPool[idx].projectionSnapshot = PSP_GFX_DL_NO_PROJECTION_SNAPSHOT;
    sDeferredPool[idx].refCount = 0;
    sDeferredPool[idx].mask[0] = 0;
    sDeferredPool[idx].mask[1] = 0;
    sDeferredUsedMask &= ~(1u << idx);
    if (sDeferredUsedMask == 0) {
        sPspGfxDlDeferredSlotsActive = 0;
    }
}

static void psp_gfx_dl_deferred_clear(PspGfxDlContext* ctx, u32 first, u32 count) {
    u32 end = first + count;
    u32 slot;
    for (slot = first; slot < end; slot++) {
        u8 owner = sDeferredSlotOwner[slot];
        if (owner != 0xFF) {
            sDeferredSlotOwner[slot] = 0xFF;
            sDeferredPool[owner].mask[slot >> 5] &= ~(1u << (slot & 31));
            if (--sDeferredPool[owner].refCount == 0) {
                psp_gfx_dl_deferred_release_entry(ctx, owner);
            }
        }
    }
}

static __attribute__((noinline)) void psp_gfx_dl_deferred_materialize_owner(PspGfxDlContext* ctx, u32 owner) {
    Vtx vertices[64];
    PspGfxDlDeferredEntry entry = sDeferredPool[owner];
    const PspGfxDlRetainedCache* cache = entry.cache;
    u32 mask0 = entry.mask[0];
    u32 mask1 = entry.mask[1];
    u32 snap = entry.projectionSnapshot;
    float savedModelview[4][4];
    float savedProjection[4][4];
    u32 savedProjSerial = ctx->projectionSerial;
    u32 savedCurSnap = ctx->currentProjectionSnapshot;
    u32 savedGeom = ctx->geometryMode;
    u32 savedLightCount = ctx->lightCount;
    u32 savedGroupedCount = ctx->groupedLightCount;
    int savedHasProj = ctx->hasProjection;
    int savedHasMv = ctx->hasModelview;
    int savedLightDirty = ctx->lightingStateDirty;
    n64psp_vec4f savedAmbient = sPspGfxDlLightingAmbient;
    n64psp_directional_lightf savedLights[7];
    u32 effectiveCount = entry.groupedLightCount ? entry.groupedLightCount : entry.lightCount;
    u32 savedEffectiveCount = savedGroupedCount ? savedGroupedCount : savedLightCount;
    u32 i, slot = 0;

    for (i = 0; i < 64; i++) {
        if (sDeferredSlotOwner[i] == owner) {
            sDeferredSlotOwner[i] = 0xFF;
        }
    }
    sDeferredPool[owner].refCount = 0;
    sDeferredPool[owner].mask[0] = 0;
    sDeferredPool[owner].mask[1] = 0;
    sDeferredPool[owner].projectionSnapshot = PSP_GFX_DL_NO_PROJECTION_SNAPSHOT;
    sDeferredUsedMask &= ~(1u << owner);
    if (sDeferredUsedMask == 0) {
        sPspGfxDlDeferredSlotsActive = 0;
    }

    if (!cache || (mask0 | mask1) == 0) {
        if (snap < PSP_GFX_DL_PROJECTION_SNAPSHOTS && ctx->projectionSnapshots[snap].refCount != 0) {
            ctx->projectionSnapshots[snap].refCount--;
        }
        return;
    }

    psp_gfx_dl_mtx_copy(savedModelview, ctx->modelview);
    psp_gfx_dl_mtx_copy(savedProjection, ctx->projection);
    if (savedEffectiveCount) {
        const n64psp_directional_lightf* srcLights =
            savedGroupedCount ? sPspGfxDlGroupedLightingLights : sPspGfxDlLightingLights;
        for (i = 0; i < savedEffectiveCount; i++) {
            savedLights[i] = srcLights[i];
        }
    }

    psp_gfx_dl_mtx_copy(ctx->modelview, entry.modelview);
    ctx->hasModelview = 1;
    ctx->hasProjection = entry.hasProjection;
    if (snap < PSP_GFX_DL_PROJECTION_SNAPSHOTS) {
        psp_gfx_dl_mtx_copy(ctx->projection, ctx->projectionSnapshots[snap].matrix);
        ctx->projectionSerial = entry.projectionSerial;
        ctx->currentProjectionSnapshot = snap;
    }
    ctx->geometryMode = entry.geometryMode;
    ctx->lightCount = entry.lightCount;
    ctx->groupedLightCount = entry.groupedLightCount;
    ctx->lightingStateDirty = 0;
    sPspGfxDlLightingAmbient = entry.ambient;
    if (effectiveCount) {
        n64psp_directional_lightf* dstLights =
            entry.groupedLightCount ? sPspGfxDlGroupedLightingLights : sPspGfxDlLightingLights;
        for (i = 0; i < effectiveCount; i++) {
            dstLights[i] = entry.lights[i];
        }
    }
    ctx->alignedMatricesValid = 0;

    while (slot < 64) {
        u32 first = slot, count = 0;
        if (!(((slot < 32 ? mask0 : mask1) >> (slot & 31)) & 1u) ||
            cache->mesh.final_slots[slot] == N64PSP_MESH_EMPTY) {
            slot++;
            continue;
        }
        while (slot < 64 && (((slot < 32 ? mask0 : mask1) >> (slot & 31)) & 1u) &&
               cache->mesh.final_slots[slot] != N64PSP_MESH_EMPTY) {
            vertices[count++] = *(const Vtx*) &cache->mesh.vertices[cache->mesh.final_slots[slot++]];
        }
        psp_gfx_dl_load_vertices(ctx, vertices, count, first);
    }

    psp_gfx_dl_mtx_copy(ctx->modelview, savedModelview);
    psp_gfx_dl_mtx_copy(ctx->projection, savedProjection);
    ctx->hasModelview = savedHasMv;
    ctx->hasProjection = savedHasProj;
    ctx->projectionSerial = savedProjSerial;
    ctx->currentProjectionSnapshot = savedCurSnap;
    ctx->geometryMode = savedGeom;
    ctx->lightCount = savedLightCount;
    ctx->groupedLightCount = savedGroupedCount;
    ctx->lightingStateDirty = savedLightDirty;
    sPspGfxDlLightingAmbient = savedAmbient;
    if (savedEffectiveCount) {
        n64psp_directional_lightf* dstLights =
            savedGroupedCount ? sPspGfxDlGroupedLightingLights : sPspGfxDlLightingLights;
        for (i = 0; i < savedEffectiveCount; i++) {
            dstLights[i] = savedLights[i];
        }
    }
    ctx->alignedMatricesValid = 0;
    if (snap < PSP_GFX_DL_PROJECTION_SNAPSHOTS && ctx->projectionSnapshots[snap].refCount != 0) {
        ctx->projectionSnapshots[snap].refCount--;
    }
}

static void psp_gfx_dl_deferred_check_tri(PspGfxDlContext* ctx, u8 a, u8 b, u8 c) {
    if (a < 64 && sDeferredSlotOwner[a] != 0xFF) psp_gfx_dl_deferred_materialize_owner(ctx, sDeferredSlotOwner[a]);
    if (b < 64 && sDeferredSlotOwner[b] != 0xFF) psp_gfx_dl_deferred_materialize_owner(ctx, sDeferredSlotOwner[b]);
    if (c < 64 && sDeferredSlotOwner[c] != 0xFF) psp_gfx_dl_deferred_materialize_owner(ctx, sDeferredSlotOwner[c]);
}

static void psp_gfx_dl_deferred_check_tri2(PspGfxDlContext* ctx, u8 a0, u8 b0, u8 c0, u8 a1, u8 b1, u8 c1) {
    if (a0 < 64 && sDeferredSlotOwner[a0] != 0xFF) psp_gfx_dl_deferred_materialize_owner(ctx, sDeferredSlotOwner[a0]);
    if (b0 < 64 && sDeferredSlotOwner[b0] != 0xFF) psp_gfx_dl_deferred_materialize_owner(ctx, sDeferredSlotOwner[b0]);
    if (c0 < 64 && sDeferredSlotOwner[c0] != 0xFF) psp_gfx_dl_deferred_materialize_owner(ctx, sDeferredSlotOwner[c0]);
    if (a1 < 64 && sDeferredSlotOwner[a1] != 0xFF) psp_gfx_dl_deferred_materialize_owner(ctx, sDeferredSlotOwner[a1]);
    if (b1 < 64 && sDeferredSlotOwner[b1] != 0xFF) psp_gfx_dl_deferred_materialize_owner(ctx, sDeferredSlotOwner[b1]);
    if (c1 < 64 && sDeferredSlotOwner[c1] != 0xFF) psp_gfx_dl_deferred_materialize_owner(ctx, sDeferredSlotOwner[c1]);
}

static void psp_gfx_dl_deferred_record(PspGfxDlContext* ctx, u32 slot) {
    const PspGfxDlRetainedWrites* writes = &sRetainedWrites[slot];
    u32 w0 = writes->slots[0];
    u32 w1 = writes->slots[1];
    u32 effectiveCount, idx, freeMask, bits, snap;
    PspGfxDlDeferredEntry* entry;

    if (!writes->count) return;
    if (sDeferredUsedMask) {
        bits = w0;
        while (bits) {
            u32 s = (u32) __builtin_ctz(bits);
            u8 owner = sDeferredSlotOwner[s];
            bits &= bits - 1u;
            if (owner != 0xFF) {
                sDeferredSlotOwner[s] = 0xFF;
                sDeferredPool[owner].mask[0] &= ~(1u << s);
                if (--sDeferredPool[owner].refCount == 0) {
                    psp_gfx_dl_deferred_release_entry(ctx, owner);
                }
            }
        }
        bits = w1;
        while (bits) {
            u32 s = 32u + (u32) __builtin_ctz(bits);
            u8 owner = sDeferredSlotOwner[s];
            bits &= bits - 1u;
            if (owner != 0xFF) {
                sDeferredSlotOwner[s] = 0xFF;
                sDeferredPool[owner].mask[1] &= ~(1u << (s - 32u));
                if (--sDeferredPool[owner].refCount == 0) {
                    psp_gfx_dl_deferred_release_entry(ctx, owner);
                }
            }
        }
    }

    freeMask = ~sDeferredUsedMask & ((1u << PSP_DEFERRED_POOL_SIZE) - 1u);
    if (!freeMask) {
        psp_gfx_dl_deferred_materialize_owner(ctx, 0);
        idx = 0;
    } else {
        idx = (u32) __builtin_ctz(freeMask);
    }

    entry = &sDeferredPool[idx];
    sDeferredUsedMask |= 1u << idx;
    entry->cache = sRetainedCache;
    entry->mask[0] = w0;
    entry->mask[1] = w1;
    entry->refCount = (u8) writes->count;
    bits = w0;
    while (bits) {
        u32 s = (u32) __builtin_ctz(bits);
        bits &= bits - 1u;
        sDeferredSlotOwner[s] = (u8) idx;
    }
    bits = w1;
    while (bits) {
        u32 s = 32u + (u32) __builtin_ctz(bits);
        bits &= bits - 1u;
        sDeferredSlotOwner[s] = (u8) idx;
    }

    psp_gfx_dl_mtx_copy(entry->modelview, ctx->modelview);
    entry->hasProjection = ctx->hasProjection;
    entry->projectionSerial = ctx->projectionSerial;
    snap = ctx->currentProjectionSnapshot;
    if (ctx->hasProjection && snap < PSP_GFX_DL_PROJECTION_SNAPSHOTS &&
        ctx->projectionSnapshots[snap].serial == ctx->projectionSerial) {
        ctx->projectionSnapshots[snap].refCount++;
        entry->projectionSnapshot = snap;
    } else {
        entry->projectionSnapshot = psp_gfx_dl_prepare_vertex_projection(ctx, 1);
    }
    entry->geometryMode = ctx->geometryMode;
    entry->lightCount = ctx->lightCount;
    entry->groupedLightCount = ctx->groupedLightCount;
    entry->ambient = sPspGfxDlLightingAmbient;
    effectiveCount = ctx->groupedLightCount ? ctx->groupedLightCount : ctx->lightCount;
    if ((ctx->geometryMode & G_LIGHTING) && effectiveCount) {
        const n64psp_directional_lightf* lights =
            ctx->groupedLightCount ? sPspGfxDlGroupedLightingLights : sPspGfxDlLightingLights;
        u32 i;
        for (i = 0; i < effectiveCount; i++) {
            entry->lights[i] = lights[i];
        }
    }
    sPspGfxDlDeferredSlotsActive = 1;
#if PSP_GFX_DL_HOT_STATS || PROFILE_HW_COUNTERS
    ctx->stats.vertexCount += sRetainedCache->mesh.loaded_count;
#endif
}

// both texture modes draw white vertices with their own alpha
static inline int psp_gfx_dl_retained_decal(const PspGfxDlContext* ctx) {
    return !(ctx->geometryMode & G_LIGHTING) && ctx->textureEnabled &&
           (ctx->combineMode == PSP_GFX_DL_COMBINE_DECAL_RGBA ||
            (ctx->combineMode == PSP_GFX_DL_COMBINE_DECAL_RGB && (ctx->geometryMode & G_SHADE)));
}

static __attribute__((noinline)) int psp_gfx_dl_retained_materials(const PspGfxDlContext* ctx) {
    PspGfxTextureRequest request = { 0 };
    const void* palette = ctx->texturePalette;
    u32 i, fmt = ctx->textureFormat, size = ctx->textureSize;
    request.width = ctx->textureWidth;
    request.height = ctx->textureHeight;
    request.pixels = ctx->textureImage;
    request.mirrorS = (ctx->textureCms & G_TX_MIRROR) && ctx->textureMaskS;
    request.mirrorT = (ctx->textureCmt & G_TX_MIRROR) && ctx->textureMaskT;
    for (i = 0; i < sRetainedCache->mesh.action_count; i++) {
        const n64psp_mesh_action* action = &sRetainedCache->mesh.actions[i];
        u32 w0 = action->w0, w1 = action->w1;
        if (action->kind == N64PSP_MESH_MATERIAL) {
            switch (w0 >> 24) {
                case 0xfd:
                    fmt = (w0 >> 21) & 7;
                    size = (w0 >> 19) & 3;
                    request.pixels = psp_gfx_dl_resolve_ptr(ctx, w1);
                    break;
                case 0xf5:
                    fmt = (w0 >> 21) & 7;
                    size = (w0 >> 19) & 3;
                    request.mirrorS = ((w1 >> 8) & G_TX_MIRROR) && ((w1 >> 4) & 15);
                    request.mirrorT = ((w1 >> 18) & G_TX_MIRROR) && ((w1 >> 14) & 15);
                    break;
                case 0xf2:
                    request.width = ((w1 >> 12) & 4095) / 4 + 1;
                    request.height = (w1 & 4095) / 4 + 1;
                    break;
                case 0xf0:
                    if (fmt == G_IM_FMT_RGBA && size == G_IM_SIZ_16b && request.pixels) {
                        palette = request.pixels;
                    }
                    break;
            }
        } else if (action->kind == N64PSP_MESH_SPAN && ctx->textureEnabled) {
            if (!request.pixels) return 0;
            request.palette = NULL;
            if (fmt == G_IM_FMT_RGBA && size == G_IM_SIZ_16b) request.format = PSP_GFX_TEXTURE_RGBA16;
            else if (fmt == G_IM_FMT_RGBA && size == G_IM_SIZ_32b) request.format = PSP_GFX_TEXTURE_RGBA32;
            else if (fmt == G_IM_FMT_IA && size == G_IM_SIZ_8b) request.format = PSP_GFX_TEXTURE_IA8;
            else if (fmt == G_IM_FMT_IA && size == G_IM_SIZ_16b) request.format = PSP_GFX_TEXTURE_IA16;
            else if (fmt == G_IM_FMT_CI && (size == G_IM_SIZ_4b || size == G_IM_SIZ_8b)) {
                if (!palette) return 0;
                request.palette = palette;
                request.format = size == G_IM_SIZ_4b ? PSP_GFX_TEXTURE_CI4 : PSP_GFX_TEXTURE_CI8;
            } else return 0;
            if (!PspGfxBackend_TextureSupported(&request)) return 0;
        }
    }
    return 1;
}

static __attribute__((noinline)) void psp_gfx_dl_retained_vertices(PspGfxDlContext* ctx,
    PspGfxVertex* vertices, const n64psp_mesh_vertex* source, u32 count, int premultiplied) {
    u32 j;
    int lit = (ctx->geometryMode & G_LIGHTING) != 0;
    int primMod = ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA;
    int primWhite = (ctx->primitiveR & ctx->primitiveG & ctx->primitiveB) == 255U;
    for (j = 0; j < count; j++) {
        sPspGfxDlLightingNormals[j] = *(const n64psp_snorm8x4*) source[j].color;
    }
    if (lit) {
        n64psp_directional_light_snorm8_batch(sPspGfxDlLightingOutput, &ctx->alignedMatrices.modelview,
            sPspGfxDlLightingNormals,
            ctx->groupedLightCount ? sPspGfxDlGroupedLightingLights : sPspGfxDlLightingLights,
            &sPspGfxDlLightingAmbient, ctx->groupedLightCount ? ctx->groupedLightCount : ctx->lightCount,
            count);
    }
    for (j = 0; j < count; j++) {
        const n64psp_mesh_vertex* vertex = &source[j];
        u32 r, g, b, a = vertex->color[3];
        if (lit) {
            r = psp_gfx_dl_remap_lighting(sPspGfxDlLightingOutput[j].x);
            g = psp_gfx_dl_remap_lighting(sPspGfxDlLightingOutput[j].y);
            b = psp_gfx_dl_remap_lighting(sPspGfxDlLightingOutput[j].z);
        } else {
            r = psp_gfx_color_transfer_u8(vertex->color[0]);
            g = psp_gfx_color_transfer_u8(vertex->color[1]);
            b = psp_gfx_color_transfer_u8(vertex->color[2]);
        }
        if (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA) {
            a = 255;
        } else if (primMod) {
            if (!primWhite) {
                r = (r * ctx->primitiveR) / 255U;
                g = (g * ctx->primitiveG) / 255U;
                b = (b * ctx->primitiveB) / 255U;
            }
            a = ctx->primitiveA;
        } else if (psp_gfx_dl_retained_decal(ctx)) {
            r = g = b = 255;
        }
        vertices[j].u = vertex->uv[0];
        vertices[j].v = vertex->uv[1];
        vertices[j].color = psp_gfx_dl_pack_rgba_u8(r, g, b, a, premultiplied);
        vertices[j].x = vertex->position[0];
        vertices[j].y = vertex->position[1];
        vertices[j].z = vertex->position[2];
    }
}

static __attribute__((noinline)) int psp_gfx_dl_retained_cpu_lit_fast(const PspGfxDlContext* ctx, PspGfxVertex* dst,
                                                                      const PspGfxRetainedCpuVertex* src, u32 count,
                                                                      int premultiplied) {
    const n64psp_mat4f* mv = &ctx->alignedMatrices.modelview;
    u32 lightCount = ctx->groupedLightCount ? ctx->groupedLightCount : ctx->lightCount;
    const n64psp_directional_lightf* lights =
        ctx->groupedLightCount ? sPspGfxDlGroupedLightingLights : sPspGfxDlLightingLights;
    n64psp_directional_lightf modelLights[2] __attribute__((aligned(16)));
    float n0, n1, n2, d01, d02, d12, eps, invScale;
    u32 alphaOrMask, i;
    int primMod;

    if (premultiplied || !(ctx->geometryMode & G_LIGHTING) || lightCount == 0 || lightCount > 2) {
        return 0;
    }
    primMod = ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA;
    if (primMod && (ctx->primitiveR & ctx->primitiveG & ctx->primitiveB) != 255U) {
        return 0;
    }
    if (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA) {
        alphaOrMask = 0xFF000000U;
    } else if (primMod) {
        alphaOrMask = (u32) ctx->primitiveA << 24;
    } else {
        return 0;
    }

    // Check orthogonal x uniform scale so light directions transform into model space once
    n0 = mv->m[0][0] * mv->m[0][0] + mv->m[0][1] * mv->m[0][1] + mv->m[0][2] * mv->m[0][2];
    if (n0 <= 0.000001f) return 0;
    n1 = mv->m[1][0] * mv->m[1][0] + mv->m[1][1] * mv->m[1][1] + mv->m[1][2] * mv->m[1][2];
    n2 = mv->m[2][0] * mv->m[2][0] + mv->m[2][1] * mv->m[2][1] + mv->m[2][2] * mv->m[2][2];
    d01 = mv->m[0][0] * mv->m[1][0] + mv->m[0][1] * mv->m[1][1] + mv->m[0][2] * mv->m[1][2];
    d02 = mv->m[0][0] * mv->m[2][0] + mv->m[0][1] * mv->m[2][1] + mv->m[0][2] * mv->m[2][2];
    d12 = mv->m[1][0] * mv->m[2][0] + mv->m[1][1] * mv->m[2][1] + mv->m[1][2] * mv->m[2][2];
    eps = n0 * 0.0005f;
    if (__builtin_fabsf(n1 - n0) > eps || __builtin_fabsf(n2 - n0) > eps ||
        __builtin_fabsf(d01) > eps || __builtin_fabsf(d02) > eps || __builtin_fabsf(d12) > eps) {
        return 0;
    }

#ifdef __PSP__
    __asm__ volatile (
        "mtv %1, S000\n\t"
        "vnop\n\t"
        "vnop\n\t"
        "vrsq.s S000, S000\n\t"
        "mfv %0, S000\n\t"
        : "=r"(invScale)
        : "r"(n0)
    );
#else
    invScale = 1.0f / sqrtf(n0);
#endif

    for (i = 0; i < lightCount; i++) {
        const n64psp_directional_lightf* l = &lights[i];
        modelLights[i].direction.x = (mv->m[0][0] * l->direction.x + mv->m[0][1] * l->direction.y + mv->m[0][2] * l->direction.z) * invScale;
        modelLights[i].direction.y = (mv->m[1][0] * l->direction.x + mv->m[1][1] * l->direction.y + mv->m[1][2] * l->direction.z) * invScale;
        modelLights[i].direction.z = (mv->m[2][0] * l->direction.x + mv->m[2][1] * l->direction.y + mv->m[2][2] * l->direction.z) * invScale;
        modelLights[i].direction.w = 0.0f;
        modelLights[i].color = l->color;
    }

    n64psp_modelspace_light_stream_opaque((n64psp_lit_stream_dst*) dst, src, modelLights,
                                          &sPspGfxDlLightingAmbient, gPspGfxColorTransferLut,
                                          alphaOrMask, lightCount, count);
    return 1;
}

static u32 sPspGfxDlRetainedLightingSerial;

static const PspGfxGuMeshLighting* psp_gfx_dl_retained_lighting_mode(const PspGfxDlContext* ctx,
                                                                   int hasZeroNormal, PspGeLightingMode mode) {
    u32 count = ctx->groupedLightCount ? ctx->groupedLightCount : ctx->lightCount;
    const n64psp_directional_lightf* lights = ctx->groupedLightCount ? sPspGfxDlGroupedLightingLights :
                                                                     sPspGfxDlLightingLights;
    PspGfxGuMeshLighting* lighting = &sPspGfxDlRetainedLighting;
    u32 i;
    u8 r, g, b;
    float gain;

    if (mode == PSP_GE_LIGHTING_OFF || !(ctx->geometryMode & G_LIGHTING) || count > 2 || hasZeroNormal) {
        return NULL;
    }
    if (sPspGfxDlRetainedLightingValid && lighting->powered == (mode == PSP_GE_LIGHTING_POWERED)) return lighting;

    *lighting = (PspGfxGuMeshLighting) { 0 };
    r = psp_gfx_dl_remap_lighting(ctx->ambientR);
    g = psp_gfx_dl_remap_lighting(ctx->ambientG);
    b = psp_gfx_dl_remap_lighting(ctx->ambientB);
    lighting->ambient = psp_gfx_dl_pack_rgba_u8(r, g, b, 255, 0);
    lighting->powered = mode == PSP_GE_LIGHTING_POWERED;
    // Fit the diffuse response at a dot product of one half
    gain = lighting->powered ? 1.41421356f : 2.0f;
    for (i = 0; i < count; i++) {
        const n64psp_directional_lightf* light = &lights[i];
        u32 dr, dg, db, split;
        if (light->direction.x == 0.0f && light->direction.y == 0.0f && light->direction.z == 0.0f) continue;
        dr = (u32) ((psp_gfx_dl_remap_lighting(ctx->ambientR + light->color.x * 0.5f) - r) * gain + 0.5f);
        dg = (u32) ((psp_gfx_dl_remap_lighting(ctx->ambientG + light->color.y * 0.5f) - g) * gain + 0.5f);
        db = (u32) ((psp_gfx_dl_remap_lighting(ctx->ambientB + light->color.z * 0.5f) - b) * gain + 0.5f);
        if (!(dr | dg | db)) continue;
        split = (dr | dg | db) > 255;
        lighting->lights[lighting->count++] = (PspGfxGuMeshLight) {
            light->direction.x, light->direction.y, light->direction.z,
            psp_gfx_dl_pack_rgba_u8(dr >> split, dg >> split, db >> split, 0, 0),
        };
        if (split) {
            lighting->lights[lighting->count++] = (PspGfxGuMeshLight) {
                light->direction.x, light->direction.y, light->direction.z,
                psp_gfx_dl_pack_rgba_u8((dr + 1) >> 1, (dg + 1) >> 1, (db + 1) >> 1, 0, 0),
            };
        }
    }
    if (++sPspGfxDlRetainedLightingSerial == 0) sPspGfxDlRetainedLightingSerial = 1;
    lighting->serial = sPspGfxDlRetainedLightingSerial;
    sPspGfxDlRetainedLightingValid = 1;
    return lighting;
}

static const PspGfxGuMeshLighting* psp_gfx_dl_retained_lighting(const PspGfxDlContext* ctx,
                                                              int hasZeroNormal) {
    return psp_gfx_dl_retained_lighting_mode(ctx, hasZeroNormal, PspSettings_GetGeLighting());
}

// a primitive tint scales the lights so the vertices can stay static
static __attribute__((noinline)) const PspGfxGuMeshLighting* psp_gfx_dl_retained_tint(
    const PspGfxDlContext* ctx, const PspGfxGuMeshLighting* base) {
    static PspGfxGuMeshLighting tinted;
    static u32 baseSerial, tint;
    u32 color = psp_gfx_dl_pack_rgba_u8(ctx->primitiveR, ctx->primitiveG, ctx->primitiveB, ctx->primitiveA, 0);
    u32 i;

    if (tinted.serial && baseSerial == base->serial && tint == color) return &tinted;
    baseSerial = base->serial;
    tint = color;
    tinted = *base;
#define RETAINED_TINT(value, alpha)                                        \
    psp_gfx_dl_pack_rgba_u8(((value) & 0xFF) * ctx->primitiveR / 255U,         \
                            (((value) >> 8) & 0xFF) * ctx->primitiveG / 255U,  \
                            (((value) >> 16) & 0xFF) * ctx->primitiveB / 255U, alpha, 0)
    tinted.ambient = RETAINED_TINT(base->ambient, ctx->primitiveA);
    for (i = 0; i < base->count; i++) tinted.lights[i].diffuse = RETAINED_TINT(base->lights[i].diffuse, 0);
#undef RETAINED_TINT
    if (++sPspGfxDlRetainedLightingSerial == 0) sPspGfxDlRetainedLightingSerial = 1;
    tinted.serial = sPspGfxDlRetainedLightingSerial;
    return &tinted;
}

static __attribute__((noinline)) void psp_gfx_dl_retained_lit_vertices(const PspGfxDlContext* ctx, PspGfxGuLitVertex* vertices,
                                                                       const n64psp_mesh_vertex* source, u32 count) {
    u32 i;
    int opaque = ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA ||
                 (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA && ctx->primitiveA == 255U);
    for (i = 0; i < count; i++) {
        const n64psp_mesh_vertex* vertex = &source[i];
        vertices[i] = (PspGfxGuLitVertex) {
            (float) vertex->uv[0], (float) vertex->uv[1],
            ((u32) (opaque ? 255 : vertex->color[3]) << 24) | 0xFFFFFFU,
            (s8) vertex->color[0], (s8) vertex->color[1], (s8) vertex->color[2], 0,
            (float) vertex->position[0], (float) vertex->position[1], (float) vertex->position[2],
        };
    }
}

static __attribute__((noinline)) void psp_gfx_dl_retained_material(PspGfxDlContext* ctx,
    const n64psp_mesh_material* material) {
    u32 flags = material->flags;
    if (!flags) return;
    if (flags & N64PSP_MESH_TEXTURE_LUT) {
        ctx->otherModeH = (ctx->otherModeH & ~(3u << G_MDSFT_TEXTLUT)) |
                          ((u32) material->texture_lut << G_MDSFT_TEXTLUT);
    }
    if (flags & N64PSP_MESH_LOAD_PALETTE) {
        const void* pal = psp_gfx_dl_resolve_ptr(ctx, material->palette_image);
        if (pal != NULL) {
            ctx->texturePalette = (const u16*) pal;
            ctx->textureUploadAttempted = 0;
            psp_gfx_dl_mark_effective_material_dirty(ctx);
        }
    }
    if (flags & N64PSP_MESH_TEXTURE_SCALE) {
        ctx->textureScaleS = material->scale_s;
        ctx->textureScaleT = material->scale_t;
        ctx->textureUvCoefficientsDirty = 1;
        psp_gfx_dl_mark_effective_material_dirty(ctx);
    }
    if (flags & N64PSP_MESH_TEXGEN) {
        ctx->geometryMode = (ctx->geometryMode & ~(G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR)) |
                            ((material->texgen & N64PSP_MESH_TEXGEN_ON) ? G_TEXTURE_GEN : 0) |
                            ((material->texgen & N64PSP_MESH_TEXGEN_LINEAR) ? G_TEXTURE_GEN_LINEAR : 0);
        psp_gfx_dl_mark_effective_material_dirty(ctx);
    }
    if (!(flags & (N64PSP_MESH_IMAGE | N64PSP_MESH_TILE | N64PSP_MESH_SIZE))) return;
    if ((flags & (N64PSP_MESH_IMAGE | N64PSP_MESH_TILE)) &&
        (ctx->textureFormat != material->format || ctx->textureSize != material->size ||
         ((flags & N64PSP_MESH_IMAGE) &&
          psp_gfx_dl_is_training_backdrop_texture(ctx->textureImage) !=
          psp_gfx_dl_is_training_backdrop_texture(psp_gfx_dl_resolve_ptr(ctx, material->image))))) {
        psp_gfx_dl_mark_material_classification_dirty(ctx);
    }
    if (flags & N64PSP_MESH_IMAGE) {
        ctx->textureImage = psp_gfx_dl_resolve_ptr(ctx, material->image);
        ctx->texture = PspGfxTextureHandle_Null();
        ctx->textureUploadWidth = ctx->textureUploadHeight = 0;
        ctx->textureUploadX = ctx->textureUploadY = 0;
        ctx->textureUvCoefficientsDirty = 1;
    }
    if (flags & N64PSP_MESH_TILE) {
        if ((flags & N64PSP_MESH_MIRROR_CHANGED) ||
            (((ctx->textureCms & G_TX_MIRROR) && ctx->textureMaskS) !=
             ((material->cms & G_TX_MIRROR) && material->mask_s)) ||
            (((ctx->textureCmt & G_TX_MIRROR) && ctx->textureMaskT) !=
             ((material->cmt & G_TX_MIRROR) && material->mask_t))) {
            ctx->texture = PspGfxTextureHandle_Null();
        }
        ctx->texturePaletteIndex = material->palette;
        ctx->textureCms = material->cms;
        ctx->textureCmt = material->cmt;
        ctx->textureMaskS = material->mask_s;
        ctx->textureMaskT = material->mask_t;
#if PSP_RENDERER_DIAGNOSTICS
        ctx->textureShiftS = material->shift_s;
        ctx->textureShiftT = material->shift_t;
#endif
    }
    if (flags & (N64PSP_MESH_IMAGE | N64PSP_MESH_TILE)) {
        ctx->textureFormat = material->format;
        ctx->textureSize = material->size;
    }
    if (flags & N64PSP_MESH_SIZE) {
        ctx->textureWidth = material->width;
        ctx->textureHeight = material->height;
        ctx->textureTileUls = material->uls;
        ctx->textureTileUlt = material->ult;
        ctx->textureUvCoefficientsDirty = 1;
    }
    ctx->textureUploadAttempted = 0;
    psp_gfx_dl_mark_effective_material_dirty(ctx);
}

enum { RETAINED_CULL, RETAINED_ADMIT, RETAINED_FALLBACK };

static __attribute__((noinline)) int psp_gfx_dl_retained_classify_bounds_exact(
    const float* pos, const float* ext, const n64psp_mat4f* mv, const n64psp_mat4f* proj, float sideExtent) {
    n64psp_mat4f clip;
    float c[4], wRad;
    unsigned comp;
    int sign, inside;

    n64psp_mat4f_mul(&clip, proj, mv);
    for (comp = 0; comp < 4; comp++) {
        c[comp] = clip.m[3][comp] + pos[0] * clip.m[0][comp] + pos[1] * clip.m[1][comp] + pos[2] * clip.m[2][comp];
    }
    if (!PspGfxColor_IsFinite(c[3])) return RETAINED_FALLBACK;
    wRad = __builtin_fabsf(clip.m[0][3]) * ext[0] +
           __builtin_fabsf(clip.m[1][3]) * ext[1] +
           __builtin_fabsf(clip.m[2][3]) * ext[2];
    inside = (c[3] - wRad) > 0.001f;

    for (comp = 0; comp < 3; comp++) {
        float span = (comp == 2 ? 1.0f : sideExtent) - 0.0005f;
        for (sign = -1; sign <= 1; sign += 2) {
            float coord = c[comp] * sign;
            if (c[3] + coord < 0.0f) {
                float r1 = __builtin_fabsf(clip.m[0][3] + clip.m[0][comp] * sign) * ext[0] +
                           __builtin_fabsf(clip.m[1][3] + clip.m[1][comp] * sign) * ext[1] +
                           __builtin_fabsf(clip.m[2][3] + clip.m[2][comp] * sign) * ext[2];
                if (c[3] + coord + r1 < -0.001f) return RETAINED_CULL;
            }
            // Hardware GE clip planes safely clip far crossings once inside positive W and guard band
            if (!inside || (comp == 2 && sign == -1)) continue;
            {
                float rs = __builtin_fabsf(clip.m[0][3] * span + clip.m[0][comp] * sign) * ext[0] +
                           __builtin_fabsf(clip.m[1][3] * span + clip.m[1][comp] * sign) * ext[1] +
                           __builtin_fabsf(clip.m[2][3] * span + clip.m[2][comp] * sign) * ext[2];
                inside = (c[3] * span + coord - rs) > 0.0f;
            }
        }
    }
    return inside ? RETAINED_ADMIT : RETAINED_FALLBACK;
}

static inline __attribute__((always_inline)) int psp_gfx_dl_retained_classify_bounds(const float* pos, const float* ext,
                                               const n64psp_mat4f* mv,
                                               const n64psp_mat4f* proj,
                                               float sideExtent) {
    if (mv->m[0][3] != 0.0f || mv->m[1][3] != 0.0f || mv->m[2][3] != 0.0f || mv->m[3][3] != 1.0f) {
        return RETAINED_FALLBACK;
    }
#ifdef __PSP__
    {
        float c[4] __attribute__((aligned(16)));
        float r[4] __attribute__((aligned(16)));
        float wMin, wMax;

        __asm__ volatile (
            "lv.q    C000.q, 0(%[proj])\n\t"
            "lv.q    C010.q, 16(%[proj])\n\t"
            "lv.q    C020.q, 32(%[proj])\n\t"
            "lv.q    C030.q, 48(%[proj])\n\t"
            "lv.q    C100.q, 0(%[mv])\n\t"
            "lv.q    C110.q, 16(%[mv])\n\t"
            "lv.q    C120.q, 32(%[mv])\n\t"
            "lv.q    C130.q, 48(%[mv])\n\t"
            "vmmul.q M200.q, M000.q, M100.q\n\t"
            "lv.s    S300, 0(%[pos])\n\t"
            "lv.s    S301, 4(%[pos])\n\t"
            "lv.s    S302, 8(%[pos])\n\t"
            "vone.s  S303\n\t"
            "lv.s    S310, 0(%[ext])\n\t"
            "lv.s    S311, 4(%[ext])\n\t"
            "lv.s    S312, 8(%[ext])\n\t"
            "vzero.s S313\n\t"
            "vtfm4.q C500.q, E200.q, C300.q\n\t"
            "vabs.q  C400.q, C200.q\n\t"
            "vabs.q  C410.q, C210.q\n\t"
            "vabs.q  C420.q, C220.q\n\t"
            "vzero.q C430.q\n\t"
            "vtfm4.q C510.q, E400.q, C310.q\n\t"
            "sv.q    C500.q, 0(%[c])\n\t"
            "sv.q    C510.q, 0(%[r])\n\t"
            :
            : [proj] "r"(proj), [mv] "r"(mv), [pos] "r"(pos), [ext] "r"(ext),
              [c] "r"(c), [r] "r"(r)
            : "memory"
        );
        if (!PspGfxColor_IsFinite(c[3])) return RETAINED_FALLBACK;
        wMin = c[3] - r[3];
        wMax = c[3] + r[3];
        if (wMax < -0.001f ||
            (__builtin_fabsf(c[0]) - r[0]) > (wMax + 0.001f) ||
            (__builtin_fabsf(c[1]) - r[1]) > (wMax + 0.001f) ||
            (c[2] + r[2]) < -(wMax + 0.001f) ||
            (c[2] - r[2]) > (wMax + 0.001f)) {
            return RETAINED_CULL;
        }
        if (wMin > 0.001f) {
            float sideLim = (sideExtent - 0.0005f) * wMin;
            float nearLim = (1.0f - 0.0005f) * wMin;
            if ((__builtin_fabsf(c[0]) + r[0]) < sideLim &&
                (__builtin_fabsf(c[1]) + r[1]) < sideLim &&
                (c[2] - r[2]) > -nearLim) {
                return RETAINED_ADMIT;
            }
        }
    }
#endif
    return psp_gfx_dl_retained_classify_bounds_exact(pos, ext, mv, proj, sideExtent);
}

#define PSP_RETAINED_ENV_CACHE_SIZE 8

typedef struct {
    const n64psp_mesh_span* span;
    PspGfxTextureHandle handle;
    PspGfxGuMeshUv uv;
    u32 otherModeL;
    u32 otherModeH;
    u32 envRgb;
    u32 primRgb;
    s32 scaleS;
    s32 scaleT;
    u8 textureEnv;
    u8 alphaTest;
    u8 blend;
    u8 pointFilter;
    u8 wrapS;
    u8 wrapT;
    u8 valid;
} PspGfxRetainedEnvCache;

static PspGfxRetainedEnvCache sRetainedEnvCache[PSP_RETAINED_ENV_CACHE_SIZE];
static u32 sRetainedEnvCacheNext;

#define PSP_RETAINED_ALT_SPAN_CACHE_SIZE 128U

typedef struct {
    const n64psp_mesh_span* span;
    PspGfxRetainedSpanCache entry;
} PspGfxRetainedAltSpan;

static PspGfxRetainedAltSpan sRetainedAltSpans[PSP_RETAINED_ALT_SPAN_CACHE_SIZE];

static inline u32 psp_gfx_dl_retained_alt_slot(const n64psp_mesh_span* span, u32 otherModeL, u32 otherModeH,
                                               u32 combineMode, u32 combineUsesTextureAlpha,
                                               s32 scaleS, s32 scaleT) {
    u32 h = (u32) ((uintptr_t) span >> 4) ^ otherModeL ^ (otherModeH >> 10) ^
            ((combineMode | (combineUsesTextureAlpha << 8)) * 2654435761U) ^ (u32) scaleS ^ ((u32) scaleT << 7);
    return (h ^ (h >> 7) ^ (h >> 14)) & (PSP_RETAINED_ALT_SPAN_CACHE_SIZE - 1U);
}

static inline const PspGfxRetainedSpanCache* psp_gfx_dl_retained_alt_find(
    const n64psp_mesh_span* span, u32 otherModeL, u32 otherModeH, u32 combineMode,
    u32 combineUsesTextureAlpha, s32 scaleS, s32 scaleT) {
    u32 base = psp_gfx_dl_retained_alt_slot(span, otherModeL, otherModeH, combineMode,
                                            combineUsesTextureAlpha, scaleS, scaleT);
    u32 way;

    for (way = 0; way < 2; way++) {
        const PspGfxRetainedAltSpan* alt = &sRetainedAltSpans[base ^ way];
        const PspGfxRetainedSpanCache* sc = &alt->entry;

        if (alt->span == span && sc->valid && sc->otherModeL == otherModeL && sc->otherModeH == otherModeH &&
            sc->combineMode == (u8) combineMode &&
            sc->combineUsesTextureAlpha == (u8) combineUsesTextureAlpha &&
            sc->scaleS == scaleS && sc->scaleT == scaleT) {
            return sc;
        }
    }
    return NULL;
}

static void psp_gfx_dl_retained_alt_store(const n64psp_mesh_span* span, const PspGfxRetainedSpanCache* sc) {
    u32 base = psp_gfx_dl_retained_alt_slot(span, sc->otherModeL, sc->otherModeH, sc->combineMode,
                                            sc->combineUsesTextureAlpha, sc->scaleS, sc->scaleT);
    u32 slot = base;

    if (sRetainedAltSpans[base].span != NULL &&
        !(sRetainedAltSpans[base].span == span &&
          sRetainedAltSpans[base].entry.otherModeL == sc->otherModeL &&
          sRetainedAltSpans[base].entry.otherModeH == sc->otherModeH &&
          sRetainedAltSpans[base].entry.combineMode == sc->combineMode &&
          sRetainedAltSpans[base].entry.combineUsesTextureAlpha == sc->combineUsesTextureAlpha &&
          sRetainedAltSpans[base].entry.scaleS == sc->scaleS &&
          sRetainedAltSpans[base].entry.scaleT == sc->scaleT)) {
        slot = base ^ 1U;
    }
    sRetainedAltSpans[slot].span = span;
    sRetainedAltSpans[slot].entry = *sc;
}

typedef struct {
    int valid;
    s32 fogMul;
    s32 fogOffset;
    u32 fogRgba;
    float p22, p23, p32, p33;
    int enabled;
    float color[4];
    float start;
    float end;
} PspGfxRetainedFogCache;

static PspGfxRetainedFogCache sRetainedFogCache;
static PspGfxRetainedFogCache sRetainedFogHistory[3];

static __attribute__((noinline)) void psp_gfx_dl_retained_update_fog_cache(PspGfxDlContext* ctx, u32 fogRgba) {
    PspGfxDlFogProjection fp;
    PspGfxRetainedFogCache next;
    u32 i;

    psp_gfx_dl_get_fog_projection(ctx->fogProjection, &fp);
    for (i = 0; i < ARRAY_COUNT(sRetainedFogHistory); i++) {
        PspGfxRetainedFogCache* h = &sRetainedFogHistory[i];

        if (h->valid && h->fogMul == ctx->fogMul && h->fogOffset == ctx->fogOffset &&
            h->fogRgba == fogRgba && h->p22 == fp.p22 && h->p23 == fp.p23 &&
            h->p32 == fp.p32 && h->p33 == fp.p33) {
            next = *h;
            *h = sRetainedFogCache;
            sRetainedFogCache = next;
            return;
        }
    }
    if (sRetainedFogCache.valid) {
        sRetainedFogHistory[2] = sRetainedFogHistory[1];
        sRetainedFogHistory[1] = sRetainedFogHistory[0];
        sRetainedFogHistory[0] = sRetainedFogCache;
    }
    sRetainedFogCache.p22 = fp.p22;
    sRetainedFogCache.p23 = fp.p23;
    sRetainedFogCache.p32 = fp.p32;
    sRetainedFogCache.p33 = fp.p33;
    sRetainedFogCache.fogMul = ctx->fogMul;
    sRetainedFogCache.fogOffset = ctx->fogOffset;
    sRetainedFogCache.fogRgba = fogRgba;
    psp_gfx_dl_resolve_fog_values(ctx, 1, &fp, sRetainedFogCache.color,
                                  &sRetainedFogCache.start, &sRetainedFogCache.end);
    sRetainedFogCache.enabled = sRetainedFogCache.start >= 0.0f &&
                                sRetainedFogCache.end > sRetainedFogCache.start;
    sRetainedFogCache.valid = 1;
}

static inline void retained_apply_fog(PspGfxDlContext* ctx, PspGfxDrawState* state) {
    u32 fogRgba;

    if ((ctx->otherModeL >> 30) != G_BL_CLR_FOG || ctx->fogMul == 0) {
        state->fog = 0;
        state->fogColor = NULL;
        state->fogStart = 0.0f;
        state->fogEnd = 0.0f;
        return;
    }
    fogRgba = ((u32) ctx->fogR) | ((u32) ctx->fogG << 8) |
              ((u32) ctx->fogB << 16) | ((u32) ctx->fogA << 24);
    if (!sRetainedFogCache.valid ||
        sRetainedFogCache.fogMul != ctx->fogMul || sRetainedFogCache.fogOffset != ctx->fogOffset ||
        sRetainedFogCache.fogRgba != fogRgba ||
        sRetainedFogCache.p22 != ctx->fogProjection[2][2] ||
        sRetainedFogCache.p23 != ctx->fogProjection[2][3] ||
        sRetainedFogCache.p32 != ctx->fogProjection[3][2] ||
        sRetainedFogCache.p33 != ctx->fogProjection[3][3]) {
        psp_gfx_dl_retained_update_fog_cache(ctx, fogRgba);
    }
    state->fog = sRetainedFogCache.enabled;
    state->fogColor = sRetainedFogCache.color;
    state->fogStart = sRetainedFogCache.start;
    state->fogEnd = sRetainedFogCache.end;
}

static __attribute__((noinline)) const PspGfxGuMeshUv* psp_gfx_dl_retained_span_slow(
    PspGfxDlContext* ctx, const PspGfxRetainedProgram* program, u32 i,
    PspGfxRetainedSpanCache* sc, PspGfxDrawState* state, PspGfxGuMeshUv* uvTransform,
    int* skippedMaterial, u32 texturePrefix, u32 liveOtherModeH, const void* livePalette,
    int envBlend, u32 envRgb, u32 primRgb) {
    const n64psp_mesh_span* span = &program->spans[i];

    if (*skippedMaterial && !texturePrefix) {
        u32 k;
        for (k = (u32) *skippedMaterial - 1; k < i; k++) {
            psp_gfx_dl_retained_material(ctx, &program->spans[k].material);
        }
        *skippedMaterial = 0;
    }
    if (!texturePrefix) psp_gfx_dl_retained_material(ctx, &span->material);
    psp_gfx_dl_resolve_effective_material_state(ctx);
    psp_gfx_dl_update_texture_uv_coefficients(ctx);

    state->texture = ctx->effectiveMaterial.texture;
    state->textureEnv = ctx->effectiveMaterial.classification.textureEnv;
    state->textureEnvColor = ctx->effectiveMaterial.textureEnvColor;
    state->wrapS = ctx->effectiveMaterial.wrapS;
    state->wrapT = ctx->effectiveMaterial.wrapT;
    state->alphaTest = ctx->effectiveMaterial.classification.alphaTest;
    state->blend = ctx->effectiveMaterial.classification.blend;
    state->premultiplied = ctx->effectiveMaterial.classification.premultiplied;
    state->pointFilter = ctx->effectiveMaterial.classification.pointFilter;
    if (!PspGfxTextureHandle_IsValid(state->texture)) {
        return NULL;
    }

    *uvTransform = (PspGfxGuMeshUv) {
        ctx->textureUvMulS, ctx->textureUvMulT, ctx->textureUvAddS, ctx->textureUvAddT,
    };
    if (!texturePrefix && ctx->textureEnabled && sc && sc->complete &&
        state->wrapS != PSP_GFX_WRAP_MIRROR && state->wrapT != PSP_GFX_WRAP_MIRROR) {
        if (envBlend) {
            PspGfxRetainedEnvCache* ec = &sRetainedEnvCache[sRetainedEnvCacheNext];
            sRetainedEnvCacheNext = (sRetainedEnvCacheNext + 1U) & (PSP_RETAINED_ENV_CACHE_SIZE - 1U);
            ec->span = span;
            ec->handle = state->texture;
            ec->uv = *uvTransform;
            ec->otherModeL = ctx->otherModeL;
            ec->otherModeH = liveOtherModeH;
            ec->envRgb = envRgb;
            ec->primRgb = primRgb;
            ec->scaleS = ctx->textureScaleS;
            ec->scaleT = ctx->textureScaleT;
            ec->textureEnv = (u8) state->textureEnv;
            ec->alphaTest = (u8) state->alphaTest;
            ec->blend = (u8) state->blend;
            ec->pointFilter = (u8) state->pointFilter;
            ec->wrapS = (u8) state->wrapS;
            ec->wrapT = (u8) state->wrapT;
            ec->valid = 1;
        } else {
            if (sc->valid &&
                (sc->otherModeL != ctx->otherModeL || sc->otherModeH != liveOtherModeH ||
                 sc->combineMode != (u8) ctx->combineMode ||
                 sc->combineUsesTextureAlpha != (u8) ctx->combineUsesTextureAlpha ||
                 sc->scaleS != ctx->textureScaleS || sc->scaleT != ctx->textureScaleT)) {
                // keep the displaced state so meshes drawn under two setups do not thrash
                psp_gfx_dl_retained_alt_store(span, sc);
            }
            sc->handle = state->texture;
            sc->palette = livePalette;
            sc->uv = *uvTransform;
            sc->otherModeL = ctx->otherModeL;
            sc->otherModeH = liveOtherModeH;
            sc->scaleS = ctx->textureScaleS;
            sc->scaleT = ctx->textureScaleT;
            sc->combineMode = (u8) ctx->combineMode;
            sc->combineUsesTextureAlpha = (u8) ctx->combineUsesTextureAlpha;
            sc->textureEnv = (u8) state->textureEnv;
            sc->alphaTest = (u8) state->alphaTest;
            sc->blend = (u8) state->blend;
            sc->premultiplied = (u8) state->premultiplied;
            sc->pointFilter = (u8) state->pointFilter;
            sc->wrapS = (u8) state->wrapS;
            sc->wrapT = (u8) state->wrapT;
            sc->valid = 1;
        }
    }
    return uvTransform;
}

// pending triangles always draw first so opaque meshes without depth keep their order
static inline int psp_gfx_dl_retained_depth_allowed(PspGfxDlContext* ctx) {
    return (ctx->geometryMode & G_ZBUFFER) || (ctx->otherModeL & Z_UPD) ||
           !(ctx->otherModeL & Z_CMP);
}

static int psp_gfx_dl_retained_skip_deferred(u32 depth) {
    const n64psp_mesh_command* next;
    u32 op;

    if (depth == 0 || depth > 32) return 0;
    next = sRetainedContinuations[depth - 1];
    if (!next) return depth == 1;
    op = next->w0 >> 24;
    // Skip deferred slot capture unless caller follows directly with triangles
    return op != G_TRI1 && op != G_TRI2 && op != 0xB5u &&
           (depth == 1 || op == G_ENDDL || op == G_POPMTX || op == G_MTX ||
            op == PSP_GFX_OP_PORT_MTXF || op == G_VTX || op == G_DL);
}

static __attribute__((noinline)) void psp_gfx_dl_retained_cull_exit(
    PspGfxDlContext* ctx, u32 slot, const PspGfxRetainedProgram* program, u32 depth, u32 texturePrefix) {
    if (texturePrefix && (program->count != 2 || program->spans[1].material.flags ||
                          (program->spans[0].material.flags & (N64PSP_MESH_LOAD_PALETTE | N64PSP_MESH_TEXTURE_LUT)) ||
                          texturePrefix >= sRetainedCache->mesh.command_count)) {
        texturePrefix = 0;
    }
    if (!texturePrefix && program->hasExitMaterial) {
        psp_gfx_dl_retained_material(ctx, &program->exitMaterial);
    }
    if (!psp_gfx_dl_retained_skip_deferred(depth)) {
        psp_gfx_dl_deferred_record(ctx, slot);
    }
    ctx->stats.commandCount += sRetainedCache->mesh.command_count - texturePrefix;
    sRetainedStats.fallbacks--;
    sRetainedStats.hits++;
    if (depth > ctx->stats.maxDepthReached) ctx->stats.maxDepthReached = depth;
}

static __attribute__((noinline)) const PspGfxGuMeshUv* psp_gfx_dl_retained_env_lookup(
    const PspGfxDlContext* ctx, const n64psp_mesh_span* span, PspGfxDrawState* state,
    PspGfxGuMeshUv* uvTransform, u32 liveOtherModeH, u32 envRgb, u32 primRgb) {
    u32 e;
    for (e = 0; e < PSP_RETAINED_ENV_CACHE_SIZE; e++) {
        const PspGfxRetainedEnvCache* ec = &sRetainedEnvCache[e];
        if (ec->valid && ec->span == span &&
            ec->envRgb == envRgb && ec->primRgb == primRgb &&
            ec->otherModeL == ctx->otherModeL && ec->otherModeH == liveOtherModeH &&
            ec->scaleS == ctx->textureScaleS && ec->scaleT == ctx->textureScaleT &&
            PspGfxGuTexture_IsHandleValid(ec->handle)) {
            state->texture = ec->handle;
            state->textureEnv = (PspGfxTextureEnv) ec->textureEnv;
            state->textureEnvColor = (state->textureEnv == PSP_GFX_TEX_BLEND) ? primRgb : 0;
            state->wrapS = (PspGfxTextureWrap) ec->wrapS;
            state->wrapT = (PspGfxTextureWrap) ec->wrapT;
            state->alphaTest = ec->alphaTest;
            state->blend = ec->blend;
            state->premultiplied = 0;
            state->pointFilter = ec->pointFilter;
            *uvTransform = ec->uv;
            return uvTransform;
        }
    }
    return NULL;
}

static __attribute__((noinline)) void psp_gfx_dl_retained_stream_span_slow(
    PspGfxDlContext* ctx, void* output, const PspGfxRetainedCpuVertex* cpuSrc,
    const PspGfxGuMeshLighting* lighting, u32 vertexFirst, u32 vertexCount, int spanPremul) {
    if (!spanPremul && lighting) {
        psp_gfx_dl_retained_lit_vertices(ctx, output, sRetainedCache->mesh.vertices + vertexFirst,
                                         vertexCount);
    } else if (!cpuSrc || !psp_gfx_dl_retained_cpu_lit_fast(ctx, (PspGfxVertex*) output,
                                                            cpuSrc + vertexFirst, vertexCount, spanPremul)) {
        u32 j;
        for (j = 0; j < vertexCount; j += 64) {
            u32 count = vertexCount - j;
            if (count > 64) count = 64;
            psp_gfx_dl_retained_vertices(ctx, (PspGfxVertex*) output + j,
                sRetainedCache->mesh.vertices + vertexFirst + j, count, spanPremul);
        }
    }
}

#include "src/psp/gfx/gfx_psp_retained_replay.inc.c"
#include "src/psp/gfx/gfx_psp_retained_partial.inc.c"

static __attribute__((noinline)) void psp_gfx_dl_retained_draw(
    PspGfxDlContext* ctx, u32 slot, u8* stream,
    const PspGfxRetainedProgram* program, const PspGfxGuMeshLighting* lighting,
    const void* staticVertices, int compact, int posUvStatic, int possiblePremul, u32 texturePrefix,
    const n64psp_mat4f* modelview, PspGfxViewportPolicy viewport, u32 depth) {
    u32 i;
    PspGfxDrawState state;
    int texEnabled = ctx->textureEnabled;
    u32 matHMask = (3U << G_MDSFT_CYCLETYPE) | (3U << G_MDSFT_TEXTFILT);
    u32 liveOtherModeH = ctx->otherModeH & matHMask;
    const void* livePalette = ctx->texturePalette;
    int envBlend = ctx->combineMode == PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND;
    u32 envRgb = envBlend ? (((u32) ctx->environmentR) | ((u32) ctx->environmentG << 8) | ((u32) ctx->environmentB << 16)) : 0;
    u32 primRgb = envBlend ? (((u32) ctx->primitiveR) | ((u32) ctx->primitiveG << 8) | ((u32) ctx->primitiveB << 16)) : 0;
    // Store the first unapplied span plus one so later misses only restore new state
    int skippedMaterial = 0;
    const PspGfxRetainedCpuVertex* cpuSrc = NULL;
    int preLitAll = 0;
    int baseFlags;
    int hasMeshColor = posUvStatic;
    u32 meshColor = (posUvStatic && !envBlend) ? psp_gfx_dl_primitive_color(ctx) : 0;
    int replayStream = sRetainedReplayPending;
    u8 callerTexgen = (ctx->geometryMode & G_TEXTURE_GEN)
                          ? (N64PSP_MESH_TEXGEN_ON |
                             ((ctx->geometryMode & G_TEXTURE_GEN_LINEAR) ? N64PSP_MESH_TEXGEN_LINEAR : 0))
                          : 0;
    int texgenActive;
    u32 drawsBefore;
    sRetainedReplayPending = 0;

    if (psp_gfx_dl_texture_barrier_has_pending(ctx)) {
        psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_OTHER);
    }

    state.pretransformed = 0;
    state.compactModel = (u8) compact;
    state.depthTest = (ctx->geometryMode & G_ZBUFFER) != 0;
    state.depthWrite = (ctx->otherModeL & Z_UPD) != 0;
    retained_apply_fog(ctx, &state);
    state.projectionMatrix = &ctx->projection[0][0];
    state.projectionSerial = ctx->projectionSerial;
    state.viewport = viewport;
    if (psp_gfx_dl_has_subviewport(ctx) || ctx->hudCanvasScaleX != 1.0f) {
        psp_gfx_dl_apply_rsp_viewport(ctx, &state);
    }

    if (!PspGfxBackendGu_BeginMeshDraw(&state, &modelview->m[0][0],
                                       (ctx->geometryMode & G_CULL_FRONT) != 0,
                                       (ctx->geometryMode & G_CULL_BACK) != 0, lighting)) {
        sPartialActive = NULL;
        return;
    }
    drawsBefore = gPspGfxGuDraws;
    texgenActive = 0;
    if (sPartialActive) {
        // the crossing triangles change with the camera so a replay has to draw them again
        sRun.mixed = 1;
    } else if (sRun.mode == RUNS_RECORD) {
        runs_patch(gPspGfxGuModelWords, sRun.matrix,
                   (const void*) modelview == (const void*) ctx->modelview ? 0.0f : PSP_GFX_DL_DEPTH_BIAS_VIEW,
                   compact ? RUNS_MODEL_16 : RUNS_MODEL);
    }

    if (stream && !lighting) {
        cpuSrc = program->cpuVertices ? program->cpuVertices : PspGfxRetainedSource_GetCpuVertices(slot);
        // Light the entire opaque mesh in one VFPU pass before the span loop
        if (cpuSrc && !possiblePremul) {
            preLitAll = psp_gfx_dl_retained_cpu_lit_fast(ctx, (PspGfxVertex*) stream,
                                                         cpuSrc, sRetainedCache->mesh.stream_count, 0);
            if (preLitAll && replayStream) {
                retained_replay_record(ctx, slot);
            }
        }
    }

    baseFlags = (compact ? (GU_TEXTURE_16BIT | GU_VERTEX_16BIT) : (GU_TEXTURE_32BITF | GU_VERTEX_32BITF)) |
                GU_INDEX_16BIT | GU_TRANSFORM_3D;
    if (!posUvStatic) baseFlags |= GU_COLOR_8888;
    if (lighting) baseFlags |= GU_NORMAL_8BIT;

    for (i = 0; i < program->count; i++) {
        const n64psp_mesh_span* span = &program->spans[i];
        PspGfxRetainedSpanCache* sc = program->spanCache ? &program->spanCache[i] : NULL;
        PspGfxGuMeshUv uvTransform;
        const PspGfxGuMeshUv* uv = NULL;
        const void* vertices;
        int spanFlags = baseFlags;
        u32 vertexFirst, vertexCount, indexFirst, indexCount;
        int hit = 0;

        if (!span->count) {
            if (!texturePrefix && !skippedMaterial && span->material.flags) {
                psp_gfx_dl_retained_material(ctx, &span->material);
            }
            continue;
        }
        vertexFirst = span->vertex_first;
        vertexCount = span->vertex_count;
        indexFirst = span->first;
        indexCount = span->count;

        if (!texturePrefix && texEnabled && sc && sc->complete) {
            if (envBlend) {
                uv = psp_gfx_dl_retained_env_lookup(ctx, span, &state, &uvTransform,
                                                    liveOtherModeH, envRgb, primRgb);
                if (uv) {
                    if (!skippedMaterial) skippedMaterial = (int) i + 1;
                    hit = 1;
                }
            } else {
                const PspGfxRetainedSpanCache* matched = NULL;
                s32 wantScaleS = sc->ownScale ? sc->ownScaleS : ctx->textureScaleS;
                s32 wantScaleT = sc->ownScale ? sc->ownScaleT : ctx->textureScaleT;

                if (sc->valid && sc->otherModeL == ctx->otherModeL && sc->otherModeH == liveOtherModeH &&
                    sc->combineMode == (u8) ctx->combineMode &&
                    sc->combineUsesTextureAlpha == (u8) ctx->combineUsesTextureAlpha &&
                    sc->scaleS == wantScaleS && sc->scaleT == wantScaleT) {
                    matched = sc;
                } else if (!sc->needsExternalPalette) {
                    matched = psp_gfx_dl_retained_alt_find(span, ctx->otherModeL, liveOtherModeH,
                                                           (u32) ctx->combineMode,
                                                           (u32) ctx->combineUsesTextureAlpha,
                                                           wantScaleS, wantScaleT);
                }
                if (matched &&
                    (!matched->needsExternalPalette ||
                     (livePalette != NULL && matched->palette == livePalette &&
                      (!(span->material.flags & N64PSP_MESH_LOAD_PALETTE) ||
                       psp_gfx_dl_resolve_ptr(ctx, span->material.palette_image) == NULL))) &&
                    PspGfxGuTexture_IsHandleValid(matched->handle)) {
                    state.texture = matched->handle;
                    state.textureEnv = (PspGfxTextureEnv) matched->textureEnv;
                    state.textureEnvColor = (state.textureEnv == PSP_GFX_TEX_BLEND)
                                                ? psp_gfx_dl_primitive_rgb_texture_env_color(ctx)
                                                : 0;
                    state.wrapS = (PspGfxTextureWrap) matched->wrapS;
                    state.wrapT = (PspGfxTextureWrap) matched->wrapT;
                    state.alphaTest = matched->alphaTest;
                    state.blend = matched->blend;
                    state.premultiplied = matched->premultiplied;
                    state.pointFilter = matched->pointFilter;
                    uvTransform = matched->uv;
                    uv = &uvTransform;
                    if (!skippedMaterial) skippedMaterial = (int) i + 1;
                    hit = 1;
                }
            }
        }
        if (!hit) {
            uv = psp_gfx_dl_retained_span_slow(ctx, program, i, sc, &state, &uvTransform,
                                               &skippedMaterial, texturePrefix, liveOtherModeH,
                                               livePalette, envBlend, envRgb, primRgb);
        }
        if (envBlend) {
            meshColor = (state.textureEnv == PSP_GFX_TEX_MODULATE ? 0x00FFFFFFU : envRgb) |
                        ((u32) ctx->primitiveA << 24);
        } else if (posUvStatic && possiblePremul) {
            meshColor = psp_gfx_dl_pack_rgba_u8(ctx->primitiveR, ctx->primitiveG, ctx->primitiveB,
                                                ctx->primitiveA, state.premultiplied);
        }

        if (!stream) {
            if (compact) {
                if (posUvStatic) {
                    vertices = (const PspGfxGuCompactPosUvVertex*) staticVertices + vertexFirst;
                } else if (lighting) {
                    vertices = (const PspGfxGuCompactLitVertex*) staticVertices + vertexFirst;
                } else {
                    vertices = (const PspGfxGuCompactColorVertex*) staticVertices + vertexFirst;
                }
            } else {
                vertices = (const PspGfxVertex*) staticVertices + vertexFirst;
            }
        } else if (preLitAll) {
            vertices = (const PspGfxVertex*) stream + vertexFirst;
        } else {
            int spanPremul = state.premultiplied;
            u32 stride = lighting ? sizeof(PspGfxGuLitVertex) : sizeof(PspGfxVertex);
            void* output = stream + vertexFirst * stride;
            vertices = output;
            if (spanPremul || !lighting) {
                spanFlags &= ~GU_NORMAL_8BIT;
            }
            psp_gfx_dl_retained_stream_span_slow(ctx, output, cpuSrc, lighting,
                                                 vertexFirst, vertexCount, spanPremul);
        }

        {
            u8 spanTexgen = callerTexgen ? callerTexgen : (sc ? sc->texgen : 0);

            if ((spanTexgen & N64PSP_MESH_TEXGEN_ON) && uv) {
                Matrix texture __attribute__((aligned(16)));
                PspReplayTexgen texgen = { *uv, (spanTexgen & N64PSP_MESH_TEXGEN_LINEAR) != 0 };
                u32* words;

                runs_texgen_matrix(&texture, &texgen, (const Matrix*) modelview);
                words = PspGfxBackendGu_BeginTexgen(&state, &texture.m[0][0]);
                if (!words) continue;
                texgenActive = 1;
                if (sRun.mode == RUNS_RECORD) {
                    if (sRun.texgens < RUNS_TEXGENS) {
                        sReplayTexgens[sRun.texgens] = texgen;
                        runs_patch(words, sRun.matrix, 0.0f, RUNS_TEXGEN | sRun.texgens++);
                    } else {
                        sRun.mixed = 1;
                    }
                }
            }
        }
        {
            PspGfxGuMeshUv compactUv;
            const PspGfxGuMeshUv* drawUv = uv;

            if (compact && uv && !texgenActive) {
                compactUv.scaleS = uv->scaleS * 32768.0f;
                compactUv.scaleT = uv->scaleT * 32768.0f;
                compactUv.offsetS = uv->offsetS + (float) program->uvOrigin[0] * uv->scaleS;
                compactUv.offsetT = uv->offsetT + (float) program->uvOrigin[1] * uv->scaleT;
                drawUv = &compactUv;
            }
            if (sPartialActive) {
                partial_draw_span(span, vertices, spanFlags, &state, drawUv, hasMeshColor, meshColor);
            } else {
                PspGfxBackendGu_DrawMeshSpan(vertices, sRetainedCache->mesh.indices + indexFirst, indexCount,
                                             spanFlags, &state, drawUv, hasMeshColor, meshColor);
            }
        }
        if (texgenActive) {
            PspGfxBackendGu_EndTexgen();
            texgenActive = 0;
        }
    }
    sPartialActive = NULL;

    sRun.meshDraws += gPspGfxGuDraws - drawsBefore;
#if PROFILE_CENSUS
    if (ctx->clippedQuadrant) ctx->censusQuadrantMeshDraws += gPspGfxGuDraws - drawsBefore;
#endif
    if (skippedMaterial && !texturePrefix && program->hasExitMaterial) {
        psp_gfx_dl_retained_material(ctx, &program->exitMaterial);
    }

    if (!psp_gfx_dl_retained_skip_deferred(depth)) {
        psp_gfx_dl_deferred_record(ctx, slot);
    }
    psp_gfx_dl_mark_effective_material_dirty(ctx);
    ctx->effectiveDepth.dirty = 1;
    ctx->effectiveFog.dirty = 1;
}

static __attribute__((noinline)) int psp_gfx_dl_retained_dispatch(PspGfxDlContext* ctx, const Gfx* child, u32 depth,
                                                                 u32 texturePrefix) {
    void* stream = NULL;
    const PspGfxRetainedProgram* program;
    const PspGfxGuMeshLighting* lighting = NULL;
    const void* staticVertices = NULL;
    const n64psp_mat4f* drawModelview;
    n64psp_mat4f biasedModelview __attribute__((aligned(16)));
    u32 commandsCount, slot;
    PspGfxViewportPolicy viewport;
    int discard = 1, boundsResult, sideClipOk, possiblePremul, opaqueAlpha, posUvStatic = 0;
    int unlitPrim, unlitDecal, unlitEnvBlend, shadePrim, primWhiteOpaque, depthBias, tinted = 0, compact = 0;
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
    int allowExperiment = 0;
    const char* experiment;
    int extraDecal, extraDepth;
#else
    enum { extraDecal = 0, extraDepth = 0 };
#endif

    slot = PspGfxRetainedSource_Find(child, &commandsCount);

    if (slot == PSP_RETAINED_CACHE_SLOTS) {
        sRetainedStats.unregistered++;
        return 0;
    }

#ifdef PSP_NATIVE_WORLD_EXPERIMENT
    allowExperiment = ctx->worldRegion && gWorldStats.corneriaTrial == WORLD_CORNERIA_RETAINED;
    if (sRetainedExperimentOnly[slot] && !allowExperiment) return 0;
    experiment = allowExperiment ? sRetainedExperimentNames[slot] : NULL;
    extraDepth = experiment && !(ctx->geometryMode & G_ZBUFFER) &&
        !(ctx->otherModeL & (Z_CMP | Z_UPD)) && !psp_gfx_dl_blend_enabled(ctx);
    extraDecal = experiment && ctx->combineMode == PSP_GFX_DL_COMBINE_DECAL_RGBA &&
        !(ctx->geometryMode & G_LIGHTING) && ctx->textureEnabled;
#endif

    sRetainedStats.fallbacks++;
    if (depth >= PSP_GFX_DL_MAX_DEPTH || ctx->stats.commandCount > PSP_GFX_DL_MAX_COMMANDS - commandsCount ||
        !ctx->hasProjection ||
        !(psp_gfx_dl_retained_depth_allowed(ctx) || extraDepth) ||
        ((ctx->geometryMode & G_CULL_BOTH) == G_CULL_BOTH)) {
        sRetainedStats.rejects[MESH_REJECT_STATE]++;
        return RETAINED_REJECT("material-state");
    }

    unlitPrim = !(ctx->geometryMode & G_LIGHTING) &&
                (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA ||
                 ctx->combineMode == PSP_GFX_DL_COMBINE_PRIMITIVE);
    unlitDecal = psp_gfx_dl_retained_decal(ctx);
    unlitEnvBlend = !(ctx->geometryMode & G_LIGHTING) && ctx->textureEnabled &&
                    ctx->combineMode == PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND;
    shadePrim = ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA;

    if (ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA &&
        ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_SHADE_ALPHA &&
        ctx->combineMode != PSP_GFX_DL_COMBINE_SHADE &&
        !shadePrim && !unlitPrim && !unlitDecal && !unlitEnvBlend && !extraDecal) {
        sRetainedStats.rejects[MESH_REJECT_STATE]++;
        return RETAINED_REJECT("material-combine");
    }
#if PSP_ORIGINAL_FOG
    if ((ctx->geometryMode & G_FOG) || ((ctx->otherModeL >> 30) == G_BL_CLR_FOG)) {
        sRetainedStats.rejects[MESH_REJECT_FOG]++;
        return RETAINED_REJECT("original-fog");
    }
#endif
#if PSP_RENDERER_DIAGNOSTICS
    if (ctx->traceActive) {
        sRetainedStats.rejects[MESH_REJECT_TRACE]++;
        return RETAINED_REJECT("trace");
    }
#endif
    possiblePremul = !unlitEnvBlend && psp_gfx_dl_blend_enabled(ctx) &&
                     (ctx->otherModeL & CVG_DST_SAVE) == CVG_DST_SAVE;

    sRetainedCache = PspGfxRetainedSource_Get(slot);

    program = sRetainedPrograms[slot];
    if (!sRetainedCache || !program) {
        sRetainedStats.rejects[MESH_REJECT_CACHE]++;
        return RETAINED_REJECT("mesh-cache");
    }

    depthBias = psp_gfx_dl_depth_bias_enabled(ctx);
    if (!ctx->hasModelview) {
        psp_gfx_dl_prepare_batch_matrices(ctx);
        drawModelview = &ctx->alignedMatrices.modelview;
    } else {
        drawModelview = (const n64psp_mat4f*) ctx->modelview;
    }
    if (depthBias) {
        biasedModelview = *drawModelview;
        biasedModelview.m[3][2] += PSP_GFX_DL_DEPTH_BIAS_VIEW;
        drawModelview = &biasedModelview;
    }

    viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, &ctx->projection[0][0]);
    sideClipOk = (!psp_gfx_dl_has_subviewport(ctx) || ctx->clippedQuadrant) && ctx->hudCanvasScaleX == 1.0f &&
        PspGfxBackendGu_MeshSideClipSupported(viewport);
    boundsResult = psp_gfx_dl_retained_classify_bounds(program->boundsCenter, program->boundsExtent, drawModelview,
                                                       (const n64psp_mat4f*) ctx->projection,
                                                       sideClipOk ? 8.0f : 1.0f);
    if (boundsResult == RETAINED_CULL) {
        psp_gfx_dl_retained_cull_exit(ctx, slot, program, depth, texturePrefix);
        return 1;
    }
    if (boundsResult != RETAINED_ADMIT && !sideClipOk) {
        sRetainedStats.rejects[MESH_REJECT_BOUNDS]++;
        return RETAINED_REJECT("clip-viewport");
    }

    if (!(program->support ? (!ctx->textureEnabled ||
        (program->support == 1 && (!program->palette || ctx->texturePalette))) :
        psp_gfx_dl_retained_materials(ctx))) {
        sRetainedStats.rejects[MESH_REJECT_MATERIALS]++;
        return RETAINED_REJECT("texture");
    }

    primWhiteOpaque = (ctx->primitiveR & ctx->primitiveG & ctx->primitiveB & ctx->primitiveA) == 255U;

    if (unlitPrim || (unlitEnvBlend && !possiblePremul)) {
        staticVertices = program->posUvVertices ? program->posUvVertices : PspGfxRetainedSource_GetPosUvVertices(slot);
        if (staticVertices && PspGfxBackendGu_BeginStaticMesh(sRetainedCache->mesh.span_count)) {
            posUvStatic = 1;
        } else {
            staticVertices = NULL;
        }
    } else if (unlitDecal && !possiblePremul) {
        staticVertices = program->decalVertices ? program->decalVertices : PspGfxRetainedSource_GetDecalVertices(slot);
        if (staticVertices && !PspGfxBackendGu_BeginStaticMesh(sRetainedCache->mesh.span_count)) {
            staticVertices = NULL;
        }
    } else {
        if (ctx->lightingStateDirty) {
            psp_gfx_dl_prepare_effective_lights(ctx);
        }
        tinted = shadePrim && !primWhiteOpaque;
        if (PspSettings_GetGeLighting() != PSP_GE_LIGHTING_OFF &&
            (!tinted || (!possiblePremul && !(program->hasVertexAlpha && sRetainedPersistentActors[slot])))) {
            lighting = psp_gfx_dl_retained_lighting(ctx, program->hasZeroNormal);
            if (lighting && tinted) lighting = psp_gfx_dl_retained_tint(ctx, lighting);
        }
        opaqueAlpha = program->hasVertexAlpha &&
                      (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA ||
                       (shadePrim && (primWhiteOpaque || (tinted && lighting))));
        if (!possiblePremul && lighting) {
            staticVertices = (opaqueAlpha && program->hasVertexAlpha && !sRetainedPersistentActors[slot])
                                 ? (program->opaqueGeVertices ? program->opaqueGeVertices
                                                              : PspGfxRetainedSource_GetGeVertices(slot, 1))
                                 : (program->geVertices ? program->geVertices
                                                        : PspGfxRetainedSource_GetGeVertices(slot, 0));
        }
        if (!staticVertices && !possiblePremul && !opaqueAlpha && !extraDecal && !(ctx->geometryMode & G_LIGHTING)) {
            staticVertices = program->colorVertices ? program->colorVertices
                                                    : PspGfxRetainedSource_GetColorVertices(slot);
        }
        if (staticVertices && !PspGfxBackendGu_BeginStaticMesh(sRetainedCache->mesh.span_count)) {
            staticVertices = NULL;
        }
        // streamed vertices carry their own alpha so the tint cannot apply to them
        if (!staticVertices && tinted) lighting = NULL;
    }
    // the ge needs normals and only comes close to the linear mode
    if (program->texgen && (!lighting || !staticVertices || !ctx->textureEnabled || !program->spanCache ||
                            !(ctx->geometryMode & G_LIGHTING) ||
                            ((program->texgen & N64PSP_MESH_TEXGEN_LINEAR) && !PspSettings_UseFastGraphics()))) {
        sRetainedStats.rejects[MESH_REJECT_STATE]++;
        return RETAINED_REJECT("generated-coordinates");
    }
    if ((ctx->geometryMode & G_TEXTURE_GEN) &&
        (!lighting || !staticVertices || !ctx->textureEnabled || !(ctx->geometryMode & G_LIGHTING) ||
         (program->exitMaterial.flags & N64PSP_MESH_TEXGEN) ||
         ((ctx->geometryMode & G_TEXTURE_GEN_LINEAR) && !PspSettings_UseFastGraphics()))) {
        sRetainedStats.rejects[MESH_REJECT_STATE]++;
        return RETAINED_REJECT("generated-coordinates");
    }

    compact = staticVertices != NULL;
    if (boundsResult != RETAINED_ADMIT) {
        int draws = staticVertices
            ? partial_begin(ctx, slot, program, posUvStatic ? 0U : lighting ? 1U : 2U, drawModelview)
            : -1;

        if (!draws) {
            psp_gfx_dl_retained_cull_exit(ctx, slot, program, depth, texturePrefix);
            return 1;
        }
        if (draws < 0 || !PspGfxBackendGu_BeginStaticMesh((u32) draws)) {
            sPartialActive = NULL;
            sRetainedStats.rejects[MESH_REJECT_BOUNDS]++;
            return RETAINED_REJECT("clip-guard-band");
        }
    }
    if (!staticVertices && (unlitPrim || unlitEnvBlend)) {
        sRetainedStats.rejects[MESH_REJECT_ALLOCATE]++;
        return RETAINED_REJECT("list-space");
    }
    if (!staticVertices && lighting) {
        stream = PspGfxBackendGu_AllocateMeshVertices(sRetainedCache->mesh.stream_count,
            sRetainedCache->mesh.span_count, sizeof(PspGfxGuLitVertex));
        if (!stream) lighting = NULL;
    }
    if (!staticVertices && !stream) {
        if (sRetainedReplayMode && !possiblePremul && !unlitEnvBlend) {
            if (sRetainedReplayMode == RETAINED_REPLAY_REPEAT) {
                staticVertices = retained_replay_lookup(ctx, slot);
            } else {
                stream = retained_replay_reserve(ctx);
            }
        }
        if (!staticVertices && !stream) {
            stream = PspGfxBackendGu_AllocateMeshVertices(sRetainedCache->mesh.stream_count,
                sRetainedCache->mesh.span_count, sizeof(PspGfxVertex));
            if (!stream) {
                sRetainedStats.rejects[MESH_REJECT_ALLOCATE]++;
                return RETAINED_REJECT("list-space");
            }
        }
    }

    // A retained program ends with a state only span
    if (texturePrefix && (program->count != 2 || program->spans[1].material.flags ||
                          (program->spans[0].material.flags & (N64PSP_MESH_LOAD_PALETTE | N64PSP_MESH_TEXTURE_LUT)) ||
                          texturePrefix >= sRetainedCache->mesh.command_count)) {
        texturePrefix = 0;
    }
    ctx->stats.commandCount += sRetainedCache->mesh.command_count - texturePrefix;

    if (discard) sRetainedStats.skipped += sRetainedWrites[slot].count;
    // vertices lit on the cpu read the aligned copy of the modelview
    if (stream) psp_gfx_dl_prepare_batch_matrices(ctx);
    psp_gfx_dl_retained_draw(ctx, slot, stream, program, lighting, staticVertices, compact, posUvStatic,
                             possiblePremul, texturePrefix, drawModelview, viewport, depth);
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
    if (ctx->worldRegion) {
        if (staticVertices) gWorldStats.nativeLeaves++;
        else gWorldStats.streamedLeaves++;
    }
#endif
    sRetainedStats.fallbacks--;
    sRetainedStats.hits++;
    sRetainedStats.spans += sRetainedCache->mesh.span_count;
    sRetainedStats.vertices += sRetainedCache->mesh.stream_count;
    sRetainedStats.triangles += sRetainedCache->mesh.index_count / 3;
    sRetainedStats.loaded += sRetainedCache->mesh.loaded_count;
    if (depth > ctx->stats.maxDepthReached) ctx->stats.maxDepthReached = depth;
#if PSP_GFX_DL_HOT_STATS
    ctx->stats.triangleCount += sRetainedCache->mesh.index_count / 3;
#endif
    return 1;
}
#undef RETAINED_REJECT
#endif
