#include "experiments/frame-pacing/trace.h"
#include "src/psp/audio_mode.h"
#include "batch.h"

int sceKernelDcacheInvalidateRange(const void* ptr, unsigned bytes);
int sceKernelDcacheWritebackRange(const void* ptr, unsigned bytes);
int Parallel_Credit(void);
int Parallel_AudioDue(void);

typedef struct {
    Vtx mesh[289];
    u16 order[289];
    const void* texture;
    const Gfx* dl;
} __attribute__((aligned(64))) WaterInput;

typedef struct {
    PspDynaFloorPool pool;
} __attribute__((aligned(64))) WaterOutput;

typedef struct {
    WaterInput input;
    WaterOutput media, local;
    const PspDynaFloorPool* chosen;
    unsigned seq, mode, start, status;
    volatile unsigned ge;
} Water;

static Water slots[GFX_TASK_POOL_COUNT];
static unsigned inFlight, serial;

static int build_water(const WaterInput* in, PspDynaFloorPool* out, int media) {
    for (unsigned i = 0; i < PSP_DYNAFLOOR_VERTICES; ++i) {
        if (media && !(i & 31) && Parallel_AudioDue()) return AUDIO_DUE;
        const Vtx* v = &in->mesh[in->order[i]];
        out->sourceVtx[i] = *v;
        out->vertices[i] = (PspTitaniaVertex) {
            (float)v->v.tc[0], (float)v->v.tc[1], 0xffffffffu,
            v->n.n[0], v->n.n[1], v->n.n[2], 0,
            (float)v->v.ob[0], (float)v->v.ob[1], (float)v->v.ob[2],
        };
    }
    for (unsigned r = 0; r < PSP_DYNAFLOOR_CELLS; ++r) {
        if (media && Parallel_AudioDue()) return AUDIO_DUE;
        for (unsigned g = 0; g < PSP_DYNAFLOOR_GROUPS; ++g) {
            unsigned start = g * PSP_DYNAFLOOR_GROUP_CELLS;
            Background_BoundDynaGrid(&out->groups[r][g], out->vertices, r, start,
                                     start + PSP_DYNAFLOOR_GROUP_CELLS);
        }
        Background_UnionBounds(&out->rows[r], out->groups[r], PSP_DYNAFLOOR_GROUPS);
    }
    Background_UnionBounds(&out->fullTile, out->rows, PSP_DYNAFLOOR_CELLS);
    out->texture = in->texture;
    out->sourceDl = in->dl;
    return JOB_OK;
}

void* Parallel_Input(unsigned slot) {
    return &slots[slot].input;
}

void* Parallel_Output(unsigned slot) {
    return &slots[slot].media;
}

unsigned Parallel_InputBytes(void) {
    return sizeof(WaterInput);
}

unsigned Parallel_OutputBytes(void) {
    return sizeof(WaterOutput);
}

int Parallel_Build(unsigned slot) {
    return build_water(&slots[slot].input, &slots[slot].media.pool, 1);
}

static int water_complete(void) {
    if (!inFlight) return 1;
    if (LINK.done != inFlight) return 0;
    BARRIER();
    PACE_EVENT(JOB_TIMING, inFlight, LINK.started, LINK.ended, LINK.longest, LINK.cache);
    inFlight = 0;
    return 1;
}

static void water_local(Water* w) {
    build_water(&w->input, &w->local.pool, 0);
    PspGfxBackendGu_SealMeshData(w->local.pool.vertices, sizeof(w->local.pool.vertices));
    w->chosen = &w->local.pool;
}

const PspDynaFloorPool* Parallel_WaterBind(const PspDynaFloorPool* token) {
    if (!token) return NULL;
    for (unsigned i = 0; i < GFX_TASK_POOL_COUNT; ++i) {
        Water* w = &slots[i];
        if (token != &w->local.pool) continue;
        if (!w->chosen) {
            unsigned then = sceKernelGetSystemTimeLow(), errors = 0;
            if (inFlight != w->seq || !water_complete()) {
                if (inFlight == w->seq) {
                    LINK.cancel = w->seq;
                    BARRIER();
                }
                w->status = NOT_READY;
            } else {
                w->status = LINK.status;
            }
            if (!w->status) {
                sceKernelDcacheInvalidateRange(&w->media, sizeof(w->media));
                if (w->mode == VERIFY_JOB) {
                    water_local(w);
                    unsigned char* cpu = (unsigned char*)&w->local.pool;
                    unsigned char* me = (unsigned char*)&w->media.pool;
                    for (unsigned k = 0; k < sizeof(PspDynaFloorPool); ++k) errors += cpu[k] != me[k];
                }
                if (!errors) w->chosen = &w->media.pool;
            } else {
                water_local(w);
            }
            PACE_EVENT(JOB_CONSUME, w->seq, then - w->start, w->status, sceKernelGetSystemTimeLow() - then,
                       w->chosen == &w->media.pool);
            PACE_EVENT(JOB_RESULT, w->seq, w->status, w->chosen == &w->media.pool, 289, errors);
        }
        w->ge = 1;
        return w->chosen;
    }
    return token;
}

void Parallel_GeDone(void) {
    for (unsigned i = 0; i < GFX_TASK_POOL_COUNT; ++i) slots[i].ge = 0;
}

static const PspDynaFloorPool* water_dispatch(const Vtx* mesh, const u16* order,
                                              const void* texture, const Gfx* dl) {
    unsigned mode = gPaceActive ? (Pace_ActorOptions() >> 16) & 3 : 0;
    unsigned i = gGfxPool - gGfxPools;
    Water* w = &slots[i];
    unsigned begin = sceKernelGetSystemTimeLow(), copy = 0, publish = 0, status = 0;
    if (!++serial) ++serial;
    if (mode && (!water_complete() || w->ge)) status = FULL;
    if (mode >= MEDIA_JOB && !status) {
        status = PspAudioMode_GetActive() == PSP_AUDIO_ASYNC ? Parallel_Credit() : UNAVAILABLE;
    }
    if (mode && !status) {
        w->chosen = NULL;
        w->seq = serial;
        w->mode = mode;
        w->start = begin;
        w->status = 0;
        __builtin_memcpy(w->input.mesh, mesh, sizeof(w->input.mesh));
        __builtin_memcpy(w->input.order, order, sizeof(w->input.order));
        w->input.texture = texture;
        w->input.dl = dl;
        copy = sceKernelGetSystemTimeLow() - begin;
        if (mode == INLINE_JOB) {
            water_local(w);
        } else {
            sceKernelDcacheWritebackRange(&w->input, sizeof(w->input));
            publish = sceKernelGetSystemTimeLow() - begin - copy;
            status = Parallel_Credit();
            if (!status) {
                inFlight = serial;
                LINK.mode = i;
                LINK.credit = (Pace_ActorOptions() & PACE_CLOCK_222) ? 442000 : 662000;
                LINK.cancel = 0;
                BARRIER();
                LINK.publish = serial;
                BARRIER();
            }
        }
    }
    const PspDynaFloorPool* result = (!mode || status)
        ? Background_PublishDynaFloor(mesh, order, texture, dl) : &w->local.pool;
    PACE_EVENT(JOB_PUBLISH, serial, 289, copy, publish, sceKernelGetSystemTimeLow() - begin);
    if (mode < MEDIA_JOB || status) PACE_EVENT(JOB_RESULT, serial, status, mode && !status, 289, 0);
    return result;
}
