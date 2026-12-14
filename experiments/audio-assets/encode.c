#include "experiments/audio-assets/vag.h"
#include <string.h>

void encode(const int16_t* pcm, unsigned length, unsigned loop, VagBlock* blocks, int16_t* decoded) {
    int recent = 0, prior = 0;
    for (unsigned pos = 0; pos < length; pos += 28, ++blocks) {
        unsigned n = length-pos < 28 ? length-pos : 28;
        int64_t best = INT64_MAX;
        for (unsigned filter = 0; filter < 5; ++filter) {
            int a = vag_filter[filter][0], b = vag_filter[filter][1];
            for (int shift = 12; shift >= 0; --shift) {
                VagBlock candidate = {recent, prior, (filter<<4) | (12-shift), 0, {0}};
                int x = recent, y = prior;
                int64_t score = 0;
                for (unsigned i = 0; i < n; ++i) {
                    int target = pcm[pos+i], pred = (x*a+y*b) >> 6;
                    int code = (target - pred + ((1<<shift)>>1)) >> shift;
                    code = code > 7 ? 7 : code < -8 ? -8 : code;
                    y = x;
                    x = vag_clip(pred + code*(1<<shift));
                    int64_t err = x - target;
                    score += err*err * (pos+i == loop || pos+i+1 == length ? 16 : 1);
                    if (score >= best) break;
                    candidate.codes[i/2] |= (code & 15) << ((i&1)*4);
                }
                if (score < best) {
                    *blocks = candidate;
                    best = score;
                }
            }
        }
        vag_read(blocks, 0, decoded+pos, n);
        prior = n > 1 ? decoded[pos+n-2] : recent;
        recent = decoded[pos+n-1];
    }
}

void seek(const VagBlock* blocks, unsigned pos, int16_t* dst, unsigned n) {
    vag_read(blocks+pos/28, pos%28, dst, n);
}
