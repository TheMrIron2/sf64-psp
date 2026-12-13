#pragma GCC reset_options
#define _PSPTYPES_H_ 1
#include <me-core-mapper/me-core-mapper.h>
#include <me-core-mapper/vme-lib.h>
#include "classify.h"

enum { Words = 106, Ring = 2048, Length = 176, Voices = 24 };
#define STATUS hw(0x440ff000)
#define CONTROL hw(0x440ff008)
#define SYNC() __asm__ volatile("sync" ::: "memory")
#define ticks probe_count
#include "transfer.h"
#include "pipeline.h"

typedef struct {
    u32 ctx[3][Words], end, count, shadow, failure, longest, groups, voices, active, entered, hold;
    u16 setup[Voices][7];
    s16 pcm[Voices][Length];
    s16 output[4][Length+64] __attribute__((aligned(64)));
} Live;

typedef char LiveSize[(sizeof(Live) <= 16384) ? 1 : -1];

static int run_context(Live* live, const u32* ctx) {
    u32 begin = ticks();
    if (STATUS & 0xa00) return 1;
    program(ctx);
    CONTROL = 0x18;
    SYNC();
    for (int i = 0; i < 8192; ++i) {
        u32 status = STATUS;
        if ((status & 0x200) || ticks()-begin > 1000000) break;
        if (!(status & 0x800)) {
            STATUS = 0x88;
            SYNC();
            u32 elapsed = ticks()-begin;
            if (elapsed > live->longest) live->longest = elapsed;
            return STATUS & 0xa00;
        }
    }
    return 1;
}

static int finish_group(Live* live) {
    for (int lane = 0; lane < 4; ++lane) {
        s16* row = live->output[lane];
        for (int i = 0; i < 32; ++i) row[i] = row[32+Length+i] = 0x7373;
        meCoreDcacheWritebackInvalidateRange(row, sizeof(live->output[lane]));
        u32 start = ticks();
        if (transfer(row+32, offset(lane), Length, 0x5a)) return 5;
        u32 elapsed = ticks()-start;
        if (elapsed > live->longest) live->longest = elapsed;
        meCoreDcacheInvalidateRange(row, sizeof(live->output[lane]));
        for (int i = 0; i < 32; ++i)
            if (row[i] != 0x7373 || row[32+Length+i] != 0x7373) return 6;
        if (live->shadow) {
            for (int i = 0; i < Length; ++i)
                if (row[i+32] != (BUF_S16(0x990 + lane*384))[i]) return 7+lane;
        }
    }
    program(NULL);
    if (!live->shadow) {
        for (int lane = 0; lane < 4; ++lane)
            meCoreMemcpy(BUF_S16(0x990 + lane*384), live->output[lane]+32, Length*2);
    }
    u32 hold = ticks()-live->entered;
    if (hold > live->hold) live->hold = hold;
    ++live->groups;
    live->voices += live->count;
    live->count = 0;
    return 0;
}

// Replay from the original accumulators only after a failed timed batch
static void replay(Live* live) {
    s16 input[Length];
    meCoreMemcpy(input, BUF_S16(0x450), sizeof(input));
    for (u32 j = 0; j < live->count; ++j) {
        u16* v = live->setup[j];
        rspa.vol[0] = v[0];
        rspa.vol[1] = v[1];
        rspa.vol_wet = v[2];
        rspa.rate[0] = v[3];
        rspa.rate[1] = v[4];
        rspa.rate_wet = v[5];
        meCoreMemcpy(BUF_S16(0x450), live->pcm[j], sizeof(input));
        aEnvMixerImpl(0x450, Length, 0, 0, 0, v[6] & 2, 0, 0x99b1c9e1, 2, 0);
    }
    meCoreMemcpy(BUF_S16(0x450), input, sizeof(input));
}

static int live_voice(Live* live, const Acmd* list, int i, int end) {
    if (live->failure) return 0;
    if (!live->count) {
        int length = span((const Command*)(list+i), end-i, Length, 2);
        if (length <= 1) return 0;
        live->entered = ticks();
        live->end = i+length;
        if (STATUS & 0xa00) {
            live->failure = 1;
            return 0;
        }
        for (int lane = 0; lane < 4; ++lane)
            scatter(BASE+offset(lane), BUF_S16(0x990 + lane*384), Length);
    }
    unsigned flags = list[i].words.w0 & 2;
    u16 a = rspa.vol[0], b = rspa.vol[1], c = rspa.vol_wet;
    if (a || b || rspa.rate[0] || rspa.rate[1]) ++live->active;
    if (!live->shadow) {
        u16* v = live->setup[live->count];
        v[0] = a;
        v[1] = b;
        v[2] = c;
        v[3] = rspa.rate[0];
        v[4] = rspa.rate[1];
        v[5] = rspa.rate_wet;
        v[6] = flags;
        meCoreMemcpy(live->pcm[live->count], BUF_S16(0x450), Length*2);
    }
    ++live->count;
    scatter(TOP+Dry, BUF_S16(0x450), Length);
    for (int j = 0; j < Length/8; ++j) {
        TOP[Ring+Gain+j] = a;
        TOP[2*Ring+Gain+j] = b;
        TOP[3*Ring+Gain+j] = c;
        a += rspa.rate[0];
        b += rspa.rate[1];
        c += rspa.rate_wet;
    }
    SYNC();
    live->ctx[0][4] = VME_MUX_BACK_STAGING_0 | (flags ? VME_FU_OPCODE_NOT : VME_FU_OPCODE_CLAMP_BACK);
    for (int pass = 0; pass < 3; ++pass) {
        if (run_context(live, live->ctx[pass])) {
            live->failure = 2+pass;
            break;
        }
    }
    if (live->shadow)
        aEnvMixerImpl(0x450, Length, 0, 0, 0, flags, 0, 0x99b1c9e1, 2, 0);
    if (!live->failure && ((u32)(i+1) == live->end || live->count == Voices))
        live->failure = finish_group(live);
    if (live->failure && !live->shadow) replay(live);
    return 1;
}
