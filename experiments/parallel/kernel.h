#include "batch.h"

static inline unsigned bucket(const Key* k) {
    return ((k->identity >> 4) ^ (k->site >> 2) ^ k->view) & (BUCKETS - 1);
}

static inline int find(const Key* k, const Key* prev, Scratch* w, int g) {
    unsigned depth = 0;
    while (g >= 0) {
        if (k->identity == prev[g].identity && k->site == prev[g].site && k->view == prev[g].view) break;
        if (++depth == MAX_CHAIN) return -2;
        g = w->next[g];
    }
    return g;
}

// Check for audio between small groups of records
static __attribute__((noinline)) int prepare(Job* job, Scratch* w, unsigned* mismatch, int media) {
    const Plan* p = &job->plan;
    const Snapshot* a = &job->data[p->bank];
    const Snapshot* b = &job->data[1 - p->bank];
    Result* out = &job->output;
    int i, g, old;
    unsigned h;
    *mismatch = 0;
    for (i = 0; i < BUCKETS; ++i) w->head[i] = -1;
    for (i = (int)p->before - 1; i >= 0; --i) {
        if (media && !(i % POLL) && yield_audio()) return AUDIO_DUE;
        const Key* k = &b->keys[i];
        if (!k->world || (p->invalid[i / 32] & (1u << (i % 32)))) continue;
        h = bucket(k);
        g = find(k, b->keys, w, w->head[h]);
        if (g == -2) return TOO_DENSE;
        if (g < 0) {
            g = i;
            w->next[g] = w->head[h];
            w->head[h] = g;
            w->remaining[g] = -1;
        }
        w->link[i] = w->remaining[g];
        w->remaining[g] = i;
    }
    for (i = 0; i < (int)p->now; ++i) {
        if (media && !(i % POLL) && yield_audio()) return AUDIO_DUE;
        const Key* k = &a->keys[i];
        out->old[i] = -1;
        if (!k->world) continue;
        g = find(k, b->keys, w, w->head[bucket(k)]);
        if (g == -2) return TOO_DENSE;
        if (g < 0) {
            *mismatch = 1;
            continue;
        }
        old = w->remaining[g];
        if (old < 0 || k->flags != b->keys[old].flags || k->axis != b->keys[old].axis ||
            k->period != b->keys[old].period) {
            w->remaining[g] = -2;
            *mismatch = 1;
            continue;
        }
        out->old[i] = old;
        w->group[i] = g;
        w->remaining[g] = w->link[old];
    }
    for (i = 0; i < (int)p->now; ++i) {
        if (media && !(i % POLL) && yield_audio()) return AUDIO_DUE;
        old = out->old[i];
        if (old < 0) continue;
        if (w->remaining[w->group[i]] != -1) {
            out->old[i] = -1;
            *mismatch = 1;
        } else if (!a->keys[i].axis) {
            for (unsigned j = 0; j < 16; ++j) {
                float prev = b->matrices[old].m[j];
                out->matrices[i].m[j] = prev + (a->matrices[i].m[j] - prev) * p->alpha;
            }
        }
    }
    return JOB_OK;
}
