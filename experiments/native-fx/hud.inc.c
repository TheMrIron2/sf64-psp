#include "src/psp/renderer.h"

typedef struct {
    Gfx cmds[1024];
    Mtx matrices[24];
    unsigned visits, consecutive, changed, overflow, generated, us, last;
    int count, slots;
} HudHistory;

static HudHistory history[10];
static unsigned sequence;

void HudCompare(int id, Gfx* start, Mtx* base, unsigned elapsed) {
    HudHistory* h = history + id;
    int n = gMasterDisp - start;
    int slots = gGfxMtx - base;
    int adjacent = h->visits && h->last + 1 == sequence;
    int changed = n != h->count || slots != h->slots;

    h->last = sequence;
    h->visits++;
    h->generated += n;
    h->us += elapsed;
    if (n < 0 || n > 1024 || slots < 0 || slots > 24) {
        h->overflow++;
        h->count = -1;
        return;
    }
    for (int i = 0; i < n; i++) {
        Gfx g = start[i];
        if ((g.words.w0 >> 24) == PSP_RENDERER_DL_OP_MTXF &&
            g.words.w1 >= (u32)base && g.words.w1 < (u32)gGfxMtx) {
            g.words.w1 -= (u32)base;
        }
        changed |= g.words.w0 != h->cmds[i].words.w0 || g.words.w1 != h->cmds[i].words.w1;
        h->cmds[i] = g;
    }
    changed |= __builtin_memcmp(base, h->matrices, slots * sizeof(Mtx)) != 0;
    __builtin_memcpy(h->matrices, base, slots * sizeof(Mtx));
    h->count = n;
    h->slots = slots;
    h->consecutive += adjacent;
    h->changed += adjacent && changed;
}

void HudResults(unsigned i, unsigned* row) {
    HudHistory* h = history + i;
    row[0] = h->visits;
    row[1] = h->consecutive;
    row[2] = h->changed;
    row[3] = h->overflow;
    row[4] = h->generated;
    row[5] = h->us;
}
