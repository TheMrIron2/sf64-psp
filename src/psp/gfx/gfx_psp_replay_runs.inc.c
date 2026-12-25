// replay calls stretches of the fresh list again with only their matrices patched
// a region starts at each matrix load and joins a run when every draw in it came from a retained mesh

#include "src/psp/gfx/gfx_psp_gu_device.h"

enum {
    RUNS_OFF,
    RUNS_RECORD,
    RUNS_REPLAY,
    RUNS_MAX = 64,
    RUNS_PATCHES = 768,
    RUNS_REGIONS = 256,
    RUNS_COPIES = 128,
    RUNS_TEXGENS = 128,
    RUNS_SAVE_INTERVAL = 8,
    RUNS_MODEL = 0x3B000000,
    RUNS_MODEL_16 = 0x3B000001,
    RUNS_BONE = 0x2B000000,
    RUNS_COPY = 0x01000000,
    RUNS_TEXGEN = 0x41000000,
};

// nothing is pending between regions so the batch fields need no copy
#define RUNS_SPAN(from, to) offsetof(PspGfxDlContext, from), \
    offsetof(PspGfxDlContext, to) - offsetof(PspGfxDlContext, from)
#define RUNS_SPANS(copy)                                    \
    copy(RUNS_SPAN(hudCanvasScaleX, batchCombineMode));     \
    copy(RUNS_SPAN(combineUsesTextureAlpha, batchAlphaTest)); \
    copy(RUNS_SPAN(terrainDepthBias, batchFog));            \
    copy(RUNS_SPAN(hasFogDepthRange, batchPretransformed)); \
    copy(RUNS_SPAN(uiLayout, hasVertexBounds))
#define RUNS_STATE_BYTES 512

typedef struct {
    u32* words;
    const Mtx* source;
    float depthBias;
    u32 command;
} PspReplayPatch;

typedef struct {
    const Gfx* first;
    const Gfx* next;
    u32* list;
    u32* end;
    u16 patch, patchEnd;
    u8 state[RUNS_STATE_BYTES] __attribute__((aligned(4)));
} PspReplayRun;

// a small mesh whose copies share one draw
typedef struct {
    const PspGfxGuCompactPosUvVertex* vertices;
    const u16* indices;
    u32 count;
} PspReplayCopies;

typedef struct {
    PspGfxGuMeshUv uv;
    int linear;
} PspReplayTexgen;

static PspReplayCopies sReplayCopies[RUNS_COPIES];
static PspReplayTexgen sReplayTexgens[RUNS_TEXGENS];
static PspReplayRun sReplayRuns[RUNS_MAX + 1];
static PspReplayPatch sReplayPatches[RUNS_PATCHES];
static int sRunsValid;
static u32 sRunNext;
static u32 sRunsEpoch, sRunsGeneration, sRunsEvictEpoch;
static int sRunsWidescreen;
static const Gfx* sRunsRoot;
// where the runs of the last tick ended
static u8 sRunEnds[RUNS_REGIONS];

static __attribute__((noinline)) void runs_save_state(const PspGfxDlContext* ctx, u8* state) {
#define RUNS_SAVE(...) RUNS_SAVE_SPAN(__VA_ARGS__)
#define RUNS_SAVE_SPAN(at, bytes) __builtin_memcpy(state, (const u8*) ctx + (at), bytes), state += (bytes)
    RUNS_SPANS(RUNS_SAVE);
}

static __attribute__((noinline)) void runs_load_state(PspGfxDlContext* ctx, const u8* state) {
#define RUNS_LOAD(...) RUNS_LOAD_SPAN(__VA_ARGS__)
#define RUNS_LOAD_SPAN(at, bytes) __builtin_memcpy((u8*) ctx + (at), state, bytes), state += (bytes)
    RUNS_SPANS(RUNS_LOAD);
}

// decide before the list opens because a replay must keep the fresh list and its textures
int PspGfxDl_BeginReplayRuns(void) {
    u32 epoch, generation;
    int stamped = PspSettings_UseFastGraphics() && PspFrameInterpolation_GetPresentationStamp(&epoch, &generation);

    if (stamped && sRunsValid && epoch == sRunsEpoch && generation == sRunsGeneration &&
        PspGfxGuDevice_CanKeepList() && sRunsEvictEpoch == PspGfxGuTexture_GetEvictEpoch() && sRunsWidescreen == PspDisplay_IsWidescreen()) {
        sRun.mode = RUNS_REPLAY;
        return 1;
    }
    sRunsValid = 0;
    sRun.mode = stamped ? RUNS_RECORD : RUNS_OFF;
    if (stamped) {
        sRunsEpoch = epoch;
        sRunsGeneration = generation;
        sRunsWidescreen = PspDisplay_IsWidescreen();
    }
    return 0;
}

static void runs_begin(const Gfx* root) {
    u8 mode = sRun.mode;

    sRunNext = 0;
    if (mode == RUNS_REPLAY && root != sRunsRoot) mode = RUNS_OFF;
    if (mode == RUNS_RECORD) {
        sRunsRoot = root;
        __builtin_memset(&sRun, 0, sizeof(sRun));
    }
    sRun.mode = mode;
}

static void runs_patch(u32* words, const Mtx* source, float depthBias, u32 command) {
    PspReplayPatch* patch = &sReplayPatches[sRun.patchCount];

    if (sRun.patchCount == RUNS_PATCHES || source == NULL) {
        sRun.mixed = 1;
        return;
    }
    sRun.patchCount++;
    patch->words = words;
    patch->source = source;
    patch->depthBias = depthBias;
    patch->command = command;
}

// writes the view positions of one copy
static void runs_place_copy(PspGfxVertex* out, const PspReplayCopies* mesh, const Matrix* matrix, float bias) {
    u32 i;

    for (i = 0; i < mesh->count; i++, out++) {
        const PspGfxGuCompactPosUvVertex* in = &mesh->vertices[mesh->indices[i]];
        const float x = (float) in->x, y = (float) in->y, z = (float) in->z;

        out->x = x * matrix->m[0][0] + y * matrix->m[1][0] + z * matrix->m[2][0] + matrix->m[3][0];
        out->y = x * matrix->m[0][1] + y * matrix->m[1][1] + z * matrix->m[2][1] + matrix->m[3][1];
        out->z = x * matrix->m[0][2] + y * matrix->m[1][2] + z * matrix->m[2][2] + matrix->m[3][2] + bias;
    }
}

// coordinates follow the normal along the up and right axes of the model
static void runs_texgen_matrix(Matrix* out, const PspReplayTexgen* texgen, const Matrix* modelview) {
    // the linear mode is an arc cosine and this slope stays closest to it
    const float slope = 65536.0f * (128.0f / 127.0f) * (texgen->linear ? 0.22f : 0.25f);
    const float* s = modelview->m[1];
    const float* t = modelview->m[0];
    const float lengthS = s[0] * s[0] + s[1] * s[1] + s[2] * s[2];
    const float lengthT = t[0] * t[0] + t[1] * t[1] + t[2] * t[2];
    const float scaleS = lengthS > 0.000001f ? slope * texgen->uv.scaleS / sqrtf(lengthS) : 0.0f;
    const float scaleT = lengthT > 0.000001f ? slope * texgen->uv.scaleT / sqrtf(lengthT) : 0.0f;
    u32 i;

    for (i = 0; i < 3; i++) {
        out->m[i][0] = s[i] * scaleS;
        out->m[i][1] = t[i] * scaleT;
        out->m[i][2] = 0.0f;
    }
    out->m[3][0] = 16384.0f * texgen->uv.scaleS + texgen->uv.offsetS;
    out->m[3][1] = 16384.0f * texgen->uv.scaleT + texgen->uv.offsetT;
    out->m[3][2] = 1.0f;
}

static __attribute__((noinline)) void runs_end_run(void) {
    PspReplayRun* run = &sReplayRuns[sRun.count];

    // the run stops at the last saved state so later regions are walked again
    if (sRun.saved) {
        run->next = sRun.savedNext;
        run->end = sRun.savedList - 1;
        run->patchEnd = sRun.savedPatch;
        sRun.count++;
    }
    sRun.open = 0;
    sRun.saved = 0;
}

static inline void runs_close_region(const PspGfxDlContext* ctx) {
    u32 region = sRun.region++;

    if (region == 0) return;
    // geometry still waiting for a flush would be lost on a replay
    if (!sRun.mixed && gPspGfxGuDraws - sRun.drawsAtStart == sRun.meshDraws &&
        !psp_gfx_dl_texture_barrier_has_pending(ctx)) {
        sRun.likely = 1;
        if (sRun.ready && !sRun.open) {
            PspReplayRun* run = &sReplayRuns[sRun.count];

            sRun.open = 1;
            sRun.sinceSaved = 0;
            run->first = sRun.first;
            run->list = sRun.list;
            run->patch = sRun.patch;
        }
        if (region < RUNS_REGIONS) sRunEnds[region] = 0;
        return;
    }
    if (region < RUNS_REGIONS) sRunEnds[region] = 1;
    sRun.likely = 0;
    if (sRun.open) runs_end_run();
    sRun.patchCount = sRun.patch;
}

static __attribute__((noinline)) void runs_save(const PspGfxDlContext* ctx, const Gfx* cmd) {
    runs_save_state(ctx, sReplayRuns[sRun.count].state);
    // replay turns this word into a return when the run ends here
    PspGfxBackendGu_WriteWord(0);
    sRun.saved = 1;
    sRun.sinceSaved = 0;
    sRun.savedNext = cmd;
    sRun.savedList = PspGfxBackendGu_ListPosition();
    sRun.savedPatch = sRun.patchCount;
}

static inline void runs_open_region(PspGfxDlContext* ctx, const Gfx* cmd) {
    if (sRun.open) {
        // the order of regions rarely changes between ticks so save where the last run ended
        if (sRun.region >= RUNS_REGIONS || sRunEnds[sRun.region] || ++sRun.sinceSaved >= RUNS_SAVE_INTERVAL) {
            runs_save(ctx, cmd);
        }
    } else if ((sRun.ready = sRun.likely && sRun.count < RUNS_MAX) != 0) {
        // a run must not depend on state from draws that replay emits again
        // only follow a pure region because the reset costs time
        sRun.list = PspGfxBackendGu_ListPosition();
        PspGfxBackendGu_BeginRun();
    }
    sRun.first = cmd;
    sRun.patch = sRun.patchCount;
    sRun.drawsAtStart = gPspGfxGuDraws;
    sRun.meshDraws = 0;
    sRun.mixed = 0;
}

static void runs_replay(PspGfxDlContext* ctx, const PspReplayRun* run) {
    const Mtx* loaded = NULL;
    const Matrix* matrix = NULL;
    Matrix storage __attribute__((aligned(16)));
    u32 i;

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_OTHER);
    for (i = run->patch; i < run->patchEnd; i++) {
        const PspReplayPatch* patch = &sReplayPatches[i];

        if (patch->source != loaded) {
            loaded = patch->source;
            matrix = PspFrameInterpolation_ResolveMatrix(loaded, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW, &storage)
                         ? &storage : (const Matrix*) loaded;
        }
        if (patch->command >> 24 == RUNS_COPY >> 24) {
            runs_place_copy((PspGfxVertex*) patch->words, &sReplayCopies[patch->command & 0xFFFFFF], matrix,
                            patch->depthBias);
            continue;
        }
        if (patch->command >> 24 == RUNS_TEXGEN >> 24) {
            Matrix texture __attribute__((aligned(16)));

            runs_texgen_matrix(&texture, &sReplayTexgens[patch->command & 0xFFFFFF], matrix);
            PspGfxBackendGu_PatchMatrix(patch->words, &texture.m[0][0], 0.0f, RUNS_TEXGEN);
            continue;
        }
        PspGfxBackendGu_PatchMatrix(patch->words, &matrix->m[0][0], patch->depthBias, patch->command);
    }
    PspGfxBackendGu_CallRun(run->list, run->end);
    runs_load_state(ctx, run->state);
    psp_gfx_dl_stage_ambient_light(ctx);
    for (i = 0; i < ARRAY_COUNT(ctx->lights); i++) psp_gfx_dl_stage_directional_light(ctx, i);
    sPspGfxDlRetainedLightingValid = 0;
    ctx->lightingStateDirty = 1;
    psp_gfx_dl_mark_effective_material_dirty(ctx);
    psp_gfx_dl_mark_material_classification_dirty(ctx);
    ctx->effectiveDepth.dirty = 1;
    ctx->effectiveFog.dirty = 1;
}

// returns where to continue when a run replaced the commands
static __attribute__((noinline)) const Gfx* runs_matrix(PspGfxDlContext* ctx, const Gfx* cmd, u32 depth) {
    u32 flags = (cmd->words.w0 >> 16) & 0xFF;
    const Mtx* source = psp_gfx_dl_resolve_ptr(ctx, cmd->words.w1);
    int plain = flags == (G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW) && (const u8*) source >= (const u8*) gGfxPools &&
                (const u8*) source < (const u8*) gGfxPools + sizeof(gGfxPools);
    int inRoot = depth == 0 && (const u8*) cmd >= (const u8*) gGfxPools &&
                 (const u8*) cmd < (const u8*) gGfxPools + sizeof(gGfxPools);

    if (sRun.mode == RUNS_REPLAY) {
        const PspReplayRun* run = &sReplayRuns[sRunNext];

        if (!inRoot || sRunNext == sRun.count || run->first != cmd) return NULL;
        sRunNext++;
        runs_replay(ctx, run);
        return run->next;
    }
    if (inRoot && plain) {
        runs_close_region(ctx);
        runs_open_region(ctx, cmd);
    } else if (!plain) {
        sRun.mixed = 1;
    }
    sRun.matrix = plain ? source : NULL;
    return NULL;
}

// the rest of the frame has its own replay
static void runs_finish(PspGfxDlContext* ctx, const Gfx* cmd) {
    if (sRun.mode != RUNS_RECORD) return;
    runs_close_region(ctx);
    if (sRun.open) {
        runs_save(ctx, cmd);
        runs_end_run();
    }
    sRun.mode = RUNS_OFF;
    sRunsEvictEpoch = PspGfxGuTexture_GetEvictEpoch();
    sRunsValid = 1;
}

static void runs_end(void) {
    // without the marker at the end of the world nothing closed the last run
    if (sRun.mode == RUNS_RECORD) sRunsValid = 0;
    sRun.mode = RUNS_OFF;
}
