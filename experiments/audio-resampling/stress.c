#ifdef __psp__
static int fir_compare(unsigned flags, unsigned pitch, RESAMPLE_STATE state) {
    static PspAudioMixerState snapshot __attribute__((aligned(64)));
    PspAudioMixerState* live = sRspa;
    RESAMPLE_STATE history;
    for (unsigned i = 0; i < sizeof(snapshot)/4; ++i) ((u32*)&snapshot)[i] = ((u32*)live)[i];
    for (int i = 0; i < 16; ++i) history[i] = state[i];
    sRspa = &snapshot;
    aResampleImpl(flags, pitch, history);
    sRspa = live;
    fir_pair(flags, pitch, state);
    for (unsigned i = 0; i < sizeof(snapshot)/4; ++i)
        if (((u32*)&snapshot)[i] != ((u32*)live)[i]) return 0;
    for (int i = 0; i < 16; ++i)
        if (history[i] != state[i]) return 0;
    return 1;
}

#define FIR_CHECK(x) do { if (!(x)) return -(int)(count+1); } while (0)
#define FIR_CALL(f,p,h) FIR_CHECK(fir_compare(f,p,h))
#else
#include <assert.h>
#define FIR_CHECK(x) assert(x)
#define FIR_CALL(f,p,h) aResampleImpl(f,p,h)
#endif

static uint32_t seed = 8917;

static uint32_t draw(void) {
    seed = seed * 1664525u + 1013904223u;
    return seed;
}

static int fir_stress(void) {
    struct {
        unsigned left;
        RESAMPLE_STATE state;
        unsigned right;
    } h = { 17, {0}, 19 };
    int16_t* x = BUF_S16(0x800);
    unsigned count = 0;
    for (unsigned phase = 0; phase < 64; ++phase) {
        for (int sign = -1; sign <= 1; sign += 2) {
            for (int tap = 0; tap < 4; ++tap) {
                for (int delta = -1; delta <= 1; ++delta) {
                    memset(h.state, 0, sizeof(h.state));
                    h.state[4] = phase << 10;
                    h.state[tap] = sign * 16384 + delta;
                    rspa.in = 0x800;
                    rspa.out = 0x450;
                    rspa.nbytes = 0;
                    FIR_CALL(0, 0, h.state);
                    int product = (sign * 16384 + delta) * resample_table[phase][tap];
                    FIR_CHECK(*BUF_S16(0x450) == (product + 16384) >> 15);
                    ++count;
                }
            }
            for (int j = 0; j < 4; ++j)
                h.state[j] = (resample_table[phase][j] < 0 ? -sign : sign) < 0 ? -32768 : 32767;
            h.state[4] = phase << 10;
            FIR_CALL(0, 0, h.state);
            FIR_CHECK(*BUF_S16(0x450) == (sign < 0 ? -32768 : 32767));
            ++count;
        }
    }

    for (unsigned t = 0; t < 131072; ++t) {
        unsigned flags = t < 65536 ? 0 : t % 23 == 0 ? 1 : t % 5 == 0 ? 2 : t % 7 == 0 ? 4 : 0;
        unsigned pitch = t < 65536 ? t : draw() >> 16;
        if (t < 65536) h.state[4] = (uint16_t)(t * 40503u);
        h.state[6] = 1234;
        h.state[7] = -321;
        rspa.in = 0x800 + (draw() >> 28) * 2;
        rspa.out = t % 4 ? rspa.in + (int)(draw() >> 26)*2 - 32 : 0x450;
        rspa.nbytes = (draw() >> 16) % 529;
        for (int j = -32; j < 560; ++j) x[j] = draw() >> 16;
        FIR_CALL(flags, pitch, h.state);
        FIR_CHECK(h.left == 17 && h.right == 19 && h.state[6] == 1234 && h.state[7] == -321);
        FIR_CHECK(rspa.guard_before == DMEM_GUARD_VALUE && rspa.guard_after == DMEM_GUARD_VALUE);
        ++count;
    }
    return count;
}

#ifdef __psp__
int fir_selftest(void) {
    static PspAudioMixerState test __attribute__((aligned(64)));
    PspAudioMixerState* saved = sRspa;
    sRspa = &test;
    rspa.guard_before = rspa.guard_after = DMEM_GUARD_VALUE;
    int result = fir_stress();
    sRspa = saved;
    return result;
}
#else
int main(void) {
    int count = fir_stress();
    assert(count == 132736);
    printf("%d FIR calls matched with full DMEM and state\n", count);
}
#endif
