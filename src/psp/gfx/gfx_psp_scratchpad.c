#include "gfx_psp_scratchpad_code.h"
#include <pspkernel.h>
#include <psppower.h>
#include <stdint.h>
#include <string.h>

void PspPlatform_LogLine(const char* line);

#ifndef PSP_SCRATCHPAD_ADDRESS
#define PSP_SCRATCHPAD_ADDRESS ((unsigned char*) 0x00010000)
#define PSP_SCRATCHPAD_UNCACHED ((volatile unsigned*) 0x40010000)
#endif

#define PSP_SCRATCHPAD_SENTINEL_HEAD 0x53435250u
#define PSP_SCRATCHPAD_SENTINEL_TAIL 0x50524353u

const unsigned char* volatile gPspScratchpadTargets[PSP_SCRATCHPAD_COUNT] = PSP_SCRATCHPAD_INITIAL_TARGETS;
static unsigned sImage[PSP_SCRATCHPAD_STORAGE / 4] __attribute__((aligned(64)));
static unsigned char sSlotActive[PSP_SCRATCHPAD_COUNT];
static int sReady, sLocked, sOwner, sInitialized, sInstalled;
static void scratchpad_end(void);

static void scratchpad_originals(void) {
    unsigned i;
    for (i = 0; i < PSP_SCRATCHPAD_COUNT; i++) {
        gPspScratchpadTargets[i] = sScratchpadCode[i].original;
    }
    __sync_synchronize();
}

static int scratchpad_valid(const ScratchpadCode* code) {
    const unsigned* words;
    unsigned i, source, target;

    if (!code->original || !code->bytes || !code->masks || !code->expected) return 0;
    words = (const unsigned*) code->original;
    source = (unsigned) (uintptr_t) code->original;
    target = (unsigned) (uintptr_t) (PSP_SCRATCHPAD_ADDRESS + code->offset);
    for (i = 0; i < code->bytes / 4; i++) {
        unsigned word = words[i], op = word >> 26;
        if ((word & code->masks[i]) != code->expected[i]) return 0;
        if (op == 2 || op == 3) {
            unsigned pc = source + i * 4 + 4;
            unsigned destination = (pc & 0xf0000000u) | ((word & 0x03ffffffu) << 2);
            if (destination >= source && destination < source + code->bytes) return 0;
            if ((pc & 0xf0000000u) != ((target + i * 4 + 4) & 0xf0000000u)) return 0;
        }
    }
    return 1;
}

static void scratchpad_init(void) {
    unsigned i, active = 0;
    unsigned tail = PSP_SCRATCHPAD_TAIL_OFFSET / 4u;

    scratchpad_originals();
    sReady = 0;
    sInstalled = 0;
    memset(sImage, 0xa5, sizeof(sImage));
    memset(sSlotActive, 0, sizeof(sSlotActive));
    sImage[0] = PSP_SCRATCHPAD_SENTINEL_HEAD;
    sImage[1] = PSP_SCRATCHPAD_HASH;
    sImage[tail] = PSP_SCRATCHPAD_SENTINEL_TAIL;
    sImage[tail + 1u] = ~PSP_SCRATCHPAD_HASH;
    for (i = 0; i < PSP_SCRATCHPAD_COUNT; i++) {
        const ScratchpadCode* code = &sScratchpadCode[i];
        if (!code->bytes) continue;
        if (scratchpad_valid(code)) {
            memcpy((unsigned char*) sImage + code->offset, code->original, code->bytes);
            sSlotActive[i] = 1;
            active++;
        }
    }
    if (!active) {
        PspPlatform_LogLine("[gu] scratchpad code inactive, using RAM");
        return;
    }
    sReady = 1;
}

static void scratchpad_begin(void) {
    unsigned i;
    unsigned tail = PSP_SCRATCHPAD_TAIL_OFFSET / 4u;

    if (!sReady) return;
    if (sLocked) {
        if (sceKernelGetThreadId() != sOwner) {
            PspPlatform_LogLine("[gu] concurrent scratchpad render");
            sceKernelExitGame();
        }
        return;
    }
    if (scePowerIsLowBattery() != 0 || scePowerIsSuspendRequired() != 0 || scePowerLock(0) < 0) return;
    sLocked = 1;
    sOwner = sceKernelGetThreadId();
    if (scePowerTick(PSP_POWER_TICK_SUSPEND) < 0) {
        scratchpad_end();
        return;
    }

    // Check head and tail sentinels to repair scratchpad after sleep without full scans
    if (!sInstalled ||
        PSP_SCRATCHPAD_UNCACHED[0] != PSP_SCRATCHPAD_SENTINEL_HEAD ||
        PSP_SCRATCHPAD_UNCACHED[1] != PSP_SCRATCHPAD_HASH ||
        PSP_SCRATCHPAD_UNCACHED[tail] != PSP_SCRATCHPAD_SENTINEL_TAIL ||
        PSP_SCRATCHPAD_UNCACHED[tail + 1u] != ~PSP_SCRATCHPAD_HASH) {
        sceKernelDcacheWritebackInvalidateRange(PSP_SCRATCHPAD_ADDRESS, sizeof(sImage));
        for (i = 0; i < sizeof(sImage) / 4; i++) PSP_SCRATCHPAD_UNCACHED[i] = sImage[i];
        __sync_synchronize();
        sceKernelDcacheWritebackInvalidateRange(PSP_SCRATCHPAD_ADDRESS, sizeof(sImage));
        for (i = 0; i < sizeof(sImage) / 4; i++) {
            if (PSP_SCRATCHPAD_UNCACHED[i] != sImage[i]) {
                sReady = 0;
                PspPlatform_LogLine("[gu] scratchpad write failed, using RAM");
                scratchpad_end();
                return;
            }
        }
        // Establish instruction visibility on first ownership and after every repair
        sceKernelIcacheInvalidateRange(PSP_SCRATCHPAD_ADDRESS, sizeof(sImage));
        sInstalled = 1;
    }
    for (i = 0; i < PSP_SCRATCHPAD_COUNT; i++) {
        if (sSlotActive[i]) {
            gPspScratchpadTargets[i] = PSP_SCRATCHPAD_ADDRESS + sScratchpadCode[i].offset;
        }
    }
    __sync_synchronize();
}

static void scratchpad_end(void) {
    if (!sLocked) return;
    if (sceKernelGetThreadId() != sOwner) {
        PspPlatform_LogLine("[gu] scratchpad release from another thread");
        sceKernelExitGame();
        return;
    }
    // Pending suspend is released only after every dispatch target is back in RAM
    scratchpad_originals();
    sLocked = 0;
    if (scePowerUnlock(0) < 0) {
        sReady = 0;
        PspPlatform_LogLine("[gu] scratchpad power unlock failed");
        sceKernelExitGame();
    }
}

static void scratchpad_shutdown(void) {
    scratchpad_end();
    scratchpad_originals();
    sReady = 0;
}

int __real_PspGfxGuDevice_BeginFrame(int keepList);
int __real_PspGfxGuDevice_Submit(void);
void __real_PspGfxGuDevice_Shutdown(void);

int __wrap_PspGfxGuDevice_BeginFrame(int keepList) {
    int result = __real_PspGfxGuDevice_BeginFrame(keepList);
    if (result) {
        if (!sInitialized) { scratchpad_init(); sInitialized = 1; }
        scratchpad_begin();
    }
    return result;
}

int __wrap_PspGfxGuDevice_Submit(void) {
    scratchpad_end();
    return __real_PspGfxGuDevice_Submit();
}

void __wrap_PspGfxGuDevice_Shutdown(void) {
    scratchpad_shutdown();
    sInitialized = 0;
    __real_PspGfxGuDevice_Shutdown();
}
