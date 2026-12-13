enum { Dry = 256, Product = 512, Wet = 768, Gain = 32, Max = 192 };
#define TOP ((volatile u32*) VME_TOP_BUFFERS)
#define BASE ((volatile u32*) VME_BASE_BUFFERS)
#define REG ((volatile u32*) VME_DATAPATH_BASE)

static void address(u32* desc, u32 delay, u32 offset, u32 n) {
    desc[0] = VME_DEF_MODE | (delay << 16) | offset;
    desc[1] = VME_DEF_STEP | (n-1);
}

static void compact(u32* desc, u32 n) {
    desc[0] = 0x82000000 | Gain;
    desc[1] = VME_DEF_STEP | (n-1);
    desc[2] = VME_DEF_STEP | (n/8-1);
    desc[4] = VME_RING_TOKEN;
}

static void contexts(u32 ctx[3][Words], u32 n) {
    u32* dry = ctx[0];
    u32* wet = ctx[1];
    u32* add = ctx[2];
    for (int p = 0; p < 3; ++p) {
        u32* c = ctx[p];
        for (int i = 0; i < Words; ++i) c[i] = 0;
        c[28] = c[29] = c[30] = VME_DEF_MAPPER;
        if (p == 1) continue;
        c[27] = 0xf0000000;
        for (int i = 0; i < 4; ++i) {
            c[4+i] = (VME_MUX_BACK_STAGING_0 + (i << 22)) | VME_FU_OPCODE_CLAMP_BACK;
            c[16+2*i] = 32767;
            c[17+2*i] = -32768;
        }
    }
    address(dry+33, 0, Dry, n);
    compact(dry+51, n);
    compact(dry+69, n);
    compact(wet+87, n);
    for (int i = 0; i < 2; ++i) {
        u32 k = i*18;
        u32 sum = (VME_MUX_FRONT_BASE_2 + (i << 28)) |
                  (VME_MUX_BACK_BASE_0 + (i << 23)) | VME_FU_OPCODE_ADD_IBUF_RSHIFT;
        dry[i] = (VME_MUX_BACK_TOP_1 + (i << 23)) | VME_FU_OPCODE_MUL_VEC_RSHIFT | 16;
        dry[i+2] = sum;
        address(dry+39+k, 11, Dry, n);
        address(dry+45+k, 9, Dry, n);
        address(dry+75+k, 11, Dry, n);
        address(dry+81+k, 20, Dry, n);
        wet[i] = VME_MUX_FRONT_TOP_3 | (VME_MUX_BACK_BASE_0 + (i << 23)) |
                 VME_FU_OPCODE_MUL_VEC_RSHIFT | 16;
        address(wet+39+k, 0, Dry, n);
        address(wet+45+k, 6, Product, n);
        add[i] = (VME_MUX_BACK_BASE_0 + (i << 23)) | VME_FU_OPCODE_ADD_IBUF_RSHIFT;
        add[i+2] = sum;
        address(add+39+k, 0, Product, n);
        address(add+45+k, 9, Dry, n);
        address(add+75+k, 0, Wet, n);
        address(add+81+k, 9, Wet, n);
    }
}

static void program(const u32* ctx) {
    CONTROL = 3;
    SYNC();
    for (int i = 0; i < Words; ++i) REG[i] = ctx ? ctx[i] : 0;
    SYNC();
}

static void scatter(volatile u32* dst, const s16* src, u32 n) {
    u32 pitch = n/8;
    for (u32 j = 0; j < pitch; ++j) {
        for (u32 k = 0; k < 8; ++k) dst[j+k*pitch] = src[j*8+k];
    }
    SYNC();
}

static u32 offset(int lane) {
    return (2 + (lane & 1))*Ring + (lane >= 2 ? Wet : Dry);
}

