#include "classify.h"
#include "commands.h"
#include "scalar.h"

#include "pipeline.h"

static s16* channel(int lane) {
    return BUF_S16(0x990 + lane*384);
}

static void gains(u32 n, u32 voice) {
    u16 a = 65530 - voice*191, b = 3 + voice*421, c = 0xff00 - voice*256;
    for (u32 j = 0; j < n/8; ++j) {
        TOP[Ring+Gain+j] = a;
        TOP[2*Ring+Gain+j] = b;
        TOP[3*Ring+Gain+j] = c;
        a += 17321;
        b -= 12001;
        c += 9137;
    }
    SYNC();
}

static __attribute__((noinline)) void local_gains(u32 n, u32 voice, u16 local[3][24]) {
    u16 a = 65530 - voice*191, b = 3 + voice*421, c = 0xff00 - voice*256;
    for (u32 j = 0; j < n/8; ++j) {
        local[0][j] = a;
        local[1][j] = b;
        local[2][j] = c;
        a += 17321;
        b -= 12001;
        c += 9137;
    }
}

static int execute(u32* ctx, Result* stats, u32* elapsed, u16 local[3][24], u32 next, u32 n) {
    if (STATUS & 0xa00) return 1;
    u32 begin = ticks();
    program(ctx);
    u32 issued = ticks();
    CONTROL = 0x18;
    SYNC();
    u32 first = STATUS;
    if (local) {
        u32 t = ticks();
        local_gains(n, next, local);
        stats->useful += ticks() - t;
    }
    u32 status = STATUS;
    for (int i = 0; i < 8192 && (status & 0x800); ++i) {
        if ((status & 0x200) || ticks()-issued > 1000000) break;
        status = STATUS;
    }
    if (status & 0xa00) return 1;
    STATUS = 0x88;
    SYNC();
    u32 end = ticks();
    stats->busy += !!(first & 0x800);
    stats->config += issued - begin;
    *elapsed += end - issued;
    if (end-begin > stats->longest) stats->longest = end-begin;
    return STATUS & 0xa00;
}

static int probe(volatile Request* q, volatile Result* r) {
    Result stats;
    u32 n = q->length, voices = q->voices, flags = q->flags, dma = q->dma;
    u32 seed = q->seed, overlap = q->overlap;
    int count = 0, found = 0;
    Command list[sizeof(workload)/sizeof(Command)];
    s16 pcm[24][Max] __attribute__((aligned(64)));
    s16 original[4][Max], expected[4][Max];
    s16 stage[Max+64] __attribute__((aligned(64)));
    s16* samples = stage + 32;
    if (!voices || voices > 24 || n < 16 || n > Max || n%16 || flags > 3 || dma > 1 || overlap > 2)
        return 1;
    for (unsigned i = 0; i < sizeof(workload)/sizeof(Command); ++i) {
        Command cmd = workload[i];
        if (cmd.x >> 24 == 19) {
            ++found;
            cmd.x = 0x13450000 | (n << 8) | flags;
        }
        list[count++] = cmd;
        if ((u32)found == voices) break;
    }
    if ((u32)found != voices || (STATUS & 0xa00)) return 2;
    r->stage = 1;
    for (int i = 0; i < 4*Ring; ++i) {
        BASE[i] = 0x550000+i;
        TOP[i] = 0x660000+i;
    }
    for (u32 i = 0; i < Max+64; ++i) stage[i] = 0x7373;
    for (u32 v = 0; v < voices; ++v) {
        for (u32 i = 0; i < n; ++i)
            pcm[v][i] = i == 0 ? -32768 : i == 1 ? 32767 : (s16)(i*1973 + seed*7919 + v*2377);
    }
    for (int l = 0; l < 4; ++l) {
        for (u32 i = 0; i < Max; ++i)
            channel(l)[i] = original[l][i] = (s16)(i*1931 + l*12827 + seed*4777);
    }
    for (unsigned i = 0; i < sizeof(stats)/4; ++i) ((u32*)&stats)[i] = 0;
    for (u32 v = 0; v < voices; ++v) {
        meCoreMemcpy(BUF_S16(0x450), pcm[v], n*2);
        aEnvSetup1Impl(255-v, 9137, 17321, (u16)-12001, 0, 0, 0, 0);
        aEnvSetup2Impl(65530-v*191, 3+v*421, 0, 0, 0, 0);
        u32 start = ticks();
        aEnvMixerImpl(0x450, n, 0, 0, 0, flags & 2, flags & 1, 0x99b1c9e1, 2, 0);
        stats.scalar += ticks() - start;
    }
    for (int l = 0; l < 4; ++l) {
        for (u32 i = 0; i < Max; ++i) {
            expected[l][i] = channel(l)[i];
            channel(l)[i] = original[l][i];
        }
    }
    u32 begin = ticks();
    if (span(list, count, n, 3) != count) return 3;
    u32 t = ticks();
    stats.classify = t - begin;
    contexts(stats.ctx, n);
    for (int i = 0; i < 2; ++i)
        if (flags & (2 >> i)) stats.ctx[0][4+i] = (VME_MUX_BACK_STAGING_0 + (i << 22)) | VME_FU_OPCODE_NOT;
    stats.build = ticks() - t;
    t = ticks();
    for (int l = 0; l < 4; ++l) scatter(BASE+offset(l), channel(l), n);
    stats.upload = ticks() - t;
    u16 local[3][24];
    u32 excluded = 0;
    for (u32 v = 0; v < voices; ++v) {
        r->voice = v+1;
        r->stage = 2;
        t = ticks();
        meCoreMemcpy(BUF_S16(0x450), pcm[v], n*2);
        excluded += ticks() - t;
        t = ticks();
        if (dma) {
            meCoreMemcpy(samples, BUF_S16(0x450), n*2);
            meCoreDcacheWritebackRange(stage, sizeof(stage));
            if (transfer(samples, 0x8000+Dry, n, 0x52)) return 4;
        } else {
            scatter(TOP+Dry, BUF_S16(0x450), n);
        }
        stats.pcm += ticks() - t;
        t = ticks();
        if (!overlap) {
            gains(n, v);
        } else {
            if (overlap == 1 || !v) {
                u32 s = ticks();
                local_gains(n, v, local);
                stats.baseline += ticks() - s;
            }
            for (u32 j = 0; j < n/8; ++j) {
                TOP[Ring+Gain+j] = local[0][j];
                TOP[2*Ring+Gain+j] = local[1][j];
                TOP[3*Ring+Gain+j] = local[2][j];
            }
            SYNC();
        }
        stats.gain += ticks() - t;
        r->stage = 3;
        if (execute(stats.ctx[0], &stats, &stats.dry, 0, 0, n)) return 5;
        r->stage = 4;
        if (execute(stats.ctx[1], &stats, &stats.wet, 0, 0, n)) return 6;
        r->stage = 5;
        if (execute(stats.ctx[2], &stats, &stats.add, overlap == 2 && v+1 < voices ? local : NULL, v+1, n)) return 7;
    }
    r->stage = 6;
    t = ticks();
    for (int l = 0; l < 4; ++l) {
        meCoreDcacheWritebackInvalidateRange(stage, sizeof(stage));
        if (transfer(samples, offset(l), n, 0x5a)) return 8;
        meCoreDcacheInvalidateRange(stage, sizeof(stage));
        meCoreMemcpy(channel(l), samples, n*2);
        for (int i = 0; i < 32; ++i)
            if (stage[i] != 0x7373 || samples[n+i] != 0x7373) return 9;
    }
    stats.extract = ticks() - t;
    t = ticks();
    program(NULL);
    stats.restore = ticks() - t;
    stats.total = ticks() - begin - excluded;
    for (int l = 0; l < 4; ++l) {
        for (u32 i = 0; i < Max; ++i) {
            if (channel(l)[i] != expected[l][i] && !stats.mismatches++) {
                stats.index = i;
                stats.lane = l;
                stats.expected = expected[l][i];
                stats.actual = channel(l)[i];
            }
        }
        for (u32 i = 0; i < Ring; ++i) {
            int k = l*Ring+i;
            u32 second = l < 2 ? Product : Wet;
            if (i-Dry >= n && i-second >= n) stats.guards += BASE[k] != 0x550000u+k;
            if (l ? i-Gain >= n/8 : i-Dry >= n) stats.guards += TOP[k] != 0x660000u+k;
        }
    }
    stats.guards += rspa.guard_before != DMEM_GUARD_VALUE || rspa.guard_after != DMEM_GUARD_VALUE;
    stats.status = STATUS;
    stats.stage = 7;
    stats.voice = voices;
    for (unsigned i = 0; i < sizeof(stats)/4; ++i) ((volatile u32*)r)[i] = ((u32*)&stats)[i];
    return stats.guards || stats.mismatches ? 10 : 0;
}
