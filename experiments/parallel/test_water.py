"""Drive the packet producer and bind with delayed and failed acknowledgements."""

from pathlib import Path
import subprocess
import tempfile

bg = Path("src/engine/fox_bg.c").read_text()
bounds = bg[bg.index("static void Background_BoundDynaGrid"):bg.index("static const PspDynaFloorPool* Background_Publish")]
titania = Path("src/psp/gfx/gfx_psp_titania.h").read_text()
floor = Path("src/psp/gfx/gfx_psp_dynafloor.h").read_text()
packet = Path("experiments/parallel/water.inc.c").read_text()
code = r"""
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "batch.h"
#include "src/psp/audio_mode.h"
#include "experiments/frame-pacing/trace.h"
typedef unsigned u32;
typedef uint16_t u16;
typedef int8_t s8;
typedef struct { unsigned a,b; } Gfx;
typedef union {
    struct { short ob[3]; u16 flag; short tc[2]; unsigned char c[4]; } v;
    struct { short ob[3]; u16 flag; short tc[2]; s8 n[3]; unsigned char a; } n;
} Vtx;
enum { GFX_TASK_POOL_COUNT = 2 };
static int gGfxPools[2], *gGfxPool = gGfxPools;
static unsigned clockUs, credit, stop, events, failures, mode = MEDIA_JOB;
volatile int gPaceActive = 1;
volatile Channel parallelFlags;
#undef LINK
#undef BARRIER
#define LINK parallelFlags
#define BARRIER() ((void)0)
unsigned int sceKernelGetSystemTimeLow(void) { return ++clockUs; }
PspAudioMode PspAudioMode_GetActive(void) { return PSP_AUDIO_ASYNC; }
unsigned Pace_ActorOptions(void) { return mode << 16; }
int Parallel_Credit(void) { return credit; }
int Parallel_AudioDue(void) { return stop; }
int sceKernelDcacheInvalidateRange(const void* ptr, unsigned bytes) {
    assert(!((uintptr_t)ptr % 64) && !(bytes % 64));
    return 0;
}
int sceKernelDcacheWritebackRange(const void* ptr, unsigned bytes) {
    return sceKernelDcacheInvalidateRange(ptr,bytes);
}
static void PspGfxBackendGu_SealMeshData(const void* ptr, unsigned bytes) {}
void Pace_Record(unsigned at, unsigned event, unsigned a, unsigned b, unsigned c, unsigned d, unsigned e) {
    if (event == JOB_RESULT) {
        ++events;
        failures += e;
    }
}
""" + titania[titania.index("typedef struct {"):titania.index("typedef struct {\n    PspTitaniaBounds fullRow")] + \
    floor[floor.index("enum {"):floor.index("} PspDynaFloorPool;")+len("} PspDynaFloorPool;")] + bounds + r"""
static PspDynaFloorPool fallback;
static const PspDynaFloorPool* Background_PublishDynaFloor(const Vtx* v, const u16* ord,
                                                          const void* t, const Gfx* d) { return &fallback; }
""" + packet[packet.index("int sceKernelDcacheInvalidateRange"):] + r"""
int main(void) {
    Vtx mesh[289] = {0};
    u16 order[289];
    for (unsigned i=0; i<289; ++i) {
        mesh[i].v.ob[0] = i;
        order[i] = 288-i;
    }
    const PspDynaFloorPool* key = water_dispatch(mesh,order,NULL,NULL);
    unsigned first = LINK.publish;
    assert(first && key == &slots[0].local.pool);
    mesh[288].v.ob[0] = 13;
    clockUs += 10000000;
    assert(Parallel_WaterBind(key) == key && LINK.cancel == first);
    assert(key->vertices[0].x == 288);
    Parallel_GeDone();
    assert(water_dispatch(mesh,order,NULL,NULL) == &fallback);
    assert(LINK.publish == first && slots[0].input.mesh[288].v.ob[0] == 288);
    LINK.done = first+1;
    assert(water_dispatch(mesh,order,NULL,NULL) == &fallback);
    LINK.status = Parallel_Build(0);
    LINK.done = first;
    assert(Parallel_WaterBind(key) == key);
    assert(water_dispatch(mesh,order,NULL,NULL) == &fallback);
    Parallel_GeDone();
    key = water_dispatch(mesh,order,NULL,NULL);
    LINK.status = Parallel_Build(0);
    LINK.done = LINK.publish;
    assert(Parallel_WaterBind(key) == &slots[0].media.pool);
    assert(Parallel_WaterBind(key)->vertices[0].x == 13);
    assert(water_dispatch(mesh,order,NULL,NULL) == &fallback);
    Parallel_GeDone();
    serial = ~0u;
    stop = 1;
    key = water_dispatch(mesh,order,NULL,NULL);
    assert(LINK.publish == 1);
    LINK.status = Parallel_Build(0);
    LINK.done = LINK.publish;
    assert(LINK.status == AUDIO_DUE && Parallel_WaterBind(key) == key);
    Parallel_GeDone();
    stop = 0;
    mode = VERIFY_JOB;
    key = water_dispatch(mesh,order,NULL,NULL);
    LINK.status = Parallel_Build(0);
    LINK.done = LINK.publish;
    slots[0].media.pool.vertices[0].x = 99;
    assert(Parallel_WaterBind(key) == key && failures && events);
    Parallel_GeDone();
    credit = NO_CREDIT;
    assert(water_dispatch(mesh,order,NULL,NULL) == &fallback);
    puts("Water timeout, stale ack, late completion, GE pin, wrap, cancellation and mismatch passed");
}
"""
with tempfile.TemporaryDirectory() as temp:
    exe = str(Path(temp) / "water")
    subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
                    "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-no-pie",
                    "-I.", "-Iexperiments/parallel", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
