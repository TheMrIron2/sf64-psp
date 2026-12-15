typedef struct {
    s16 input[768], coeff[768], output[256];
    u32 serial, ctx[Words];
} FirProbe;

extern const s16* fir_table(void);

static int fir_dma(void* pointer, u32 offset, u32 dims, u32 size, u32 steps, u32 control) {
    if (STATUS & 0xa00) return 1;
    hw(0x440ff010) = ((u32)pointer & 0x1fffffff) | 0x40000000;
    hw(0x440ff014) = dims;
    hw(0x440ff018) = offset;
    hw(0x440ff020) = 2;
    hw(0x440ff024) = size;
    hw(0x440ff028) = steps;
    CONTROL = control;
    SYNC();
    for (int i = 0; i < 8192; ++i) {
        u32 status = STATUS;
        if (status & 0x800) break;
        if (!(status & 0x200)) {
            STATUS = 0x82;
            SYNC();
            return STATUS & 0xa00;
        }
    }
    return 1;
}

extern unsigned fir_reference(unsigned index, s16* input, s16* out, s16* state, u32* info);

static int fir_trial(FirProbe* p, volatile unsigned* report) {
    s16 input[416], expected[192], ref[16], state[16];
    u32 info[4], mark[8];
    u32 scalar = fir_reference(p->serial++, input, expected, ref, info);
    u32 n = info[0], pitch = info[1], phase = info[2];
    const s16* table = fir_table();
    const u32 unit = pitch == 32768;
    const u32 dst = Ring + (unit ? 512 : 1024);
    if (!n || n > 192 || (n & 7) || (STATUS & 0xa00)) return 31;
    for (int k = 0; k < 4; ++k) {
        u32 j = k*Ring+128;
        TOP[j-1] = TOP[j+n] = 0x7373;
        BASE[j-1] = BASE[j+n] = 0x7373;
    }
    for (int i = 0; i < 256; ++i) p->output[i] = 0x7373;
    BASE[dst-1] = BASE[dst+n] = 0x7373;
    SYNC();
    mark[0] = probe_count();
    for (int i = 0; i < Words; ++i) p->ctx[i] = graph[unit][i];
    for (int k = 0; k < 4; ++k) {
        address(p->ctx+33+18*k, 0, 128, n);
        if (unit) p->ctx[9+2*k] = table[4*(phase>>10)+k];
        else address(p->ctx+39+18*k, 0, 128, n);
    }
    address(p->ctx+63, 12, dst-Ring, n);
    mark[1] = probe_count();
    if (unit) {
        for (u32 j = 0; j < n+3; ++j) p->input[j] = input[j];
        meCoreDcacheWritebackInvalidateRange(p->input, ((2*n+6+63)&~63u));
    } else {
        for (u32 j = 0, pos = phase; j < n; ++j, pos += pitch*2) {
            const s16* c = table + 4*((pos >> 10)&63);
            for (int k = 0; k < 4; ++k) {
                p->input[4*j+k] = input[(pos >> 16)+k];
                p->coeff[4*j+k] = c[k];
            }
        }
        meCoreDcacheWritebackInvalidateRange(p->input, n*8);
        meCoreDcacheWritebackInvalidateRange(p->coeff, n*8);
    }
    mark[2] = probe_count();
    if (unit) {
        if (fir_dma(p->input, 0x8080, 0x30000 | (n-1), n-1, 0x08000001, 0x52)) return 32;
    } else {
        if (fir_dma(p->input, 0x8080, 4*n-1, 3, 0x10800, 0x52)) return 33;
        if (fir_dma(p->coeff, 128, 4*n-1, 3, 0x10800, 0x52)) return 34;
    }
    mark[3] = probe_count();
    if (STATUS & 0xa00) return 35;
    program(p->ctx);
    mark[4] = probe_count();
    if (fir_trigger()) return 36;
    mark[5] = probe_count();
    meCoreDcacheWritebackInvalidateRange(p->output, sizeof(p->output));
    if (fir_dma(p->output+32, dst, n-1, 0, 0, 0x5a)) return 37;
    meCoreDcacheInvalidateRange(p->output, sizeof(p->output));
    mark[6] = probe_count();
    program(NULL);
    mark[7] = probe_count();
    u32 pos = phase + pitch*2*n, step = pos >> 16, r = step & 7;
    for (int i = 0; i < 4; ++i) state[i] = input[step+i];
    state[4] = pos;
    state[5] = r ? -8-r : 0;
    for (int i = 0; i < 8; ++i) state[i+8] = input[step-r+i];
    u32 end = probe_count();
    report[0] = pitch | (phase << 16);
    report[1] = n | info[3] << 16;
    report[2] = scalar;
    for (int i = 0; i < 7; ++i) report[i+3] = mark[i+1]-mark[i];
    report[10] = end-mark[7];
    report[11] = end-mark[0];
    report[12] = report[13] = report[14] = 0;
    for (int k = 0; k < 4; ++k) {
        u32 j = k*Ring+128;
        if (TOP[j-1] != 0x7373 || TOP[j+n] != 0x7373) return 38;
        if (BASE[j-1] != 0x7373 || BASE[j+n] != 0x7373) return 39;
    }
    if (BASE[dst-1] != 0x7373 || BASE[dst+n] != 0x7373) return 40;
    for (int i = 0; i < 256; ++i)
        if ((i < 32 || i >= 32+n) && p->output[i] != 0x7373) return 41;
    for (int i = 0; i < n; ++i) {
        if (p->output[32+i] != expected[i]) {
            report[12] = i+1;
            report[13] = expected[i];
            report[14] = p->output[32+i];
            return 42;
        }
    }
    for (int i = 0; i < 16; ++i)
        if (i != 6 && i != 7 && state[i] != ref[i]) return 43;
    return 0;
}
