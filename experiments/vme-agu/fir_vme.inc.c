// Keep all three passes above the highest resident wet channel
enum { FirProduct = 1024, FirPair = 1280, FirFinal = 1536 };
extern s16 firExample[416];

static void fir_contexts(u32 ctx[3][Words]) {
    const s16 taps[4] = { 3129, 26285, 3398, -33 };
    for (int p = 0; p < 3; ++p) {
        u32* c = ctx[p];
        for (int i = 0; i < Words; ++i) c[i] = 0;
        c[28] = c[29] = c[30] = VME_DEF_MAPPER;
    }
    address(ctx[0]+33, 0, FirProduct, Length+3);
    ctx[2][27] = 0xf0000000;
    for (int l = 0; l < 4; ++l) {
        int base = 39 + l*18, write = base+6;
        ctx[0][l] = VME_FU_OPCODE_MUL_CONST_RSHIFT_0 | 64 | 15;
        ctx[0][9+2*l] = (u32)(s32)taps[l];
        address(ctx[0]+write, 6, FirProduct, Length+3);
        ctx[1][l] = VME_FU_OPCODE_ADD_IBUF_RSHIFT |
            (l < 2 ? VME_MUX_FRONT_BASE_0 | VME_MUX_BACK_BASE_1 : VME_MUX_FRONT_BASE_2 | VME_MUX_BACK_BASE_3);
        address(ctx[1]+base, 0, FirProduct+l, Length);
        address(ctx[1]+write, 6, FirPair, Length);
        ctx[2][l] = VME_FU_OPCODE_ADD_IBUF_RSHIFT | VME_MUX_FRONT_BASE_0 | VME_MUX_BACK_BASE_2;
        ctx[2][4+l] = (VME_MUX_BACK_STAGING_0 + (l << 22)) | VME_FU_OPCODE_CLAMP_BACK;
        ctx[2][16+2*l] = 32767;
        ctx[2][17+2*l] = -32768;
        address(ctx[2]+base, 0, FirPair, Length);
        address(ctx[2]+write, 9, FirFinal, Length);
    }
}

static int fir_measure(u32 ctx[3][Words], volatile unsigned* result) {
    s16 pcm[Length], state[16];
    unsigned marks[7];
    if (!firExample[400]) return 0;
    if (STATUS & 0xa00) return 20;
    for (int l = 0; l < 4; ++l) {
        for (int p = 0; p < 3; ++p) {
            unsigned base = l*Ring + FirProduct + 256*p;
            BASE[base-1] = BASE[base+Length+(p == 0 ? 3 : 0)] = 0x7373;
        }
    }
    SYNC();
    meCoreMemcpy(state, firExample+384, 32);
    unsigned begin = probe_count();
    for (int i = 0; i < 4; ++i) firExample[i] = firExample[401] & 1 ? 0 : state[i];
    for (int i = 0; i < Length+3; ++i) TOP[FirProduct+i] = firExample[i];
    SYNC();
    marks[0] = probe_count();
    for (int p = 0; p < 3; ++p) {
        if (STATUS & 0xa00) return 21+p;
        program(ctx[p]);
        marks[2*p+1] = probe_count();
        if (fir_trigger()) return 21+p;
        marks[2*p+2] = probe_count();
    }
    for (int i = 0; i < Length; ++i) pcm[i] = (s16)BASE[FirFinal+i];
    unsigned copied = probe_count();
    program(NULL);
    unsigned neutral = probe_count();
    meCoreMemcpy(state, firExample+Length, 8);
    state[4] = state[5] = 0;
    meCoreMemcpy(state+8, firExample+Length, 16);
    unsigned end = probe_count();
    result[0] = marks[0]-begin;
    for (int i = 1; i < 7; ++i) result[i] = marks[i]-marks[i-1];
    result[7] = copied-marks[6];
    result[8] = neutral-copied;
    result[9] = end-neutral;
    result[10] = firExample[400];
    for (int l = 0; l < 4; ++l) {
        for (int p = 0; p < 3; ++p) {
            unsigned base = l*Ring + FirProduct + 256*p;
            if (BASE[base-1] != 0x7373 || BASE[base+Length+(p == 0 ? 3 : 0)] != 0x7373) return 24;
        }
    }
    for (int i = 0; i < Length; ++i)
        if (pcm[i] != firExample[192+i]) return 25;
    for (int i = 0; i < 16; ++i)
        if (state[i] != firExample[368+i]) return 26;
    return 0;
}
