// Compact gain streams and resident dry and wet channels on the PSP ME
// Register layouts follow mcidclan VME research as documented in docs VME

enum { Words = 106, Ring = 2048, Length = 176, Voices = 24 };
#define STATUS hw(0x440ff000)
#define CONTROL hw(0x440ff008)
#define SYNC() __asm__ volatile("sync" ::: "memory")

// Only accept scratch traffic below the first dry channel
static int envelope_scratch(unsigned addr, unsigned bytes) {
    return addr >= 0x450 && addr < 0x990 && bytes <= 0x990 - addr;
}

static int envelope_independent(Acmd cmd, unsigned* in, unsigned* out, unsigned* size) {
    unsigned a = cmd.words.w0 & 65535, b = cmd.words.w1 >> 16, c = cmd.words.w1 & 65535;
    unsigned f = cmd.words.w0 >> 16 & 255, n = (*size + 31) & ~31u;
    switch (cmd.words.w0 >> 24) {
        case A_SETBUFF:
            *in = a;
            *out = b;
            *size = c;
            return 1;
        case A_ADPCM:
            return n && envelope_scratch(*in, n / 32 * (f & 4 ? 5 : 9)) && envelope_scratch(*out, n + 32);
        case A_RESAMPLE:
            return !(f & 2) && n && envelope_scratch(*in - 24, 2*n + 56) && envelope_scratch(*out, n);
        case A_CLEARBUFF:
            return !b && envelope_scratch(a, (c+15) & ~15u);
        case A_DMEMMOVE:
            return envelope_scratch(a, (c+15) & ~15u) && envelope_scratch(b, (c+15) & ~15u);
        case A_INTERL:
            return a && envelope_scratch(b, 4*((a+7) & ~7u)) && envelope_scratch(c, 2*((a+7) & ~7u));
        case A_LOADBUFF:
            return envelope_scratch(a, 16*f);
        case A_SPNOOP: case A_LOADADPCM: case A_SETLOOP: case A_ENVSETUP1: case A_ENVSETUP2:
            return 1;
        default:
            return 0;
    }
}

static int envelope_compatible(Acmd cmd, unsigned length, unsigned allowed) {
    return cmd.words.w1 == 0x99b1c9e1 && (cmd.words.w0 & ~allowed) == (0x13450000 | (length << 8));
}

// Return the span ending immediately after the final compatible voice
static int envelope_span(const Acmd* list, int count, unsigned length, unsigned allowed) {
    unsigned in = 0, out = 0, size = 0;
    int end = 0;
    for (int i = 0; i < count; ++i) {
        Acmd cmd = list[i];
        if (cmd.words.w0 >> 24 == A_ENVMIXER) {
            if (!envelope_compatible(cmd, length, allowed)) break;
            end = i+1;
        } else if (!envelope_independent(cmd, &in, &out, &size)) break;
    }
    return end;
}

enum { Dry = 256, Wet = 768, Gain = 32 };
#define TOP ((volatile u32*) VME_TOP_BUFFERS)
#define BASE ((volatile u32*) VME_BASE_BUFFERS)
#define REG ((volatile u32*) VME_DATAPATH_BASE)

static void address(u32* desc, u32 delay, u32 offset, u32 n) {
    desc[0] = VME_DEF_MODE | (delay << 16) | offset;
    desc[1] = VME_DEF_STEP | (n-1);
}

// Read one gain per group and cycle across the eight sample positions
static void compact(u32* desc, u32 n) {
    desc[0] = 0x82000000 | Gain;
    desc[1] = VME_DEF_STEP | (n-1);
    desc[2] = VME_DEF_STEP | (n/8-1);
    desc[4] = VME_RING_TOKEN;
}

// Feed the two wet products directly into the saturated channel sums
static void wet_context(u32* wet) {
    for (int j = 0; j < Words; ++j) wet[j] = 0;
    wet[27] = 0x30000000;
    wet[28] = wet[29] = wet[30] = VME_DEF_MAPPER;
    compact(wet+87, Length);
    for (int i = 0; i < 2; ++i) {
        u32 k = i*18;
        wet[i] = VME_MUX_FRONT_TOP_3 | (VME_MUX_BACK_BASE_0 + (i << 23)) |
                 VME_FU_OPCODE_MUL_VEC_RSHIFT | 16;
        wet[i+2] = (VME_MUX_FRONT_BASE_2 + (i << 28)) |
                   (VME_MUX_BACK_STAGING_0 + (i << 22)) | VME_FU_OPCODE_ADD_IBUF_RSHIFT;
        wet[i+6] = (VME_MUX_BACK_STAGING_2 + (i << 22)) | VME_FU_OPCODE_CLAMP_BACK;
        wet[20+2*i] = 32767;
        wet[21+2*i] = -32768;
        address(wet+39+k, 0, Dry, Length);
        address(wet+75+k, 3, Wet, Length);
        address(wet+81+k, 12, Wet, Length);
    }
}

// Change every differing word including readers and writers being disabled
static void wet_update(const u32* ctx) {
    CONTROL = 3;
    SYNC();
    static const unsigned char changed[] = {
        0,1,2,3,4,5,16,17,18,19,27,33,34,39,45,46,51,52,53,55,57,63,64,
        69,70,71,73,75,81,87,88,89,91,93,99
    };
#pragma GCC unroll 35
    for (unsigned j = 0; j < sizeof(changed); ++j) REG[changed[j]] = ctx[changed[j]];
    SYNC();
}

static void envelope_contexts(u32 ctx[2][Words], u32 n) {
    u32* dry = ctx[0];
    wet_context(ctx[1]);
    for (int i = 0; i < Words; ++i) dry[i] = 0;
    dry[28] = dry[29] = dry[30] = VME_DEF_MAPPER;
    dry[27] = 0xf0000000;
    for (int i = 0; i < 4; ++i) {
        dry[4+i] = (VME_MUX_BACK_STAGING_0 + (i << 22)) | VME_FU_OPCODE_CLAMP_BACK;
        dry[16+2*i] = 32767;
        dry[17+2*i] = -32768;
    }
    address(dry+33, 0, Dry, n);
    compact(dry+51, n);
    compact(dry+69, n);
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
    }
}

static void program(const u32* ctx) {
    CONTROL = 3;
    SYNC();
    for (int i = 0; i < Words; ++i) REG[i] = ctx ? ctx[i] : 0;
    SYNC();
}

// Store sample eight times j plus k at j plus k times the group count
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


static int transfer(void* local, u32 offset, u32 n, u32 ctrl) {
    if (STATUS & 0xa00) return 1;
    hw(0x440ff010) = ((u32)local & 0x1fffffff) | 0x40000000;
    hw(0x440ff014) = (n - 1) << 16;
    hw(0x440ff018) = offset;
    hw(0x440ff020) = (ctrl & 2) ? 2 : 4;
    hw(0x440ff024) = 7;
    hw(0x440ff028) = 0x10000 | (n / 8);
    CONTROL = ctrl;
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

struct PspAudioEnvelope {
    u32 ctx[2][Words], end, count, failure;
#if PSP_AUDIO_ME_MIST
    int active;
    int checked;
#endif
    u16 setup[Voices][7];
    s16 pcm[Voices][Length];
    s16 output[4][Length+64] __attribute__((aligned(64)));
};

static int run_context(const u32* ctx, int delta) {
    if (STATUS & 0xa00) return 1;
    if (delta) wet_update(ctx); else program(ctx);
    CONTROL = 0x18;
    SYNC();
    for (int i = 0; i < 8192; ++i) {
        u32 status = STATUS;
        if (status & 0x200) break;
        if (!(status & 0x800)) {
            STATUS = 0x88;
            SYNC();
            return STATUS & 0xa00;
        }
    }
    return 1;
}

static int envelope_mapper_ready(void) {
    return meCoreSystemTable != NULL &&
           (uintptr_t) meCoreBusClockEnableDMACPrimMux != ME_CORE_BASE_ADDR &&
           (uintptr_t) meCoreBusClockEnableVMECtrl != ME_CORE_BASE_ADDR &&
#if PSP_AUDIO_ME_MIST
           (uintptr_t) meCoreBusClockDisableDMACPrimMux != ME_CORE_BASE_ADDR &&
           (uintptr_t) meCoreBusClockDisableVMECtrl != ME_CORE_BASE_ADDR &&
#endif
           (uintptr_t) meCoreMemcpy != ME_CORE_BASE_ADDR &&
           (uintptr_t) meCoreDcacheWritebackInvalidateRange != ME_CORE_BASE_ADDR &&
           (uintptr_t) meCoreDcacheInvalidateRange != ME_CORE_BASE_ADDR;
}

static void replay(PspAudioEnvelope* env, s16* pcm);

#if PSP_AUDIO_ME_MIST
static int envelope_start(PspAudioEnvelope* env) {
    if (!envelope_mapper_ready()) return 0;

    vmeLibEnable();
    env->active = 1;
    if (STATUS & 0xa00) return 0;

    vmeLibConfigTransfer(0);
    envelope_contexts(env->ctx, Length);
    return 1;
}

static int envelope_check(PspAudioEnvelope* env, s16* pcm, const s16* channels) {
    int changed = 0;

    for (int lane = 0; lane < 4; ++lane)
        for (int i = 0; i < Length; ++i)
            changed |= channels[lane*192+i] != env->output[lane][32+i];

    // keep the scalar result while checking the dsp output
    replay(env, pcm);
    for (int lane = 0; lane < 4; ++lane)
        for (int i = 0; i < Length; ++i)
            if (channels[lane*192+i] != env->output[lane][32+i]) return 7;

    env->checked = changed;
    return 0;
}
#endif

static int finish_group(PspAudioEnvelope* env, s16* pcm, s16* channels) {
    int result = 0;
    for (int lane = 0; lane < 4; ++lane) {
        s16* row = env->output[lane];
        for (int i = 0; i < 32; ++i) row[i] = row[32+Length+i] = 0x7373;
        meCoreDcacheWritebackInvalidateRange(row, sizeof(env->output[lane]));
        if (transfer(row+32, offset(lane), Length, 0x5a)) return 5;
        meCoreDcacheInvalidateRange(row, sizeof(env->output[lane]));
        for (int i = 0; i < 32; ++i)
            if (row[i] != 0x7373 || row[32+Length+i] != 0x7373) return 6;
    }
    program(NULL);
#if PSP_AUDIO_ME_MIST
    if (!env->checked) {
        result = envelope_check(env, pcm, channels);
    } else
#else
    (void) pcm;
#endif
    {
        // publish only after all four guarded transfers have finished
        for (int lane = 0; lane < 4; ++lane)
            meCoreMemcpy(channels + lane*192, env->output[lane]+32, Length*2);
    }
    env->count = 0;
    return result;
}

static void replay(PspAudioEnvelope* env, s16* pcm) {
    s16 input[Length];
    meCoreMemcpy(input, pcm, sizeof(input));
    for (u32 j = 0; j < env->count; ++j) {
        u16* v = env->setup[j];
        aEnvSetup1Impl(v[2] >> 8, v[5], v[3], v[4], 0, 0, 0, 0);
        aEnvSetup2Impl(v[0], v[1], 0, 0, 0, 0);
        meCoreMemcpy(pcm, env->pcm[j], sizeof(input));
        aEnvMixerImpl(0x450, Length, 0, 0, 0, v[6] & 2, 0, 0x99b1c9e1, 2, 0);
    }
    meCoreMemcpy(pcm, input, sizeof(input));
}

int PspAudioEnvelope_Mix(PspAudioEnvelope* env, const Acmd* list, int i, int end,
                         s16* pcm, s16* channels, const u16* vol, const u16* rate, u16 wet, u16 wetRate) {
    if (env->failure) return 0;
    if (!env->count) {
        int length = envelope_span(list+i, end-i, Length, 2);
        if (length <= 1) return 0;
#if PSP_AUDIO_ME_MIST
        if (!env->active && !envelope_start(env)) {
            env->failure = 1;
            return 0;
        }
#endif
        env->end = i+length;
        if (STATUS & 0xa00) {
            env->failure = 1;
            return 0;
        }
        for (int lane = 0; lane < 4; ++lane)
            scatter(BASE+offset(lane), channels + lane*192, Length);
    }
    unsigned flags = list[i].words.w0 & 2;
    u16 a = vol[0], b = vol[1], c = wet;
    u16* v = env->setup[env->count];
    v[0] = a;
    v[1] = b;
    v[2] = c;
    v[3] = rate[0];
    v[4] = rate[1];
    v[5] = wetRate;
    v[6] = flags;
    meCoreMemcpy(env->pcm[env->count], pcm, Length*2);
    ++env->count;
    scatter(TOP+Dry, pcm, Length);
    for (int j = 0; j < Length/8; ++j) {
        TOP[Ring+Gain+j] = a;
        TOP[2*Ring+Gain+j] = b;
        TOP[3*Ring+Gain+j] = c;
        a += rate[0];
        b += rate[1];
        c += wetRate;
    }
    SYNC();
    env->ctx[0][4] = VME_MUX_BACK_STAGING_0 | (flags ? VME_FU_OPCODE_NOT : VME_FU_OPCODE_CLAMP_BACK);
    // Reload every word at group entry and patch only between completed passes
    for (int pass = 0; pass < 2; ++pass) {
        if (run_context(env->ctx[pass], env->count > 1 || pass)) {
            env->failure = 2+pass;
            break;
        }
    }
    if (!env->failure && ((u32)(i+1) == env->end || env->count == Voices))
        env->failure = finish_group(env, pcm, channels);
    // A failed batch still owns its original accumulators in DMEM
    if (env->failure && env->count) replay(env, pcm);
    return 1;
}

#undef STATUS
#undef CONTROL
#undef SYNC
#undef BASE
#undef TOP
#undef REG
