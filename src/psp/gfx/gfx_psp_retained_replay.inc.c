#ifdef WORLD_GE_WIDE
#include "experiments/frame-pacing/trace.h"
#endif

enum {
    RETAINED_REPLAY_FRESH = 1,
    RETAINED_REPLAY_REPEAT,
    RETAINED_REPLAY_LEAVES = 160,
    RETAINED_REPLAY_VERTICES = 4096,
    RETAINED_REPLAY_LOOKAHEAD = 8,
};

typedef struct {
    const Gfx* site;
    n64psp_vec4f ambient;
    n64psp_vec4f modelDirs[2];
    n64psp_vec4f lightColors[2];
    u16 slot, vertexFirst;
    u8 combine, primitiveA, lightCount;
} RetainedReplayEntry;

static RetainedReplayEntry sRetainedReplayEntries[RETAINED_REPLAY_LEAVES];
static PspGfxVertex sRetainedReplayVertices[RETAINED_REPLAY_VERTICES] __attribute__((aligned(64)));
static const Gfx* sRetainedReplayRoot;
static const Gfx* sRetainedReplaySite;
static u32 sRetainedReplayEpoch, sRetainedReplayGeneration;
static u32 sRetainedReplayMode, sRetainedReplayCursor;
static u32 sRetainedReplayLeafCount, sRetainedReplayVertexCount;
static u32 sRetainedReplayPendingVertex;
static int sRetainedReplayPending;
#ifdef WORLD_GE_WIDE
static u32 sRetainedReplayHits, sRetainedReplayDraws, sRetainedReplayReused, sRetainedReplayRelit;
#endif

static PspGfxVertex* retained_replay_vertices(u32 first) {
    // Uncached writes match sceGuGetMemory with zero writeback syscalls
    return (PspGfxVertex*)((uintptr_t)(sRetainedReplayVertices + first) | 0x40000000u);
}

static __attribute__((noinline)) void retained_replay_begin(const Gfx* root) {
    u32 epoch, generation;

    sRetainedReplayMode = 0;
    sRetainedReplaySite = NULL;
    sRetainedReplayPending = 0;
    if (!PspGfxBackend_IsGu() || PspSettings_UseFastGraphics() ||
        !PspFrameInterpolation_GetPresentationStamp(&epoch, &generation)) {
        sRetainedReplayRoot = NULL;
        return;
    }
#ifdef WORLD_GE_WIDE
    if (gPaceActive && !(Pace_ActorOptions() & PACE_RETAINED_REPLAY_ENABLE)) {
        sRetainedReplayRoot = NULL;
        return;
    }
#endif

    if (root == sRetainedReplayRoot && epoch == sRetainedReplayEpoch && generation == sRetainedReplayGeneration) {
        sRetainedReplayMode = RETAINED_REPLAY_REPEAT;
        sRetainedReplayCursor = 0;
#ifdef WORLD_GE_WIDE
        sRetainedReplayHits = sRetainedReplayDraws = sRetainedReplayReused = sRetainedReplayRelit = 0;
#endif
    } else {
        sRetainedReplayRoot = root;
        sRetainedReplayEpoch = epoch;
        sRetainedReplayGeneration = generation;
        sRetainedReplayMode = RETAINED_REPLAY_FRESH;
        sRetainedReplayLeafCount = sRetainedReplayVertexCount = 0;
    }
}

static __attribute__((noinline)) void retained_replay_end(void) {
#ifdef WORLD_GE_WIDE
    if (sRetainedReplayMode == RETAINED_REPLAY_FRESH) {
        u32 used = sRetainedReplayLeafCount * sizeof(RetainedReplayEntry) +
            sRetainedReplayVertexCount * sizeof(PspGfxVertex);
        u32 reserved = sizeof(sRetainedReplayEntries) + sizeof(sRetainedReplayVertices);

        PACE_EVENT(PACE_RETAINED_REPLAY, RETAINED_REPLAY_FRESH, sRetainedReplayLeafCount,
                   0, used, reserved);
    } else if (sRetainedReplayMode == RETAINED_REPLAY_REPEAT) {
        PACE_EVENT(PACE_RETAINED_REPLAY, RETAINED_REPLAY_REPEAT, sRetainedReplayHits,
                   sRetainedReplayDraws, sRetainedReplayReused, sRetainedReplayRelit);
    }
#endif
}

static const n64psp_directional_lightf* retained_replay_lights(const PspGfxDlContext* ctx) {
    return ctx->groupedLightCount ? sPspGfxDlGroupedLightingLights : sPspGfxDlLightingLights;
}

static u32 retained_replay_light_count(const PspGfxDlContext* ctx) {
    return ctx->groupedLightCount ? ctx->groupedLightCount : ctx->lightCount;
}

static __attribute__((noinline)) void* retained_replay_reserve(const PspGfxDlContext* ctx) {
    u32 vertices = sRetainedCache->mesh.stream_count;
    u32 lightCount = retained_replay_light_count(ctx);

    sRetainedReplayPending = 0;
    if (!(ctx->geometryMode & G_LIGHTING) || lightCount == 0 || lightCount > 2 ||
        sRetainedReplayLeafCount == RETAINED_REPLAY_LEAVES ||
        vertices > RETAINED_REPLAY_VERTICES - sRetainedReplayVertexCount) {
        return NULL;
    }
    if (!PspGfxBackendGu_BeginStaticMesh(sRetainedCache->mesh.span_count)) return NULL;
    sRetainedReplayPendingVertex = sRetainedReplayVertexCount;
    sRetainedReplayVertexCount += vertices;
    sRetainedReplayPending = 1;
    return retained_replay_vertices(sRetainedReplayPendingVertex);
}

static __attribute__((noinline)) void retained_replay_record(const PspGfxDlContext* ctx, u32 slot) {
    RetainedReplayEntry* entry = &sRetainedReplayEntries[sRetainedReplayLeafCount++];
    const n64psp_mat4f* mv = &ctx->alignedMatrices.modelview;
    const n64psp_directional_lightf* lights = retained_replay_lights(ctx);
    u32 i, lightCount = retained_replay_light_count(ctx);
    float n0 = mv->m[0][0] * mv->m[0][0] + mv->m[0][1] * mv->m[0][1] + mv->m[0][2] * mv->m[0][2];
    float invScale;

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

    entry->site = sRetainedReplaySite;
    entry->slot = (u16)slot;
    entry->vertexFirst = (u16)sRetainedReplayPendingVertex;
    entry->combine = (u8)ctx->combineMode;
    entry->primitiveA = ctx->primitiveA;
    entry->lightCount = (u8)lightCount;
    entry->ambient = sPspGfxDlLightingAmbient;
    for (i = 0; i < lightCount; i++) {
        const n64psp_directional_lightf* l = &lights[i];

        entry->modelDirs[i].x = (mv->m[0][0] * l->direction.x + mv->m[0][1] * l->direction.y + mv->m[0][2] * l->direction.z) * invScale;
        entry->modelDirs[i].y = (mv->m[1][0] * l->direction.x + mv->m[1][1] * l->direction.y + mv->m[1][2] * l->direction.z) * invScale;
        entry->modelDirs[i].z = (mv->m[2][0] * l->direction.x + mv->m[2][1] * l->direction.y + mv->m[2][2] * l->direction.z) * invScale;
        entry->modelDirs[i].w = 0.0f;
        entry->lightColors[i] = l->color;
    }
}

static __attribute__((noinline)) const void* retained_replay_lookup(const PspGfxDlContext* ctx, u32 slot) {
    const n64psp_mat4f* mv = &ctx->alignedMatrices.modelview;
    const n64psp_directional_lightf* lights = retained_replay_lights(ctx);
    u32 count = retained_replay_light_count(ctx);
    u32 limit = sRetainedReplayCursor + RETAINED_REPLAY_LOOKAHEAD;
    u32 idx, i;
    float n0, n1, n2, eps;

    if (limit > sRetainedReplayLeafCount) limit = sRetainedReplayLeafCount;
    for (idx = sRetainedReplayCursor; idx < limit; idx++) {
        const RetainedReplayEntry* entry = &sRetainedReplayEntries[idx];

        if (entry->site != sRetainedReplaySite || entry->slot != slot) continue;
        sRetainedReplayCursor = idx + 1;
        if (!(ctx->geometryMode & G_LIGHTING) || count != entry->lightCount ||
            ctx->combineMode != entry->combine ||
            (entry->combine == PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA &&
             (ctx->primitiveA != entry->primitiveA ||
              (ctx->primitiveR & ctx->primitiveG & ctx->primitiveB) != 255U)) ||
            __builtin_memcmp(&entry->ambient, &sPspGfxDlLightingAmbient, sizeof(entry->ambient)) != 0) {
            goto miss;
        }
        n0 = mv->m[0][0] * mv->m[0][0] + mv->m[0][1] * mv->m[0][1] + mv->m[0][2] * mv->m[0][2];
        if (n0 <= 0.000001f) goto miss;
        n1 = mv->m[1][0] * mv->m[1][0] + mv->m[1][1] * mv->m[1][1] + mv->m[1][2] * mv->m[1][2];
        n2 = mv->m[2][0] * mv->m[2][0] + mv->m[2][1] * mv->m[2][1] + mv->m[2][2] * mv->m[2][2];
        eps = n0 * 0.005f;
        if (__builtin_fabsf(n1 - n0) > eps || __builtin_fabsf(n2 - n0) > eps) goto miss;
        // Compare model space light direction so camera motion cancels out
        for (i = 0; i < count; i++) {
            const n64psp_directional_lightf* l = &lights[i];
            float dx, dy, dz, dot, len2;

            if (__builtin_memcmp(&entry->lightColors[i], &l->color, sizeof(l->color)) != 0) goto miss;
            dx = mv->m[0][0] * l->direction.x + mv->m[0][1] * l->direction.y + mv->m[0][2] * l->direction.z;
            dy = mv->m[1][0] * l->direction.x + mv->m[1][1] * l->direction.y + mv->m[1][2] * l->direction.z;
            dz = mv->m[2][0] * l->direction.x + mv->m[2][1] * l->direction.y + mv->m[2][2] * l->direction.z;
            dot = dx * entry->modelDirs[i].x + dy * entry->modelDirs[i].y + dz * entry->modelDirs[i].z;
            len2 = dx * dx + dy * dy + dz * dz;
            if (dot <= 0.0f || dot * dot < 0.990025f * len2) goto miss;
        }
        if (!PspGfxBackendGu_BeginStaticMesh(sRetainedCache->mesh.span_count)) return NULL;
#ifdef WORLD_GE_WIDE
        sRetainedReplayHits++;
        sRetainedReplayDraws += sRetainedCache->mesh.span_count;
        sRetainedReplayReused += sRetainedCache->mesh.stream_count;
#endif
        return retained_replay_vertices(entry->vertexFirst);
    miss:
#ifdef WORLD_GE_WIDE
        sRetainedReplayRelit += sRetainedCache->mesh.stream_count;
#endif
        return NULL;
    }
    return NULL;
}
