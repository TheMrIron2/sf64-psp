s16 firExample[416] __attribute__((aligned(64)));
static struct {
    unsigned arm, rows[4][4], overlap, pad[14];
} fir __attribute__((aligned(64)));
#define firArm fir.arm

void fir_begin(unsigned arm) {
    firArm = arm;
    firExample[400] = 0;
    fir.overlap = 0;
    if (arm == 2) memset(fir.rows, 0, sizeof(fir.rows));
}

void fir_report(volatile unsigned* dst) {
    dst[27] = fir.overlap;
    for (unsigned i = 0; i < 16; ++i) dst[i] = fir.rows[i/4][i%4];
}

static inline unsigned fir_ticks(void) {
    unsigned t;
    __asm__ volatile("mfc0 %0, $9" : "=r"(t) :: "memory");
    return t;
}

static void fir_check(uint8_t flags, uint16_t pitch, s16* state) {
    unsigned phase = (flags & A_INIT) ? 0 : (u16)state[4];
    unsigned kind = phase || ROUND_UP_16(rspa.nbytes) != 352 ? 3 :
                    pitch == 0x8000 ? 0 : pitch == 0x4000 ? 1 : pitch == 0x5800 ? 2 : 3;
    unsigned* row = fir.rows[kind];
    s16 saved[16], history[16], pcm[176], before[176];
    s16* input = BUF_S16(rspa.in);
    s16* output = BUF_S16(rspa.out);
    unsigned start;
    ++row[0];
    int capture = kind == 0 && !(flags & 2) && !firExample[400];
    if (kind < 3) {
        if (capture) {
            memcpy(firExample+384, state, 32);
            firExample[401] = flags;
            memcpy(firExample+4, input, 180*sizeof(s16));
        }
        if (input-4 < output+176 && output < input+180) ++fir.overlap;
        memcpy(history, state, sizeof(history));
        memcpy(saved, input - 8, sizeof(saved));
        memcpy(before, output, sizeof(before));
        start = fir_ticks();
        fixed_resample(flags, pitch, history);
        row[2] += fir_ticks() - start;
        memcpy(pcm, output, sizeof(pcm));
        memcpy(input - 8, saved, sizeof(saved));
        memcpy(output, before, sizeof(before));
    }
    start = fir_ticks();
    aResampleImpl(flags, pitch, state);
    row[1] += fir_ticks() - start;
    if (capture) {
        memcpy(firExample+192, output, sizeof(pcm));
        memcpy(firExample+368, state, 32);
        firExample[400] = 1;
    }
    if (kind < 3) {
        for (int k = 0; k < 176; ++k) if (pcm[k] != output[k]) ++row[3];
        for (int k = 0; k < 16; ++k) if (history[k] != state[k]) ++row[3];
    }
}

// Include both clipping directions and exact half products on the first check
void fir_edges(void) {
    const s16 edge[] = {32767,32767,32767,-32768,-32768,-32768,32767,0,
                        -16384,16384,-1,1,-16385,16383,16385,-16383};
    for (int i = 0; i < 184; ++i) firExample[i] = edge[i%16];
    for (int i = 0; i < 176; ++i) firExample[192+i] = fir_sample(firExample+i, 0);
    for (int i = 0; i < 16; ++i) firExample[384+i] = firExample[368+i] = 0;
    for (int i = 0; i < 4; ++i) {
        firExample[384+i] = firExample[i];
        firExample[368+i] = firExample[176+i];
    }
    for (int i = 0; i < 8; ++i) firExample[376+i] = firExample[176+i];
    firExample[400] = 2;
    firExample[401] = 0;
}
