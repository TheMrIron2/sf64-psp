#include "experiments/actor-geometry/audit.h"
#include "src/psp/command_source.h"

#define ACTOR_AUDIT_ROWS 2048

enum {
    AUDIT_VERTEX, AUDIT_TRANSFORM, AUDIT_CLIP, AUDIT_MATERIAL, AUDIT_TEXTURE,
    AUDIT_TRIANGLE, AUDIT_FLUSH, AUDIT_COPY, AUDIT_PHASES
};

typedef struct {
    unsigned us[AUDIT_PHASES];
    unsigned loaded, lit, triangles, rejected, clipped, output, restored, skipped, lightMask;
    unsigned incoming[2], outgoing[2];
} ActorAuditWork;

typedef struct {
    const Gfx* child;
    const char* outcome;
    unsigned raw, object, source, geometry, lights, combine, replay;
} ActorAuditKey;

typedef struct {
    ActorAuditKey key;
    ActorAuditWork work;
    unsigned visits, us, commands;
} ActorAuditRow;

typedef struct ActorAuditCall {
    struct ActorAuditCall* parent;
    ActorAuditKey key;
    ActorAuditWork work;
    unsigned serial, at, command, children, childCommands, wrote[2];
} ActorAuditCall;

typedef struct {
    ActorAuditRow* row;
    unsigned owner, exported;
} ActorAuditSlot;

static ActorAuditRow sActorAuditRows[ACTOR_AUDIT_ROWS];
static ActorAuditCall* sActorAuditCall;
static ActorAuditSlot sActorAuditSlots[PSP_GFX_DL_MAX_VERTICES];
static unsigned sActorAuditObjectVisits[2][ACTOR_AUDIT_NO_OBJECT];
static unsigned sActorAuditSamples[2];
static unsigned sActorAuditSource, sActorAuditObject, sActorAuditReplay, sActorAuditSerial, sActorAuditOverflow;
static unsigned sActorAuditPhase[AUDIT_PHASES], sActorAuditPhaseDepth, sActorAuditPhaseAt;
static int sActorAuditActive;
extern Gfx gRcpSetupDLs[][9];

static void ActorAudit_Frame(void) {
    sActorAuditActive = ActorAudit_Sample(&sActorAuditReplay);
    if (!sActorAuditActive) return;
    sActorAuditSamples[sActorAuditReplay]++;
    sActorAuditObject = ACTOR_AUDIT_NO_OBJECT;
    sActorAuditSource = PSP_COMMAND_SOURCE_UNATTRIBUTED;
    __builtin_memset(sActorAuditSlots, 0, sizeof(sActorAuditSlots));
}

static int ActorAudit_TracksSource(void) {
    return sActorAuditSource == PSP_COMMAND_SOURCE_SCENERY || sActorAuditSource == PSP_COMMAND_SOURCE_ACTOR ||
           sActorAuditSource == PSP_COMMAND_SOURCE_BOSS || sActorAuditSource == PSP_COMMAND_SOURCE_SPRITE ||
           sActorAuditSource == PSP_COMMAND_SOURCE_ITEM;
}

static __attribute__((noinline)) void ActorAudit_Open(ActorAuditCall* call, const PspGfxDlContext* ctx,
                                                     const Gfx* child, unsigned raw) {
    *call = (ActorAuditCall) {
        .parent = sActorAuditCall,
        .key = {child, "compatibility", raw, sActorAuditObject, sActorAuditSource, ctx->geometryMode,
                ctx->lightCount, ctx->combineMode, sActorAuditReplay},
        .serial = ++sActorAuditSerial,
        .at = sceKernelGetSystemTimeLow(),
        .command = ctx->stats.commandCount,
    };
    sActorAuditCall = call;
}

static ActorAuditRow* ActorAudit_Find(const ActorAuditKey* key) {
    unsigned addr = (uintptr_t)key->child;
    unsigned index = ((addr >> 3) ^ (addr >> 14) ^ key->object ^ key->geometry ^ key->replay) & (ACTOR_AUDIT_ROWS - 1);

    for (unsigned i = 0; i < ACTOR_AUDIT_ROWS; i++) {
        ActorAuditRow* row = &sActorAuditRows[index];
        const ActorAuditKey* k = &row->key;

        if (!k->child) {
            row->key = *key;
            return row;
        }
        if (k->child == key->child && k->raw == key->raw && k->outcome == key->outcome && k->object == key->object &&
            k->source == key->source && k->geometry == key->geometry && k->lights == key->lights &&
            k->combine == key->combine && k->replay == key->replay) return row;
        index = (index + 1) & (ACTOR_AUDIT_ROWS - 1);
    }
    sActorAuditOverflow++;
    return NULL;
}

static __attribute__((noinline)) void ActorAudit_Close(ActorAuditCall* call, const PspGfxDlContext* ctx) {
    unsigned elapsed = sceKernelGetSystemTimeLow() - call->at;
    unsigned commands = ctx->stats.commandCount - call->command;
    ActorAuditWork* work = &call->work;
    ActorAuditRow* row;

    sActorAuditCall = call->parent;
    if (call->parent) {
        call->parent->children += elapsed;
        call->parent->childCommands += commands;
    }
    row = ActorAudit_Find(&call->key);
    if (!row) return;
    row->visits++;
    row->us += elapsed - call->children;
    row->commands += commands - call->childCommands;
    for (unsigned i = 0; i < AUDIT_PHASES; i++) row->work.us[i] += work->us[i];
    row->work.loaded += work->loaded;
    row->work.lit += work->lit;
    row->work.triangles += work->triangles;
    row->work.rejected += work->rejected;
    row->work.clipped += work->clipped;
    row->work.output += work->output;
    row->work.restored += work->restored;
    row->work.skipped += work->skipped;
    row->work.lightMask |= work->lightMask;
    for (unsigned word = 0; word < 2; word++) {
        unsigned writes = call->wrote[word];

        row->work.incoming[word] |= work->incoming[word];
        while (writes) {
            unsigned slot = __builtin_ctz(writes);
            ActorAuditSlot* owner = &sActorAuditSlots[word * 32 + slot];

            writes &= writes - 1;
            if (owner->owner != call->serial) continue;
            owner->row = row;
            row->work.outgoing[word] |= owner->exported << slot;
        }
    }
}

static inline void ActorAudit_Outcome(const char* outcome) {
    if (sActorAuditCall) sActorAuditCall->key.outcome = outcome;
}

static inline void ActorAudit_Write(unsigned first, unsigned count) {
    ActorAuditCall* call = sActorAuditCall;

    if (!sActorAuditActive) return;
    for (unsigned slot = first; slot < first + count; slot++) {
        sActorAuditSlots[slot] = (ActorAuditSlot) { .owner = call ? call->serial : 0 };
        if (call) call->wrote[slot >> 5] |= 1u << (slot & 31);
    }
}

static inline void ActorAudit_Read(unsigned slot) {
    ActorAuditCall* call = sActorAuditCall;
    ActorAuditSlot* owner = &sActorAuditSlots[slot];
    unsigned word = slot >> 5, bit = 1u << (slot & 31);

    if (call && owner->owner == call->serial) return;
    if (call) call->work.incoming[word] |= bit;
    owner->exported = 1;
    if (owner->row) owner->row->work.outgoing[word] |= bit;
}

static __attribute__((noinline)) void ActorAudit_ReadTri(unsigned a, unsigned b, unsigned c) {
    ActorAudit_Read(a);
    ActorAudit_Read(b);
    ActorAudit_Read(c);
}

static inline int ActorAudit_Phase(PspProfilePhase phase) {
    switch (phase) {
        case PSP_PROFILE_PHASE_G_VTX: return AUDIT_VERTEX;
        case PSP_PROFILE_PHASE_CLIPPING: return AUDIT_CLIP;
        case PSP_PROFILE_PHASE_TEXTURE_PREPARE: return AUDIT_TEXTURE;
        case PSP_PROFILE_PHASE_BATCH_FLUSH: return AUDIT_FLUSH;
        default: return -1;
    }
}

static __attribute__((noinline)) void ActorAudit_PhaseBegin(unsigned phase) {
    unsigned now = sceKernelGetSystemTimeLow();

    if (sActorAuditPhaseDepth) {
        sActorAuditCall->work.us[sActorAuditPhase[sActorAuditPhaseDepth - 1]] += now - sActorAuditPhaseAt;
    }
    sActorAuditPhase[sActorAuditPhaseDepth++] = phase;
    sActorAuditPhaseAt = now;
}

static __attribute__((noinline)) void ActorAudit_PhaseEnd(void) {
    unsigned now = sceKernelGetSystemTimeLow();

    sActorAuditCall->work.us[sActorAuditPhase[--sActorAuditPhaseDepth]] += now - sActorAuditPhaseAt;
    sActorAuditPhaseAt = now;
}

void ActorAudit_BackendCopyBegin(void) {
    if (sActorAuditCall) ActorAudit_PhaseBegin(AUDIT_COPY);
}

void ActorAudit_BackendCopyEnd(void) {
    if (sActorAuditCall) ActorAudit_PhaseEnd();
}

void ActorAudit_Save(void) {
    FILE* file = fopen("host0:/actor-geometry.csv", "w");

    if (!file) return;
    fprintf(file, "samples,%u,%u,overflow,%u,setup_anchor,%08x\n", sActorAuditSamples[0], sActorAuditSamples[1],
            sActorAuditOverflow, (unsigned)(uintptr_t)gRcpSetupDLs);
    for (unsigned object = 0; object < ACTOR_AUDIT_NO_OBJECT; object++) {
        unsigned fresh = sActorAuditObjectVisits[0][object], replay = sActorAuditObjectVisits[1][object];
        if (fresh || replay) fprintf(file, "object,%u,%u,%u\n", object, fresh, replay);
    }
    fputs("address,raw,object,source,geometry,lights,combine,replay,outcome,visits,us,commands,loaded,lit,triangles,"
          "rejected,clipped,output,restored,skipped,slot_in,slot_out,vertex_us,transform_us,clip_us,material_us,"
          "texture_us,triangle_us,flush_us,copy_us,light_mask\n", file);
    for (unsigned i = 0; i < ACTOR_AUDIT_ROWS; i++) {
        const ActorAuditRow* row = &sActorAuditRows[i];
        const ActorAuditKey* k = &row->key;
        const ActorAuditWork* w = &row->work;

        if (!k->child) continue;
        fprintf(file, "%08x,%08x,%u,%u,%08x,%u,%u,%u,%s,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%08x%08x,%08x%08x",
                (unsigned)(uintptr_t)k->child, k->raw, k->object, k->source, k->geometry, k->lights, k->combine,
                k->replay, k->outcome, row->visits, row->us, row->commands, w->loaded, w->lit, w->triangles,
                w->rejected, w->clipped, w->output, w->restored, w->skipped,
                w->incoming[1], w->incoming[0], w->outgoing[1], w->outgoing[0]);
        for (unsigned p = 0; p < AUDIT_PHASES; p++) fprintf(file, ",%u", w->us[p]);
        fprintf(file, ",%x\n", w->lightMask);
    }
    fclose(file);
}

#undef PspProfiler_PhaseBegin
#undef PspProfiler_PhaseEnd
#undef PspProfiler_CountTriangleCommand
#undef PspProfiler_CountTriangleResult
#undef PspProfiler_RenderPhaseBegin
#undef PspProfiler_RenderPhaseEnd
#define PspProfiler_PhaseBegin(phase) do { \
    if (ActorAudit_Phase(phase) >= 0 && sActorAuditCall) ActorAudit_PhaseBegin(ActorAudit_Phase(phase)); \
} while (0)
#define PspProfiler_PhaseEnd(phase) do { \
    if (ActorAudit_Phase(phase) >= 0 && sActorAuditCall) ActorAudit_PhaseEnd(); \
} while (0)
#define PspProfiler_CountTriangleCommand(count, tri1, tri2) do { \
    if (sActorAuditCall) sActorAuditCall->work.triangles += (count); \
} while (0)
#define PspProfiler_CountTriangleResult(accepted, rejects, clips, generated, outputs) do { \
    if (sActorAuditCall) { \
        sActorAuditCall->work.rejected += (rejects); \
        sActorAuditCall->work.clipped += (clips); \
        sActorAuditCall->work.output += (outputs); \
    } \
} while (0)
#define PspProfiler_RenderPhaseBegin() (sActorAuditCall ? sceKernelGetSystemTimeLow() : 0)
#define PspProfiler_RenderPhaseEnd(phase, start) do { \
    if ((phase) == PSP_PROFILE_PHASE_G_VTX_TRANSFORM && (start)) \
        sActorAuditCall->work.us[AUDIT_TRANSFORM] += sceKernelGetSystemTimeLow() - (unsigned)(start); \
} while (0)
