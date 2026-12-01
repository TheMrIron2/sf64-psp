#include <assert.h>
#include <stddef.h>

enum { PSP_DISPLAY_SETBUF_IMMEDIATE, PSP_DISPLAY_SETBUF_NEXTFRAME, PSP_DISPLAY_PIXEL_FORMAT_565 };
enum { PSP_GU_FRAMEBUFFER_WIDTH = 512 };
#define PACE_EVENT(event, a, b, c, d, e) ((void) 0)

static unsigned sDrawBufferOffset;
static unsigned sVi;
static int sWaits, sQueueCalls, sLatchOnWait;
static void* sCurrent;
static void* const sFirst = (void*) 0x04000000;
static void* const sSecond = (void*) 0x04044000;

static void* sceGeEdramGetAddr(void) { return sFirst; }
static unsigned sceDisplayGetVcount(void) { return sVi; }

static int sceDisplayGetFrameBuf(void** current, int* stride, int* format, int sync) {
    (void) stride;
    (void) format;
    assert(sync == PSP_DISPLAY_SETBUF_IMMEDIATE);
    *current = sCurrent;
    return 0;
}

static int sceDisplaySetFrameBuf(void* buffer, int stride, int format, int sync) {
    assert(buffer == sSecond);
    assert(stride == PSP_GU_FRAMEBUFFER_WIDTH && format == PSP_DISPLAY_PIXEL_FORMAT_565);
    assert(sync == PSP_DISPLAY_SETBUF_NEXTFRAME);
    sQueueCalls++;
    return 0;
}

static int sceDisplayWaitVblankStart(void) {
    sVi++;
    if (++sWaits == sLatchOnWait) sCurrent = sSecond;
    return 0;
}

#include "vsync.inc.c"

static void setup(void* current, unsigned drawOffset, int latchOnWait) {
    sPacePendingBuffer = sSecond;
    sPaceRequestVi = sVi = 100;
    sCurrent = current;
    sDrawBufferOffset = drawOffset;
    sLatchOnWait = latchOnWait;
    sWaits = sQueueCalls = 0;
}

int main(void) {
    assert(Pace_AcquireDrawBuffer() && sWaits == 0);

    setup(sSecond, 0, 0);
    assert(Pace_AcquireDrawBuffer() && sWaits == 1);

    setup(sSecond, 0, 0);
    sVi++;
    assert(Pace_AcquireDrawBuffer() && sWaits == 0);

    setup(sFirst, 0, 1);
    assert(Pace_AcquireDrawBuffer() && sWaits == 1 && sQueueCalls == 0);

    setup(sFirst, 0, 2);
    assert(Pace_AcquireDrawBuffer() && sWaits == 2 && sQueueCalls == 1);

    setup(sFirst, 0, 0);
    assert(!Pace_AcquireDrawBuffer() && sWaits == 2 && sPacePendingBuffer == sSecond);

    setup(sSecond, 0x44000, 0);
    sVi++;
    assert(!Pace_AcquireDrawBuffer() && sPacePendingBuffer == sSecond);
}
