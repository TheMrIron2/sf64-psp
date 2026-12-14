#include <me-core-mapper/me-core.h>
#include <stdio.h>

PSP_MODULE_INFO("VME Address", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);

enum { N = 176, Ring = 2048, Words = 106, Limit = 32 };
#define STATUS hw(0x440ff000)
#define CONTROL hw(0x440ff008)
#define SYNC() __asm__ volatile("sync" ::: "memory")

#ifdef ENVELOPE
typedef struct {
    u32 serial, voices, length, flags, dma, seed, overlap, order;
} Request;

typedef struct {
    u32 stage, error, voice, scalar, total, classify, build, upload, pcm, gain, config;
    u32 dry, wet, add, extract, restore, longest, guards, mismatches, lane, index;
    u32 expected, actual, status, busy, useful, baseline, ctx[3][Words];
} Result;
#else
typedef struct {
    u32 serial, mode, step, inner, period, format, vector, src, dst, delay, count, bank;
} Request;

typedef struct {
    u32 stage, error, before, first, last, after, prepare, config, execute, extract, guards, missing;
    u32 ctx[Words], values[N], inputs[22];
} Result;
#endif

static struct {
    u32 start, done;
    Request request;
    Result result;
    u32 padding[16];
} shared __attribute__((aligned(64)));
#define box (*(volatile __typeof__(shared)*) ((u32)&shared | 0x40000000))

static inline u32 ticks(void) {
    u32 now;
    __asm__ volatile("mfc0 %0,$9" : "=r"(now) :: "memory");
    return now;
}

#include "transfer.h"

#ifdef ENVELOPE
#include "envelope.h"
#else
static int wait_idle(volatile Result* r, u32 start) {
    u32 status = STATUS;
    u32 first = status;
    for (int i = 0; i < 8192; ++i) {
        if (!(status & 0x800) || (status & 0x200) || ticks() - start > 1000000) break;
        status = STATUS;
    }
    if (!(status & 0xa00)) {
        STATUS = 0x88;
        SYNC();
    }
    u32 end = ticks();
    r->first = first;
    r->last = status;
    r->after = STATUS;
    r->execute = end - start;
    return (status | r->after) & 0xa00;
}

static int gain(u32 vector, u32 j) {
    if (vector == 1) return j & 1 ? -32768 + (int)j / 2 : 32767 - (int)j / 2;
    if (vector == 2) return (u16)(65530 + 17321 * j);
    if (vector == 3) return (u16)(3 - 12001 * j);
    return j;
}

static int probe(volatile Request* q, volatile Result* r) {
    u32 ctx[Words];
    for (int i = 0; i < Words; ++i) ctx[i] = 0;
    volatile u32* top = (volatile u32*) VME_TOP_BUFFERS;
    volatile u32* base = (volatile u32*) VME_BASE_BUFFERS;
    volatile u32* regs = (volatile u32*) VME_DATAPATH_BASE;
    const u32 src = q->src, dst = q->dst;
    const u32 bank = q->bank;
    if (q->mode != 2 || q->step != 1 || q->inner != 1 || q->period != 21 ||
        q->format != 0x20000 || q->vector > 3 || src > Ring-22 || dst > Ring-N-32 ||
        q->delay < 5 || q->delay > 7 || q->count != N-1 || bank > 3) return 1;
    r->stage = 1;
    ctx[0] = VME_FU_OPCODE_MUL_CONST_RSHIFT_0;
    ctx[9] = 1;
    ctx[28] = ctx[29] = ctx[30] = 0x4440;
    ctx[33] = 0x82000000 | src;
    ctx[34] = VME_DEF_STEP | (N - 1);
    ctx[35] = VME_DEF_STEP | 21;
    ctx[37] = 0x20000;
    ctx[39] = VME_DEF_MODE;
    ctx[40] = VME_DEF_STEP | (N - 1);
    ctx[45] = VME_DEF_MODE | (q->delay << 16) | dst;
    ctx[46] = VME_DEF_STEP | (N - 1);
    for (int i = 0; i < Words; ++i) r->ctx[i] = ctx[i];
    r->before = STATUS;
    if (r->before & 0xa00) return 2;
    volatile u32* input = top;
    for (u32 i = 0; i < 4 * Ring; ++i) {
        base[i] = 0x550000 + i;
        top[i] = 0x660000 + i;
    }
    for (u32 i = 0; i < Ring; ++i) input[(src + i) % Ring] = i;
    u32 vector = q->vector;
    u32 begin = ticks();
    for (u32 j = 0; j < 22; ++j) input[(src+j) % Ring] = gain(vector, j);
    SYNC();
    r->prepare = ticks() - begin;
    for (u32 j = 0; j < 22; ++j) {
        r->inputs[j] = input[(src+j) % Ring];
        if (r->inputs[j] != (u32)gain(vector, j)) return 3;
    }
    u32 buffer[N+32] __attribute__((aligned(64)));
    u32* data = buffer + 16;
    for (int i = 0; i < N+32; ++i) buffer[i] = 0x12345678;
    if (bank == 1 || bank == 3) {
        for (int i = 0; i < N; ++i) {
            if (bank == 1) data[i] = i+1;
            else ((s16*)data)[i] = i+1;
        }
        meCoreDcacheWritebackRange(buffer, sizeof(buffer));
        begin = ticks();
        if (transfer(data, dst, N, bank == 1 ? 0x50 : 0x52)) return 7;
        r->extract = ticks() - begin;
        for (u32 i = 0; i < N; ++i) {
            r->values[i] = base[dst+i];
            if (r->values[i] != (i % 22)*8 + i/22 + 1) r->missing++;
        }
        for (u32 i = 0; i < 4*Ring; ++i)
            if (i < dst || i >= dst+N) r->guards += base[i] != 0x550000+i;
        r->stage = 5;
        return r->guards || r->missing ? 8 : 0;
    }
    r->stage = 2;
    begin = ticks();
    CONTROL = 3;
    SYNC();
    for (int i = 0; i < Words; ++i) regs[i] = ctx[i];
    SYNC();
    r->config = ticks() - begin;
    r->stage = 3;
    SYNC();
    begin = ticks();
    CONTROL = 0x18;
    SYNC();
    if (wait_idle(r, begin)) return 4;
    r->stage = 4;
    u32 guards = 0, missing = 0;
    if (bank == 2) {
        meCoreDcacheWritebackInvalidateRange(buffer, sizeof(buffer));
        begin = ticks();
        if (transfer(data, dst, N, 0x58)) return 9;
        meCoreDcacheInvalidateRange(buffer, sizeof(buffer));
    } else {
        begin = ticks();
        for (u32 i = 0; i < N; ++i) data[i] = base[dst+i];
    }
    r->extract = ticks() - begin;
    for (int i = 0; i < 16; ++i) {
        guards += buffer[i] != 0x12345678;
        guards += data[N+i] != 0x12345678;
    }
    for (u32 i = 0; i < N; ++i) {
        r->values[i] = data[i];
        if (base[dst+i] == 0x550000 + dst+i || data[i] == 0x12345678) ++missing;
    }
    for (u32 i = 0; i < 4 * Ring; ++i) {
        u32 j = (i - src) % Ring;
        u32 v = j < 22 ? (u32)gain(vector, j) : j;
        if (i >= Ring || (i - dst) % Ring >= N)
            guards += base[i] != (0x550000 + i);
        guards += top[i] != (i < Ring ? v : 0x660000 + i);
    }
    r->guards = guards;
    r->missing = missing;
    r->stage = 5;
    return guards || missing ? 5 : 0;
}

#endif

void meLibOnProcess(void) {
    if (meCoreGetTableIdFromWitnessWord() != ME_CORE_T2_IMG_TABLE) {
        box.done = ~0u;
        meLibHalt();
        return;
    }
    meLibExceptionHandlerInit(0);
    for (u32 n = 1; n <= Limit; ++n) {
        while (box.start != n) meLibDelayPipeline();
        SYNC();
        if (n == 1) {
            vmeLibEnable();
            vmeLibConfigTransfer(0);
        }
        __asm__ volatile("mtc0 $zero, $9\nmtc0 %0, $11\nsync\nnop\nnop\nnop" :: "r"(~0u) : "memory");
        int error = probe(&box.request, &box.result);
        box.result.error = error;
        SYNC();
        box.done = n;
        SYNC();
        if (error) break;
    }
    meLibHalt();
}

static int save(const char* name, const void* p, int size) {
    int fd = sceIoOpen(name, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) return 0;
    int written = sceIoWrite(fd, p, size);
    sceIoClose(fd);
    return written == size;
}

int main(void) {
    scePowerSetClockFrequency(333, 333, 166);
    int id = meLibDefaultInit();
    u32 meta[] = {id, sceKernelDevkitVersion(), scePowerGetCpuClockFrequencyInt(),
                  scePowerGetBusClockFrequencyInt(), sceKernelGetSystemTimeLow(), sizeof(Request), sizeof(Result)};
    if (!save("host0:/ready.bin", meta, sizeof(meta)) || id != ME_CORE_T2_IMG_TABLE) goto stop;
    for (u32 n = 1; n <= Limit; ++n) {
        Request req;
        char path[64];
        snprintf(path, sizeof(path), "host0:/%08x-%02u.in", (unsigned)meta[4], (unsigned)n);
        for (;;) {
            sceKernelDelayThread(100000);
            int fd = sceIoOpen(path, PSP_O_RDONLY, 0);
            if (fd < 0) continue;
            int bytes = sceIoRead(fd, &req, sizeof(req));
            sceIoClose(fd);
            if (bytes != sizeof(req) || req.serial != n) goto stop;
            break;
        }
        box.request = req;
        box.result = (Result){0};
        SYNC();
        u32 begin = sceKernelGetSystemTimeLow();
        box.start = n;
        SYNC();
        while (box.done != n && sceKernelGetSystemTimeLow() - begin < 250000)
            sceKernelDelayThread(100);
        SYNC();
        Result result = box.result;
        if (box.done != n) result.error = 6;
        snprintf(path, sizeof(path), "host0:/%08x-%02u.out", (unsigned)meta[4], (unsigned)n);
        if (!save(path, &result, sizeof(result)) || result.error) break;
    }
stop:
    sceKernelSleepThread();
    return 0;
}
