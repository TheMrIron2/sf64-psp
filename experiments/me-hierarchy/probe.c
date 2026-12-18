#include <me-core-mapper/me-core.h>
#include <stdio.h>
#include <stdlib.h>

PSP_MODULE_INFO("ME Memory Hierarchy", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);

#define SYNC() __asm__ volatile ("sync" ::: "memory")
#define ALIGNED __attribute__((aligned(64)))
#define NOINLINE __attribute__((noinline, noclone))

enum { WORDS = 8192, LINE = 16, ROUNDS = 8, CASES = 7, ALIASES = 4 };
enum { READY = 1, BAD_MAP, DONE, BAD_DATA };

typedef struct {
    u32 before[LINE], data[WORDS], after[LINE];
} Window;

typedef struct {
    u32 words, alias, round, chase, stream, cold, store, flush;
} Sample;

typedef struct {
    u32 phase, count, sp, witness, address, errors;
    Sample sample[ROUNDS * CASES * ALIASES];
} Mailbox;

static Window sDdr ALIGNED;
static Mailbox sMailbox ALIGNED;
#define BOX (*(volatile Mailbox*)((u32)&sMailbox | UNCACHED_USER_MASK))

static const u32 sSpans[CASES] = { 256, 1024, 2048, 3072, 4096, 6144, WORDS };

static inline u32 ticks(void) {
    u32 now;
    __asm__ volatile ("mfc0 %0, $9" : "=r"(now) :: "memory");
    return now;
}

static NOINLINE u32 chase(const volatile u32* data, u32 count) {
    u32 offset = 0;
    for (u32 i = 0; i < count; i++) offset = data[offset];
    return offset;
}

static NOINLINE u32 stream(const volatile u32* data, u32 words, u32 passes) {
    u32 sum = 0;
    for (u32 pass = 0; pass < passes; pass++) {
#pragma GCC unroll 8
        for (u32 i = 0; i < words; i++) sum += data[i];
    }
    return sum;
}

static NOINLINE void update(volatile u32* data, u32 words) {
    for (u32 i = 1; i < words; i += LINE) data[i] ^= 0x41b67029;
    SYNC();
}

static void prepare(Window* cached, u32 words) {
    u32 lines = words / LINE;
    cached->before[LINE - 1] = 0xa2fe5d76;
    cached->after[0] = 0x5d01a289;
    for (u32 i = 0; i < words; i++) cached->data[i] = 0;
    for (u32 i = 0; i < lines; i++) cached->data[i * LINE] = ((i + 53) % lines) * LINE;
    meLibDcacheWritebackInvalidateRange((u32)cached, sizeof(*cached));
    SYNC();
}

static Sample measure(Window* window, u32 words, u32 alias, u32 round) {
    Window* source = alias & 1 ? (Window*)((u32)window | UNCACHED_KERNEL_MASK) : window;
    volatile u32* data = source->data;
    u32 lines = words / LINE;
    u32 hops = lines * (16384 / lines);
    u32 passes = 65536 / words;
    u32 sum = lines * (lines - 1) / 2 * LINE;
    Sample sample = { words, alias, round, 0, 0, 0, 0, 0 };

    u32 errors = stream(data, words, 1) != sum;
    u32 start = ticks();
    errors += chase(data, hops) != 0;
    sample.chase = ticks() - start;

    start = ticks();
    errors += stream(data, words, passes) != sum * passes;
    sample.stream = ticks() - start;

    meLibDcacheInvalidateRange((u32)window->data, words * sizeof(u32));
    SYNC();
    start = ticks();
    errors += stream(data, words, 1) != sum;
    sample.cold = ticks() - start;

    start = ticks();
    update(data, words);
    sample.store = ticks() - start;
    start = ticks();
    if (!(alias & 1)) meLibDcacheWritebackInvalidateRange((u32)window->data, words * sizeof(u32));
    SYNC();
    sample.flush = ticks() - start;

    volatile Window* raw = (Window*)((u32)window | UNCACHED_KERNEL_MASK);
    for (u32 i = 1; i < words; i += LINE) {
        errors += raw->data[i] != 0x41b67029;
        raw->data[i] = 0;
    }
    errors += raw->before[LINE-1] != 0xa2fe5d76 || raw->after[0] != 0x5d01a289;
    BOX.errors += errors;
    SYNC();
    return sample;
}

static NOINLINE void run(u32 top) {
    Window local ALIGNED;
    Window* ddr = (Window*)((u32)&sDdr | CACHED_KERNEL_MASK);
    u32 address = (u32)&local;
    BOX.address = address;
    if (address < top - 64 * 1024 || address + sizeof(local) > top) {
        BOX.phase = BAD_MAP;
        return;
    }
    meLibExceptionHandlerInit(0);
    __asm__ volatile ("mtc0 $zero, $9\nmtc0 %0, $11\nsync\nnop\nnop\nnop" :: "r"(~0u) : "memory");
    u32 start = ticks();
    for (int i = 0; i < 32; i++) meLibDelayPipeline();
    if (ticks() == start) {
        BOX.phase = BAD_MAP;
        return;
    }
    BOX.phase = READY;
    u32 count = 0;
    for (u32 round = 0; round < ROUNDS; round++) {
        for (u32 i = 0; i < CASES; i++) {
            u32 words = sSpans[(i + round) % CASES];
            prepare(&local, words);
            prepare(ddr, words);
            for (u32 j = 0; j < ALIASES; j++) {
                u32 alias = (round + j) % ALIASES;
                BOX.sample[count++] = measure(alias & 2 ? &local : ddr, words, alias, round);
                if (BOX.errors) break;
            }
            if (BOX.errors) break;
        }
        if (BOX.errors) break;
    }
    BOX.count = count;
    SYNC();
    BOX.phase = BOX.errors ? BAD_DATA : DONE;
}

void meLibOnProcess(void) {
    u32 witness = hw(ME_CORE_KERNEL_ADDR | 0x18);
    u32 top = witness == 0x279c637c ? 0x80400000 : 0x80200000;
    u32 sp;
    __asm__ volatile ("move %0, $sp" : "=r"(sp));
    BOX.sp = sp;
    BOX.witness = witness;
    if ((witness != 0x279c637c && witness != 0x279c1d44) || sp > top || sp < top - 1024) {
        BOX.phase = BAD_MAP;
    } else {
        run(top);
    }
    SYNC();
    for (;;) meLibHalt();
}

int main(int argc, char** argv) {
    int cpu = argc > 1 ? atoi(argv[1]) : 222;
    if (cpu != 222 && cpu != 333) return 1;
    int bus = cpu / 2;
    int clock = scePowerSetClockFrequency(cpu, cpu, bus);
    int readCpu = scePowerGetCpuClockFrequencyInt();
    int readBus = scePowerGetBusClockFrequencyInt();
    int mapper = clock < 0 || readCpu != cpu || readBus != bus ? -99 : meLibDefaultInit();
    u32 start = sceKernelGetSystemTimeLow();
    while ((mapper == ME_CORE_T2_IMG_TABLE || mapper == ME_CORE_IMG_TABLE) &&
           BOX.phase < BAD_MAP && sceKernelGetSystemTimeLow() - start < 3000000) {
        sceKernelDelayThread(5000);
    }
    SYNC();
    FILE* file = fopen("host0:/me-hierarchy.csv", "w");
    if (file) {
        fprintf(file, "# devkit=%08x cpu=%d bus=%d mapper=%d witness=%08lx sp=%08lx arena=%08lx status=%lu errors=%lu\n",
                sceKernelDevkitVersion(), readCpu, readBus, mapper, BOX.witness, BOX.sp, BOX.address, BOX.phase, BOX.errors);
        fprintf(file, "words,alias,round,chase,stream,cold,store,flush\n");
        for (u32 i = 0; i < BOX.count; i++) {
            Sample s = BOX.sample[i];
            fprintf(file, "%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu\n",
                    s.words, s.alias, s.round, s.chase, s.stream, s.cold, s.store, s.flush);
        }
        fprintf(file, "# complete count=%lu\n", BOX.count);
        fclose(file);
    }
    sceKernelSleepThread();
    return 0;
}
