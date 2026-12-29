#include "global.h"
#include "src/psp/frame_interpolation.h"
#include "src/psp/gu_census.h"
#include "src/psp/profiler.h"
#include "src/psp/renderer_starfield.h"

#include <n64psp/math.h>

#define PSP_FRAME_INTERPOLATION_MATRIX_CAPACITY ARRAY_COUNT(gGfxPools[0].mtx)
#define PSP_FRAME_INTERPOLATION_BUCKETS 256

typedef struct {
    const SPTask* task;
    s32 pool;
    s32 previousPool;
    u32 requested;
    u32 interpolated;
    u32 exact;
    u32 fallback;
    u32 missingHistory;
    u32 topologyMismatch;
    u32 matricesInterpolated;
    u32 repeatFallback;
    u32 repeated;
    int vfpuMatrixLerp;
    f32 alpha;
} PspFrameInterpolationPresentation;

typedef union {
    f32 period;
    struct {
        s16 x;
        s16 z;
    } ground;
} PspFrameInterpolationWrap;

// one record keeps every field of a matrix on one cache line
typedef struct {
    const void* identity;
    const void* drawSite;
    PspFrameInterpolationWrap wrap;
    u8 flags;
    u8 world;
    u8 view;
    u8 wrapAxis;
} PspFrameInterpolationMatrix;

typedef struct {
    u32 simulationVi;
    u32 generation;
    u32 epoch;
    s32 previousPool;
    s32 gameState;
    s32 drawMode;
    s32 level;
    u16 worldEnd;
    u16 worldCount;
    u8 simulationVIs;
    u8 valid;
    u8 eligible;
    u8 arenaCut;
    PspFrameInterpolationMatrix matrices[PSP_FRAME_INTERPOLATION_MATRIX_CAPACITY] __attribute__((aligned(64)));
    u32 invalidatedPrevious[(PSP_FRAME_INTERPOLATION_MATRIX_CAPACITY + 31) / 32];
} PspFrameInterpolationPool;

typedef struct {
    u8 players;
    s8 slot;
    Vec3f pos[4], eye[4], at[4];
} PspFrameInterpolationVersusView;

typedef struct {
    s16 nextGroup;
    s16 nextMatrix;
    s16 remaining;
} PspFrameInterpolationMatch;

static PspFrameInterpolationPool sPools[GFX_TASK_POOL_COUNT];
static PspFrameInterpolationVersusView sVersusViews[GFX_TASK_POOL_COUNT];
static PspFrameInterpolationPresentation sPresentation = { .pool = -1, .previousPool = -1 };
static s16 sPreviousMatrix[PSP_FRAME_INTERPOLATION_MATRIX_CAPACITY];
static u32 sGeneration;
static u32 sMatchedGeneration;
static u32 sMatchedMismatch;
static u32 sHistoryEpoch = 1;
static s32 sLatestPool = -1;
static s32 sRecordingPool = -1;
static int sVfpuMatrixLerp;
static s32 sWorldScope;
static const void* sMatrixIdentity;
static PspFrameInterpolationWrapAxis sWrapAxis;
static PspFrameInterpolationWrap sWrap;

static s32 psp_frame_interpolation_matrix_index(const Mtx* matrix, s32 pool) {
    uintptr_t address = (uintptr_t) matrix;
    uintptr_t base = (uintptr_t) gGfxPools[pool].mtx;
    uintptr_t end = base + sizeof(gGfxPools[pool].mtx);

    if ((address < base) || (address >= end) || (((address - base) % sizeof(Mtx)) != 0)) {
        return -1;
    }
    return (s32) ((address - base) / sizeof(Mtx));
}

void PspFrameInterpolation_Reset(void) {
    // An in flight presentation keeps its recorded samples through a reset
    sHistoryEpoch++;
    sLatestPool = -1;
    sRecordingPool = -1;
    sWorldScope = false;
    sMatrixIdentity = NULL;
    sWrapAxis = PSP_FRAME_INTERPOLATION_WRAP_NONE;
    sWrap.period = 0.0f;
    PspStarfield_BeginSimulationFrame(-1);
}

void PspFrameInterpolation_SetVfpuMatrixLerp(int enabled) {
    sVfpuMatrixLerp = enabled;
}

void PspFrameInterpolation_BeginSimulationFrame(SPTask* task, u32 simulationVi, u8 simulationVIs, s32 record) {
    s32 pool = Graphics_GetTaskPool(task);
    PspFrameInterpolationPool* state;
    u32 i;

    sRecordingPool = -1;
    sWorldScope = false;
    sMatrixIdentity = NULL;
    sWrapAxis = PSP_FRAME_INTERPOLATION_WRAP_NONE;
    sWrap.period = 0.0f;
    PspStarfield_BeginSimulationFrame(pool);
    if (pool < 0) {
        return;
    }

    state = &sPools[pool];
    state->simulationVi = simulationVi;
    state->generation = ++sGeneration;
    state->epoch = sHistoryEpoch;
    state->previousPool = sLatestPool == pool ? -1 : sLatestPool;
    state->worldEnd = 0;
    state->worldCount = 0;
    state->simulationVIs = simulationVIs;
    state->valid = false;
    state->eligible = false;
    state->arenaCut = false;
    sVersusViews[pool].players = 0;
    sVersusViews[pool].slot = -2;
    if (record) {
        for (i = 0; i < ARRAY_COUNT(state->invalidatedPrevious); i++) {
            state->invalidatedPrevious[i] = 0;
        }
        sRecordingPool = pool;
    }
}

void PspFrameInterpolation_SetWorldScope(s32 enabled) {
    sWorldScope = enabled != 0;
}

s32 PspFrameInterpolation_IsArenaJump(const Vec3f* previous, const Vec3f* current) {
    // a wrap moves a player or camera by one arena width
    return fabsf(current->x - previous->x) > 12000.0f || fabsf(current->z - previous->z) > 12000.0f;
}

void PspFrameInterpolation_SetVersusView(s32 fullViewSlot) {
    PspFrameInterpolationVersusView* current;
    const PspFrameInterpolationVersusView* previous;
    PspFrameInterpolationPool* state;
    s32 i;

    if (sRecordingPool < 0) {
        return;
    }

    state = &sPools[sRecordingPool];
    current = &sVersusViews[sRecordingPool];
    previous = state->previousPool < 0 ? NULL : &sVersusViews[state->previousPool];
    current->slot = fullViewSlot;
    for (i = 0; i < 4; i++) {
        const Player* player = &gPlayer[i];
        if (!gPlayerInactive[i]) {
            current->players |= 1U << i;
            current->pos[i] = player->pos;
        }
        if (fullViewSlot < 0 || fullViewSlot == i) {
            current->eye[i] = player->cam.eye;
            current->at[i] = player->cam.at;
        }
    }
    if (previous == NULL || previous->slot != fullViewSlot) {
        state->arenaCut = true;
        return;
    }
    for (i = 0; i < 4; i++) {
        if (((current->players & previous->players & (1U << i)) &&
             PspFrameInterpolation_IsArenaJump(&previous->pos[i], &current->pos[i])) ||
            ((fullViewSlot < 0 || fullViewSlot == i) &&
             (PspFrameInterpolation_IsArenaJump(&previous->eye[i], &current->eye[i]) ||
              PspFrameInterpolation_IsArenaJump(&previous->at[i], &current->at[i])))) {
            state->arenaCut = true;
            break;
        }
    }
}

void PspFrameInterpolation_SetMatrixIdentity(const void* identity) {
    sMatrixIdentity = identity;
}

void PspFrameInterpolation_ForgetIdentity(const void* identity) {
    PspFrameInterpolationPool* current;
    const PspFrameInterpolationPool* previous;
    u32 i;

    if (sRecordingPool < 0) {
        return;
    }
    current = &sPools[sRecordingPool];
    if (current->previousPool < 0) {
        return;
    }
    previous = &sPools[current->previousPool];
    // Record invalidations in the new sample so older presentations stay intact
    for (i = 0; previous->valid && (i < previous->worldEnd); i++) {
        if (previous->matrices[i].identity == identity) {
            current->invalidatedPrevious[i / 32] |= 1u << (i % 32);
        }
    }
}

void PspFrameInterpolation_SetMatrixWrap(PspFrameInterpolationWrapAxis axis, f32 distance, f32 scale) {
    if ((axis <= PSP_FRAME_INTERPOLATION_WRAP_NONE) || (axis > PSP_FRAME_INTERPOLATION_REBASE_Z) ||
        (distance == 0.0f) || (scale == 0.0f)) {
        sWrapAxis = PSP_FRAME_INTERPOLATION_WRAP_NONE;
        sWrap.period = 0.0f;
        return;
    }
    sWrapAxis = axis;
    sWrap.period = distance / scale;
}

void PspFrameInterpolation_SetGroundOrigin(s16 x, s16 z) {
    sWrapAxis = PSP_FRAME_INTERPOLATION_REBASE_GROUND;
    sWrap.ground.x = x;
    sWrap.ground.z = z;
}

void PspFrameInterpolation_RecordMatrix(const Mtx* matrix, u32 flags, const void* drawSite) {
    PspFrameInterpolationPool* state;
    s32 world;
    s32 index;

    if (sRecordingPool < 0) {
        return;
    }
    index = psp_frame_interpolation_matrix_index(matrix, sRecordingPool);
    if (index < 0) {
        return;
    }

    state = &sPools[sRecordingPool];
    world = sWorldScope && ((flags & G_MTX_PROJECTION) == 0);
    state->matrices[index].flags = (u8) flags;
    state->matrices[index].world = world;
    state->matrices[index].view = (gPlayerNum << 1) | (gReflectY < 0);
    state->matrices[index].drawSite = drawSite;
    state->matrices[index].identity = world ? sMatrixIdentity : NULL;
    state->matrices[index].wrapAxis = world ? (u8) sWrapAxis : PSP_FRAME_INTERPOLATION_WRAP_NONE;
    state->matrices[index].wrap = world ? sWrap : (PspFrameInterpolationWrap) { .period = 0.0f };
    if (world) {
        state->worldCount++;
        state->worldEnd = index + 1;
    }
}

void PspFrameInterpolation_EndSimulationFrame(SPTask* task, s32 eligible) {
    s32 pool = Graphics_GetTaskPool(task);

    sLatestPool = pool;
    if ((pool >= 0) && (pool == sRecordingPool)) {
        sPools[pool].gameState = gGameState;
        sPools[pool].drawMode = gDrawMode;
        sPools[pool].level = gCurrentLevel;
        sPools[pool].valid = true;
        sPools[pool].eligible = (eligible != 0) && (sPools[pool].worldCount != 0);
    }
    sRecordingPool = -1;
    sWorldScope = false;
    sMatrixIdentity = NULL;
    sWrapAxis = PSP_FRAME_INTERPOLATION_WRAP_NONE;
    sWrap.period = 0.0f;
}

static u32 psp_frame_interpolation_bucket(const PspFrameInterpolationPool* state, u32 index) {
    return (((uintptr_t) state->matrices[index].identity >> 4) ^ ((uintptr_t) state->matrices[index].drawSite >> 2) ^
            state->matrices[index].view) & (PSP_FRAME_INTERPOLATION_BUCKETS - 1);
}

static s32 psp_frame_interpolation_find_group(const PspFrameInterpolationPool* current, u32 index,
                                             const PspFrameInterpolationPool* previous,
                                             const PspFrameInterpolationMatch* matches, s32 group) {
    while (group >= 0) {
        if ((current->matrices[index].identity == previous->matrices[group].identity) &&
            (current->matrices[index].drawSite == previous->matrices[group].drawSite) &&
            (current->matrices[index].view == previous->matrices[group].view)) {
            break;
        }
        group = matches[group].nextGroup;
    }
    return group;
}

static void psp_frame_interpolation_match_matrices(const PspFrameInterpolationPool* current,
                                                  const PspFrameInterpolationPool* previous) {
    PspFrameInterpolationMatch matches[PSP_FRAME_INTERPOLATION_MATRIX_CAPACITY];
    s16 buckets[PSP_FRAME_INTERPOLATION_BUCKETS];
    s32 i;
    s32 group;
    s32 old;
    u32 bucket;

    for (i = 0; i < PSP_FRAME_INTERPOLATION_BUCKETS; i++) {
        buckets[i] = -1;
    }
    // Build ordered matrix chains for each object and draw site within a view
    for (i = previous->worldEnd - 1; i >= 0; i--) {
        if (!previous->matrices[i].world || (current->invalidatedPrevious[i / 32] & (1u << (i % 32)))) {
            continue;
        }
        bucket = psp_frame_interpolation_bucket(previous, i);
        group = psp_frame_interpolation_find_group(previous, i, previous, matches, buckets[bucket]);
        if (group < 0) {
            group = i;
            matches[group].nextGroup = buckets[bucket];
            matches[group].remaining = -1;
            buckets[bucket] = group;
        }
        matches[i].nextMatrix = matches[group].remaining;
        matches[group].remaining = i;
    }
    for (i = 0; i < current->worldEnd; i++) {
        sPreviousMatrix[i] = -1;
        if (!current->matrices[i].world) {
            continue;
        }
        bucket = psp_frame_interpolation_bucket(current, i);
        group = psp_frame_interpolation_find_group(current, i, previous, matches, buckets[bucket]);
        if (group < 0) {
            sPresentation.topologyMismatch = 1;
            continue;
        }
        old = matches[group].remaining;
        if ((old < 0) || (current->matrices[i].flags != previous->matrices[old].flags) ||
            (current->matrices[i].wrapAxis != previous->matrices[old].wrapAxis) ||
            ((current->matrices[i].wrapAxis != PSP_FRAME_INTERPOLATION_REBASE_GROUND) &&
             (current->matrices[i].wrap.period != previous->matrices[old].wrap.period))) {
            matches[group].remaining = -2;
            sPresentation.topologyMismatch = 1;
            continue;
        }
        sPreviousMatrix[i] = old;
        matches[group].remaining = matches[old].nextMatrix;
    }
    // A changed repeat count makes limb or repeated draw correspondence ambiguous
    for (i = 0; i < current->worldEnd; i++) {
        if (sPreviousMatrix[i] < 0) {
            continue;
        }
        bucket = psp_frame_interpolation_bucket(current, i);
        group = psp_frame_interpolation_find_group(current, i, previous, matches, buckets[bucket]);
        if (matches[group].remaining != -1) {
            sPreviousMatrix[i] = -1;
            sPresentation.topologyMismatch = 1;
        }
    }
}

SPTask* PspFrameInterpolation_PreparePresentation(SPTask* task, u32 presentationVi, u8 presentationVIs) {
    const PspFrameInterpolationPool* current;
    const PspFrameInterpolationPool* previous;
    PspFrameInterpolationPresentation* presentation = &sPresentation;
    u32 span;
    u32 targetVi;
    u32 offset;
    s32 pool = Graphics_GetTaskPool(task);

    *presentation = (PspFrameInterpolationPresentation) { .pool = -1, .previousPool = -1, .alpha = 1.0f };
    if ((pool < 0) || (sPools[pool].epoch != sHistoryEpoch)) {
        PspStarfield_PreparePresentation(-1, -1, 1.0f);
        return NULL;
    }

    current = &sPools[pool];
    presentation->task = task;
    presentation->pool = pool;
    PspStarfield_PreparePresentation(pool, -1, 1.0f);
    if (!current->valid || !current->eligible || (presentationVIs >= current->simulationVIs)) {
        return NULL;
    }

    presentation->requested = 1;
    // Keep every presentation between the two available simulation samples
    targetVi = presentationVi - (current->simulationVIs - 1);
    if (targetVi == current->simulationVi) {
        presentation->exact = 1;
        return NULL;
    }
    presentation->repeatFallback = presentationVIs == 1;
    previous = current->previousPool < 0 ? NULL : &sPools[current->previousPool];
    if ((previous == NULL) || (previous->epoch != current->epoch) ||
        !previous->valid || !previous->eligible || (current->generation != (previous->generation + 1)) ||
        (current->gameState != previous->gameState) || (current->drawMode != previous->drawMode) ||
        (current->level != previous->level)) {
        presentation->fallback = 1;
        presentation->missingHistory = 1;
        return NULL;
    }
    if (current->arenaCut) {
        presentation->fallback = 1;
        return NULL;
    }
    span = current->simulationVi - previous->simulationVi;
    offset = targetVi - previous->simulationVi;
    if ((span != current->simulationVIs) || ((s32) offset < 0) || (offset > span)) {
        presentation->fallback = 1;
        presentation->missingHistory = 1;
        return NULL;
    }
    // later presentations of a tick pair the same matrices
    if (sMatchedGeneration != current->generation) {
        psp_frame_interpolation_match_matrices(current, previous);
        sMatchedGeneration = current->generation;
        sMatchedMismatch = presentation->topologyMismatch;
    }
    presentation->topologyMismatch = sMatchedMismatch;
    presentation->interpolated = 1;
    presentation->alpha = (f32) offset / (f32) span;
    presentation->previousPool = current->previousPool;
    presentation->vfpuMatrixLerp = sVfpuMatrixLerp;
    PspStarfield_PreparePresentation(pool, presentation->previousPool, presentation->alpha);
    return &gGfxPools[presentation->previousPool].task;
}

s32 PspFrameInterpolation_ShouldPresent(SPTask* task) {
    PspFrameInterpolationPresentation* presentation = &sPresentation;

    if ((task == NULL) || (task != presentation->task)) {
        return true;
    }
    if ((presentation->repeatFallback != 0) && (presentation->fallback != 0)) {
        // fallback would draw current simulation state in a presentation intended for intermediate state
        // Keep the displayed image instead so the invalid midpoint cannot jump ahead for a frame
        presentation->repeated = 1;
        return false;
    }
    return true;
}

int PspFrameInterpolation_GetPresentationStamp(u32* outEpoch, u32* outGeneration) {
    const PspFrameInterpolationPresentation* presentation = &sPresentation;
    s32 pool = presentation->pool;

    if ((pool < 0) || !presentation->requested || !sPools[pool].valid || !sPools[pool].eligible) {
        return 0;
    }
    *outEpoch = sPools[pool].epoch;
    *outGeneration = sPools[pool].generation;
    return 1;
}

int PspFrameInterpolation_IsExactPresentation(void) {
    return (sPresentation.pool >= 0) && sPresentation.requested && sPresentation.exact && !sPresentation.interpolated;
}

static __attribute__((noinline)) s32 psp_frame_interpolation_adjust_wrap(
    const PspFrameInterpolationMatrix* current, const PspFrameInterpolationMatrix* previous,
    const Matrix* currentValue, const Matrix* previousValue, Matrix* adjusted) {
    f32 rawDistanceSq, negativeDistanceSq, positiveDistanceSq;
    f32 difference, wrapStep;
    s32 wrapDirection;
    u32 column;
    u32 wrapRow;

    if (current->wrapAxis == PSP_FRAME_INTERPOLATION_REBASE_GROUND) {
        f32 x = (f32) (current->wrap.ground.x - previous->wrap.ground.x);
        f32 z = (f32) (current->wrap.ground.z - previous->wrap.ground.z);
        const f32* right = previousValue->m[0];
        const f32* forward = previousValue->m[2];

        if (x == 0.0f && z == 0.0f) {
            return 0;
        }
        // ground positions are recorded before the model is scaled
        x /= sqrtf(SQ(right[0]) + SQ(right[1]) + SQ(right[2]));
        z /= sqrtf(SQ(forward[0]) + SQ(forward[1]) + SQ(forward[2]));
        *adjusted = *previousValue;
        for (column = 0; column < 3; column++) {
            adjusted->m[3][column] += x * right[column] + z * forward[column];
        }
        return -1;
    }

    /* A wrapped coordinate has equivalent transforms one period in either
     * direction. Interpolate from the copy closest to the previous frame
     * instead of crossing the discontinuity in the raw coordinate. */
    wrapRow = current->wrapAxis == PSP_FRAME_INTERPOLATION_REBASE_Z
                  ? 2 : current->wrapAxis - 1;
    rawDistanceSq = negativeDistanceSq = positiveDistanceSq = 0.0f;
    for (column = 0; column < 3; column++) {
        difference = currentValue->m[3][column] - previousValue->m[3][column];
        wrapStep = currentValue->m[wrapRow][column] * current->wrap.period;
        rawDistanceSq += difference * difference;
        negativeDistanceSq += (difference - wrapStep) * (difference - wrapStep);
        positiveDistanceSq += (difference + wrapStep) * (difference + wrapStep);
    }
    wrapDirection = 0;
    if ((negativeDistanceSq < rawDistanceSq) && (negativeDistanceSq <= positiveDistanceSq)) {
        wrapDirection = -1;
    } else if (positiveDistanceSq < rawDistanceSq) {
        wrapDirection = 1;
    }

    if (wrapDirection != 0) {
        s32 rebase = current->wrapAxis == PSP_FRAME_INTERPOLATION_REBASE_Z;

        wrapStep = current->wrap.period * (rebase ? -wrapDirection : wrapDirection);
        *adjusted = rebase ? *previousValue : *currentValue;
        for (column = 0; column < 4; column++) {
            adjusted->m[3][column] += currentValue->m[wrapRow][column] * wrapStep;
        }
        return rebase ? -1 : 1;
    }
    return 0;
}

s32 PspFrameInterpolation_ResolveMatrix(const Mtx* currentMatrix, u32 flags, Matrix* result) {
    const PspFrameInterpolationPool* current;
    PspFrameInterpolationPresentation* presentation = &sPresentation;
    const Matrix* currentValue;
    const Matrix* previousValue;
    Matrix adjusted __attribute__((aligned(16)));
    f32 alpha;
    u32 row;
    u32 column;
    s32 pool;
    s32 index;

    pool = presentation->pool;
    if (!presentation->interpolated || (pool < 0)) {
        return false;
    }
    index = psp_frame_interpolation_matrix_index(currentMatrix, pool);
    if (index < 0) {
        return false;
    }

    current = &sPools[pool];
    if ((index >= current->worldEnd) || !current->matrices[index].world ||
        (current->matrices[index].flags != (u8) flags) || (sPreviousMatrix[index] < 0)) {
        return false;
    }

    currentValue = (const Matrix*) currentMatrix;
    previousValue = (const Matrix*) &gGfxPools[presentation->previousPool].mtx[sPreviousMatrix[index]];
    if (current->matrices[index].wrapAxis != PSP_FRAME_INTERPOLATION_WRAP_NONE) {
        const PspFrameInterpolationMatrix* previous = &sPools[presentation->previousPool].matrices[sPreviousMatrix[index]];
        s32 side = psp_frame_interpolation_adjust_wrap(&current->matrices[index], previous, currentValue,
                                                       previousValue, &adjusted);

        if (side < 0) {
            previousValue = &adjusted;
        } else if (side > 0) {
            currentValue = &adjusted;
        }
    }
    alpha = presentation->alpha;
    if (presentation->vfpuMatrixLerp) {
        n64psp_mat4f_lerp(result->m, previousValue->m, currentValue->m, alpha);
    } else {
        for (row = 0; row < 4; row++) {
            for (column = 0; column < 4; column++) {
                result->m[row][column] = previousValue->m[row][column] +
                                         ((currentValue->m[row][column] - previousValue->m[row][column]) * alpha);
            }
        }
    }
    presentation->matricesInterpolated++;
    return true;
}

void PspFrameInterpolation_FinishPresentation(SPTask* task) {
    const PspFrameInterpolationPresentation* presentation = &sPresentation;
    s32 pool = presentation->pool;

    if ((pool < 0) || (task != presentation->task)) {
        return;
    }
    PspProfiler_RecordInterpolation(presentation->requested, presentation->interpolated, presentation->exact,
                                    presentation->fallback, presentation->missingHistory,
                                    presentation->topologyMismatch,
                                    presentation->requested ? sPools[pool].worldCount : 0,
                                    presentation->matricesInterpolated,
                                    presentation->repeated);
    (void) presentation;
    sPresentation.task = NULL;
    sPresentation.pool = -1;
}

#if PROFILE_CENSUS
void PspCensus_Interpolation(void* task) {
    const PspFrameInterpolationPresentation* presentation = &sPresentation;
    s32 pool = presentation->pool;
    if ((pool < 0) || (task != presentation->task)) return;
    PspCensus_Event(2, presentation->requested, presentation->interpolated, presentation->exact,
                    presentation->fallback, presentation->missingHistory, presentation->topologyMismatch,
                    presentation->matricesInterpolated, presentation->repeated);
}
#endif
