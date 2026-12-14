#ifndef SF64_EXPERIMENT_VAG_H
#define SF64_EXPERIMENT_VAG_H
#ifndef TARGET_PSP
#include <stdint.h>
#else
#include "src/psp/audio_mixer.h"
#endif

typedef struct {
    int16_t recent, prior;
    uint8_t header, flags, codes[14];
} VagBlock;

static const signed char vag_filter[5][2] = {{0,0},{60,0},{115,-52},{98,-55},{122,-60}};

static inline int vag_clip(int x) {
    return x > 32767 ? 32767 : x < -32768 ? -32768 : x;
}

// Use clipped feedback with arithmetic truncation as in the PSP software model
static inline int vag_step(int a, int b, int x, int y, int delta) {
    return vag_clip(((a*x + b*y) >> 6) + delta);
}

static void vag_read(const VagBlock* block, unsigned skip, int16_t* dst, unsigned count) {
    while (count) {
        const signed char* f = vag_filter[block->header >> 4];
        int x = block->recent, y = block->prior;
        unsigned shift = 12 - (block->header & 15);
        unsigned n = count+skip < 28 ? count+skip : 28;
        for (unsigned i = 0; i < n; i += 2) {
            unsigned byte = block->codes[i/2];
            int lo = (int)((byte & 15) ^ 8) - 8;
            int hi = (int)((byte >> 4) ^ 8) - 8;
            y = vag_step(f[0], f[1], x, y, lo * (1 << shift));
            x = vag_step(f[0], f[1], y, x, hi * (1 << shift));
            if (i >= skip) *dst++ = y;
            if (i+1 >= skip && i+1 < n) *dst++ = x;
        }
        count -= n-skip;
        skip = 0;
        ++block;
    }
}
#endif
