#include "experiments/native-bolse/aquas-capture.h"

volatile int gAquasMode;
AquasWake gAquasWake, gAquasDispatch, gAquasWakes[AQ_CAPACITY];
volatile unsigned gAquasWakeCount, gAquasMEWaitCount, gAquasMEWaitUs;
AquasNative gAquasNative;
unsigned gAquasGameDraw;

#ifdef NATIVE_AQUAS_DRAW_PROFILE
#include "experiments/native-bolse/aquas-draw.inc.c"
#endif

typedef struct {
    unsigned wake, tick, signature, at, interval, frontend, submit, overlay, swap, pack;
    unsigned audioWaits, audioWaitUs, native, culled, candidates, compatibility, compatVertices, ge, clipPlan;
    AquasNative detail;
} AquasPresentation;

static AquasPresentation sAquasRows[AQ_CAPACITY];
static unsigned sAquasCount, sAquasLast, sAquasSerial;
static int sAquasSaved;

static void AquasCapture_Begin(void) {
    gAquasNative = (AquasNative) {0};
    gAquasNative.sampled = (gAquasMode == 'z' || gAquasMode == 't') && (++sAquasSerial % 47 == 0);
}

static void AquasCapture_Save(void) {
    FILE* file = fopen("host0:/aquas-wakes.csv", "w");
    unsigned i;
    if (!file) return;
    fputs("wake,vi,tick,simulation,render_only,due,missed,sim_vis,present_vis,vblank_us,game_us,draw_us,controller_us,task_wait_us,prepare_us,audio_update_us,work_us\n", file);
    for (i = 0; i < gAquasWakeCount; i++) {
        const AquasWake* w = &gAquasWakes[i];
        fprintf(file, "%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
                w->id, w->vi, w->tick, w->simulation, w->renderOnly, w->due, w->missed, w->simVIs,
                w->presentVIs, w->vblank, w->game, w->draw, w->controller, w->taskWait, w->prepare,
                w->audio, w->work);
    }
    fclose(file);
    file = fopen("host0:/aquas-presentations.csv", "w");
    if (!file) return;
    fputs("wake,tick,signature,present_us,interval_us,frontend_us,submit_ge_us,overlay_us,swap_us,pack_task_us,me_waits_total,me_wait_us_total,native,culled,candidates,compatibility_leaves,compatibility_vertices,ge_draws,partial_clip_us,sampled,ordered_us,fallback_us,state_us,setup_matrix_us,clip_us,prepare_us,mesh_us,particle_us,texture_us,folded_setups,particle_batches,particles,largest_batch,"
          "folded_us,matrix_us,dynamic_us,material_us,restore_us,reused_setups,fast_setups,fast_matrices\n", file);
    for (i = 0; i < sAquasCount; i++) {
        const AquasPresentation* r = &sAquasRows[i];
        const AquasNative* n = &r->detail;
        fprintf(file, "%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,",
                r->wake, r->tick, r->signature, r->at, r->interval, r->frontend, r->submit, r->overlay, r->swap,
                r->pack, r->audioWaits, r->audioWaitUs, r->native, r->culled, r->candidates, r->compatibility,
                r->compatVertices, r->ge, r->clipPlan, n->sampled, n->ordered, n->fallback, n->state,
                n->setupMatrix, n->clip, n->prepare, n->mesh, n->particle, n->texture,
                n->setups, n->particleDraws, n->particles, n->largestBatch);
        fprintf(file, "%u,%u,%u,%u,%u,%u,%u,%u\n", n->foldedUs, n->matrixUs, n->dynamicUs, n->materialUs,
                n->restoreUs, n->reusedSetups, n->fastSetups, n->fastMatrices);
    }
    fclose(file);
    Bench_SaveImages();
#ifdef NATIVE_AQUAS_DRAW_PROFILE
    if (gAquasMode == 'a') AquasDraw_Save();
#endif
    file = fopen("host0:/aquas-done.txt", "w");
    if (file) {
        fprintf(file, "mode=%c rows=%u wakes=%u\n", gAquasMode, sAquasCount, gAquasWakeCount);
        fclose(file);
    }
}

static void AquasCapture_Row(unsigned at, unsigned frontend, unsigned submit, unsigned overlay, unsigned swap) {
    const WorldStats* s = &gWorldStats;
    if (sAquasSaved || !s->schedule || s->tick < AQ_FIRST) return;
    if (s->tick > AQ_LAST || sAquasCount == AQ_CAPACITY) {
        sAquasSaved = 1;
        AquasCapture_Save();
        return;
    }
    if (scePowerGetCpuClockFrequencyInt() != 333 || PspAudioMode_GetActive() != PSP_AUDIO_ASYNC ||
        !PspAudioMe_IsActive() || gAquasDispatch.simVIs != 3 || gAquasDispatch.presentVIs != 1) {
        sAquasLast = 0;
        return;
    }
    if (sAquasLast) {
        sAquasRows[sAquasCount++] = (AquasPresentation) {
            gAquasDispatch.id, s->tick, s->schedule->signature, at, at - sAquasLast,
            frontend, submit, overlay, swap, s->packUs, gAquasMEWaitCount, gAquasMEWaitUs,
            s->nativeMeshes, s->culled, s->candidates, s->compatibilityLeaves, s->compatibilityVertices,
            gHudCapture.gePrimitives, s->clipPlanUs, gAquasNative
        };
    }
    sAquasLast = at;
}
