#include <me-core-mapper/me-core.h>
#include <stdio.h>

PSP_MODULE_INFO("ME Local Memory Probe", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);

#define SYNC() __asm__ volatile("sync" ::: "memory")
#define ALIGNED __attribute__((aligned(64)))
#define NOINLINE __attribute__((noinline))

enum {
    LINE_WORDS = 16,
    LOCAL_LINES = 512,
    LOCAL_BYTES = LOCAL_LINES * 64,
    CPU_LINES = 8192,
    BURSTS = 12,
    BLOCKS = 12,
    TIMEOUT_US = 250000,
    GUARD = 0x6ab63e95,
    UPDATED = 0x594713cf,
};

typedef struct {
    u32 before[LINE_WORDS];
    u32 data[LOCAL_LINES][LINE_WORDS];
    u32 after[LINE_WORDS];
} Window;

enum { READY = 1, PARAMS_REJECTED, ALIAS_FAILED, VME_UNAVAILABLE, VME_CHANGED_RAM, HALTED, TIMER_UNAVAILABLE };
enum { REGISTER, LOCAL, DDR, STOP };

typedef struct {
    u32 target, lines, late;
} Case;

static const Case cases[] = {
    { REGISTER, 512, 0 },
    { LOCAL, 128, 0 },
    { DDR, 128, 0 },
    { LOCAL, 512, 0 },
    { DDR, 512, 0 },
    { LOCAL, 512, 1 },
    { DDR, 512, 1 },
};
#define CASE_COUNT (sizeof(cases) / sizeof(cases[0]))

typedef struct {
    u32 local, vme, period;
    u32 sequence, active, done, bursts;
    Case test;
    u32 status, witness, sp, localAddress;
    u32 elapsed, lastBurst, overruns, checksum, errors;
} Mailbox;

typedef struct {
    u32 block, test, cpuUs, before, after, meTicks, lastBurst, overruns, wallUs, errors;
} Sample;

static Mailbox shared ALIGNED;
static Window ddr ALIGNED;
static u32 cpuInput[CPU_LINES][LINE_WORDS] ALIGNED;
static Sample samples[BLOCKS * CASE_COUNT];
#define BOX (*(volatile Mailbox*)((u32)&shared | UNCACHED_USER_MASK))

static inline u32 ticks(void) {
    u32 now;
    __asm__ volatile("mfc0 %0, $9" : "=r"(now) :: "memory");
    return now;
}

static inline u32 stack_pointer(void) {
    u32 sp;
    __asm__ volatile("move %0, $sp" : "=r"(sp));
    return sp;
}

static volatile Window* uncached(Window* window) {
    return (volatile Window*)((u32)window | UNCACHED_KERNEL_MASK);
}

static u32 check_window(volatile Window* window, u32 lines) {
    u32 errors = 0;
    for (u32 i = 0; i < LINE_WORDS; i++) {
        errors += window->before[i] != (GUARD ^ i);
        errors += window->after[i] != ~(GUARD ^ i);
    }
    for (u32 i = 0; i < LOCAL_LINES; i++) {
        errors += window->data[i][0] != i + 1;
        errors += window->data[i][1] != (i < lines ? (i + 1) ^ UPDATED : 0);
        for (u32 j = 2; j < LINE_WORDS; j++) {
            errors += window->data[i][j] != ((i + 1) ^ j);
        }
    }
    return errors;
}

static void clear_updates(volatile Window* window, u32 lines) {
    for (u32 i = 0; i < lines; i++) window->data[i][1] = 0;
    SYNC();
}

static u32 check_alias(Window* window) {
    volatile Window* cached = window;
    for (u32 i = 0; i < LINE_WORDS; i++) {
        cached->before[i] = GUARD ^ i;
        cached->after[i] = ~(GUARD ^ i);
    }
    for (u32 i = 0; i < LOCAL_LINES; i++) {
        cached->data[i][0] = i + 1;
        cached->data[i][1] = 0;
        for (u32 j = 2; j < LINE_WORDS; j++) cached->data[i][j] = (i + 1) ^ j;
    }
    meLibDcacheWritebackInvalidateRange((u32)window, sizeof(*window));
    SYNC();

    volatile Window* alias = uncached(window);
    u32 errors = check_window(alias, 0);
    for (u32 i = 0; i < LOCAL_LINES; i++) alias->data[i][1] = (i + 1) ^ UPDATED;
    SYNC();
    meLibDcacheInvalidateRange((u32)window, sizeof(*window));
    errors += check_window(cached, LOCAL_LINES);
    clear_updates(alias, LOCAL_LINES);
    meLibDcacheInvalidateRange((u32)window, sizeof(*window));
    return errors;
}

static NOINLINE u32 memory_burst(volatile Window* window, u32 lines) {
    u32 sum = 0;
    for (u32 i = 0; i < lines; i++) {
        u32 value = window->data[i][0];
        window->data[i][1] = value ^ UPDATED;
        sum += value;
    }
    SYNC();
    return sum;
}

static NOINLINE u32 register_burst(u32 lines) {
    u32 sum = 0;
    for (u32 i = 1; i <= lines; i++) {
        __asm__ volatile("" : "+r"(i));
        sum += i;
    }
    return sum;
}

static NOINLINE void run_case(volatile Window* window, Case test, u32 sequence) {
    u32 period = BOX.period;
    u32 credit = BURSTS * period;
    u32 sum = 0;
    u32 overruns = 0;
    BOX.bursts = 0;
    SYNC();
    u32 start = ticks();
    BOX.active = sequence;
    SYNC();
    u32 due = test.late ? credit : 0;

    for (u32 i = 0; i < BURSTS; i++) {
        while (ticks() - start < due) {}
        BOX.bursts = i + 1;
        sum += window ? memory_burst(window, test.lines) : register_burst(test.lines);
        due += period;
        overruns += ticks() - start > due;
    }
    u32 last = ticks() - start;
    while (ticks() - start < 2 * credit) {}
    BOX.elapsed = ticks() - start;
    BOX.lastBurst = last;
    BOX.overruns = overruns;
    BOX.checksum = sum;
    BOX.errors = window ? check_window(window, test.lines) : 0;
    if (window) clear_updates(window, test.lines);
}

static NOINLINE void serve(Window* local) {
    Window* sharedWindow = (Window*)((u32)&ddr | CACHED_KERNEL_MASK);
    BOX.errors = check_alias(sharedWindow);
    if (local) BOX.errors += check_alias(local);
    if (BOX.errors) {
        BOX.status = ALIAS_FAILED;
        return;
    }
    meLibExceptionHandlerInit(0);
    if (BOX.vme) {
        if ((uintptr_t)meCoreBusClockEnableDMACPrimMux == ME_CORE_BASE_ADDR ||
            (uintptr_t)meCoreBusClockEnableVMECtrl == ME_CORE_BASE_ADDR ||
            (uintptr_t)meCoreMemcpy == ME_CORE_BASE_ADDR ||
            (uintptr_t)meCoreDcacheWritebackInvalidateRange == ME_CORE_BASE_ADDR ||
            (uintptr_t)meCoreDcacheInvalidateRange == ME_CORE_BASE_ADDR) {
            BOX.status = VME_UNAVAILABLE;
            return;
        }
        vmeLibEnable();
        vmeLibConfigTransfer(0);
        vmeLibWipe();
        BOX.errors = check_window(uncached(sharedWindow), 0);
        if (local) BOX.errors += check_window(uncached(local), 0);
        if (BOX.errors) {
            BOX.status = VME_CHANGED_RAM;
            return;
        }
    }
    if (BOX.local) {
        __asm__ volatile("mtc0 $zero, $9\nmtc0 %0, $11\nsync\nnop\nnop\nnop" :: "r"(~0u) : "memory");
        u32 start = ticks();
        for (u32 i = 0; i < 32; i++) meLibDelayPipeline();
        if (ticks() == start) {
            BOX.status = TIMER_UNAVAILABLE;
            return;
        }
    }
    SYNC();
    BOX.status = READY;
    SYNC();

    for (u32 sequence = 1; ; sequence++) {
        while (BOX.sequence != sequence) meLibDelayPipeline();
        SYNC();
        Case test = BOX.test;
        if (test.target == STOP) break;
        volatile Window* window = NULL;
        if (test.target == LOCAL) window = uncached(local);
        if (test.target == DDR) window = uncached(sharedWindow);
        run_case(window, test, sequence);
        SYNC();
        BOX.done = sequence;
        SYNC();
    }
    BOX.status = HALTED;
}

static NOINLINE void serve_local(u32 top) {
    Window local ALIGNED;
    u32 address = (u32)&local;
    BOX.localAddress = address;
    if (address < top - 64 * 1024 || address + sizeof(local) > top) {
        BOX.status = PARAMS_REJECTED;
        return;
    }
    serve(&local);
}

void meLibOnProcess(void) {
    u32 witness = hw(ME_CORE_KERNEL_ADDR | 0x18);
    u32 top = witness == 0x279c637c ? 0x80400000 : 0x80200000;
    u32 sp = stack_pointer();
    BOX.witness = witness;
    BOX.sp = sp;

    if ((witness != 0x279c637c && witness != 0x279c1d44) || sp > top || sp < top - 1024) {
        BOX.status = PARAMS_REJECTED;
    } else if (BOX.local) {
        serve_local(top);
    } else {
        serve(NULL);
    }
    SYNC();
    for (;;) meLibHalt();
}

static NOINLINE u32 cpu_reads(void) {
    volatile const u32 (*data)[LINE_WORDS] = (void*)((u32)cpuInput | UNCACHED_USER_MASK);
    u32 sum = 0;
    for (u32 i = 0; i < CPU_LINES; i++) sum += data[i][0];
    return sum;
}

static int wait_word(volatile const u32* word, u32 expected, u32 start) {
    do {
        if (*word == expected) return 1;
    } while (sceKernelGetSystemTimeLow() - start < TIMEOUT_US);
    return 0;
}

static void sample_case(u32 block, u32 testIndex, u32 sequence, Sample* sample) {
    Case test = cases[testIndex];
    BOX.test = test;
    SYNC();
    u32 start = sceKernelGetSystemTimeLow();
    BOX.sequence = sequence;
    SYNC();
    sample->block = block;
    sample->test = testIndex;
    if (!wait_word(&BOX.active, sequence, start)) {
        sample->errors = 1;
        return;
    }
    sample->before = BOX.bursts;
    u32 cpuStart = sceKernelGetSystemTimeLow();
    u32 sum = cpu_reads();
    sample->cpuUs = sceKernelGetSystemTimeLow() - cpuStart;
    sample->after = BOX.bursts;
    if (!wait_word(&BOX.done, sequence, start)) {
        sample->errors = 2;
        return;
    }
    SYNC();
    sample->wallUs = sceKernelGetSystemTimeLow() - start;
    sample->meTicks = BOX.elapsed;
    sample->lastBurst = BOX.lastBurst;
    sample->overruns = BOX.overruns;
    u32 expected = BURSTS * test.lines * (test.lines + 1) / 2;
    sample->errors = BOX.errors +
        (BOX.checksum != expected || sum != CPU_LINES * (CPU_LINES + 1) / 2) * 4;
}

int main(int argc, char** argv) {
    int cpu = 222;
    int bus = 111;
    u32 local = 1, vme = 0;
    if (argc > 1 && (sscanf(argv[1], "%d,%lu,%lu", &cpu, &local, &vme) != 3 ||
        (cpu != 222 && cpu != 333) || local > 1 || vme > 1)) return 1;
    if (cpu == 333) bus = 166;

    int clockResult = scePowerSetClockFrequency(cpu, cpu, bus);
    int cpuReadback = scePowerGetCpuClockFrequencyInt();
    int busReadback = scePowerGetBusClockFrequencyInt();
    for (u32 i = 0; i < CPU_LINES; i++) cpuInput[i][0] = i + 1;
    sceKernelDcacheWritebackInvalidateRange(cpuInput, sizeof(cpuInput));
    BOX.local = local;
    BOX.vme = vme;
    BOX.period = cpu * 650;
    SYNC();

    int id = clockResult < 0 || cpuReadback != cpu || busReadback != bus ? -99 : meLibDefaultInit();
    u32 start = sceKernelGetSystemTimeLow();
    while (BOX.status == 0 && (id == ME_CORE_IMG_TABLE || id == ME_CORE_T2_IMG_TABLE) &&
           sceKernelGetSystemTimeLow() - start < TIMEOUT_US) sceKernelDelayThread(100);
    SYNC();
    u32 ready = BOX.status;
    u32 bootErrors = BOX.errors;
    u32 count = 0;
    u32 faults = 0;
    if (ready == READY && local) {
        for (u32 block = 0; block < BLOCKS && !faults; block++) {
            for (u32 i = 0; i < CASE_COUNT && !faults; i++) {
                u32 test = block & 1 ? (block + CASE_COUNT - i) % CASE_COUNT : (block + i) % CASE_COUNT;
                sample_case(block, test, count + 1, &samples[count]);
                faults += samples[count++].errors;
            }
        }
    }
    if (ready == READY && !faults) {
        BOX.test.target = STOP;
        SYNC();
        BOX.sequence = count + 1;
        SYNC();
        wait_word(&BOX.status, HALTED, sceKernelGetSystemTimeLow());
    }

    FILE* out = fopen("host0:/me-local.csv", "w");
    if (out) {
        fprintf(out, "# devkit=%08x cpu=%d bus=%d clock=%d mapper=%d witness=%08lx sp=%08lx local=%08lx vme=%lu boot=%lu errors=%lu terminal=%lu\n",
                sceKernelDevkitVersion(), cpuReadback, busReadback, clockResult, id, BOX.witness, BOX.sp,
                BOX.localAddress, vme, ready, bootErrors, BOX.status);
        fprintf(out, "block,target,lines,late,cpu_us,burst_first,burst_last,me_ticks,last_burst_ticks,overruns,wall_us,errors\n");
        for (u32 i = 0; i < count; i++) {
            const Sample* sample = &samples[i];
            Case test = cases[sample->test];
            fprintf(out, "%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu\n",
                    sample->block, test.target, test.lines, test.late, sample->cpuUs, sample->before, sample->after,
                    sample->meTicks, sample->lastBurst, sample->overruns, sample->wallUs, sample->errors);
        }
        fprintf(out, "# complete count=%lu faults=%lu\n", count, faults);
        fclose(out);
    }
    sceKernelSleepThread();
    return 0;
}
