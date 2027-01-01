#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>

enum { PSP_DISPLAY_SETBUF_IMMEDIATE, PSP_DISPLAY_SETBUF_NEXTFRAME, PSP_DISPLAY_PIXEL_FORMAT_565 };
enum { PSP_GU_FRAMEBUFFER_WIDTH = 512, SURFACE = 512 * 272 * 2 };

static int sReady = 1, sFrameActive, sFrameSubmitted;
static unsigned sDrawBufferOffset, sSpareBufferOffset = 3 * SURFACE, sDisplayBufferOffset = SURFACE;
static unsigned sDisplayRequestVi = UINT_MAX;
static unsigned vi = UINT_MAX;
static int waits, sets, stuck, failGet, failSet, failWait, badStride, badFormat;
static void *current, *pending;

static void* sceGeEdramGetAddr(void) { return (void*) (uintptr_t) 0x04000000; }
static void* address(unsigned offset) { return (void*) ((uintptr_t) sceGeEdramGetAddr() + offset); }
static unsigned sceDisplayGetVcount(void) { return vi; }

static int sceDisplayGetFrameBuf(void** surface, int* stride, int* format, int sync) {
    assert(sync == PSP_DISPLAY_SETBUF_IMMEDIATE);
    *surface = current;
    *stride = PSP_GU_FRAMEBUFFER_WIDTH + badStride;
    *format = PSP_DISPLAY_PIXEL_FORMAT_565 + badFormat;
    return -failGet;
}

static int sceDisplaySetFrameBuf(void* surface, int stride, int format, int sync) {
    assert(stride == PSP_GU_FRAMEBUFFER_WIDTH && format == PSP_DISPLAY_PIXEL_FORMAT_565);
    assert(sync == PSP_DISPLAY_SETBUF_NEXTFRAME);
    if (failSet) return -1;
    assert(!pending || pending == surface);
    pending = surface;
    sets++;
    return 0;
}

static int sceDisplayWaitVblankStart(void) {
    if (failWait) return -1;
    vi++;
    waits++;
    if (pending && !stuck) {
        current = pending;
        pending = NULL;
    }
    return 0;
}

#include "queue.h"

static void submit(int success) {
    unsigned draw = sDrawBufferOffset, previous = sDisplayBufferOffset, spare = sSpareBufferOffset;
    assert(draw != previous && previous != spare && spare != draw && draw != 2 * SURFACE);
    assert(address(draw) != current && address(draw) != pending);
    sFrameSubmitted = 1;
    assert(PspGfxGuDevice_Present() == success);
    assert(!sFrameSubmitted && !PspGfxGuDevice_Present());
    assert(sDrawBufferOffset == (success ? spare : draw));
    assert(sSpareBufferOffset == (success ? previous : spare));
    assert(sDisplayBufferOffset == (success ? draw : previous));
    if (success) assert(current == address(previous) && pending == address(draw));
}

int main(void) {
    current = address(SURFACE);
    submit(1);
    assert(waits == 1 && vi == 0 && sets == 1);
    submit(1);
    assert(waits == 2 && sets == 2);
    sceDisplayWaitVblankStart();
    submit(1);
    assert(waits == 3 && sets == 3);

    pending = NULL;
    submit(1);
    assert(waits == 5 && sets == 5);
    stuck = 1;
    submit(0);
    assert(waits == 7 && sets == 6);
    stuck = 0;
    failWait = 1;
    submit(0);
    failWait = 0;
    failGet = 1;
    submit(0);
    failGet = 0;
    badStride = 1;
    submit(0);
    badStride = 0;
    badFormat = 1;
    submit(0);
    badFormat = 0;
    failSet = 1;
    submit(0);
    failSet = 0;
    for (int i = 0; i < 1000; i++) {
        if (i % 3) sceDisplayWaitVblankStart();
        submit(1);
    }
    puts("GU display ownership passed");
}
