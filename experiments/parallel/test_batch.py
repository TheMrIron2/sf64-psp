"""Differential test against the production history matcher."""

from pathlib import Path
import subprocess
import tempfile

source = Path("src/psp/frame_interpolation.c").read_text()
matcher = source[source.index("static u32 psp_frame_interpolation_bucket"):
                 source.index("SPTask* PspFrameInterpolation_PreparePresentation")]
types = source[source.index("typedef struct {"):source.index("static PspFrameInterpolationPool sPools")]
code = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "batch.h"
static int abortAt;
static int yield_audio(void) { return --abortAt == 0; }
#include "kernel.h"

typedef int32_t s32;
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
typedef int16_t s16;
typedef float f32;
typedef int SPTask;
#define PSP_FRAME_INTERPOLATION_MATRIX_CAPACITY LIMIT
#define PSP_FRAME_INTERPOLATION_BUCKETS BUCKETS
""" + types + """
static PspFrameInterpolationPresentation sPresentation;
static s16 sPreviousMatrix[LIMIT];
""" + matcher + r"""
static Job job;
static Scratch scratch;
static PspFrameInterpolationPool pools[2];

int main(void) {
    unsigned mismatch;
    srand(84);
    for (unsigned round = 0; round < 5000; ++round) {
        Plan* plan = &job.plan;
        plan->before = round % 7 ? rand() % (LIMIT+1) : LIMIT;
        plan->now = round % 2 ? plan->before : (unsigned)rand() % (LIMIT+1);
        plan->bank = round & 1;
        plan->alpha = (round % 3) * .5f;
        memset(plan->invalid, 0, sizeof(plan->invalid));
        for (unsigned b = 0; b < 2; ++b) {
            Snapshot* s = &job.data[plan->bank ^ b];
            PspFrameInterpolationPool* pool = pools+b;
            pool->worldEnd = b ? plan->before : plan->now;
            for (unsigned i = 0; i < pool->worldEnd; ++i) {
                unsigned n = (i + (rand()%9 == 0)) % 121;
                Key* k = s->keys+i;
                k->world = pool->world[i] = rand()%12 != 1;
                k->view = pool->view[i] = n%4;
                k->identity = n*16;
                k->site = n*20;
                pool->identity[i] = (void*)(uintptr_t)k->identity;
                pool->drawSite[i] = (void*)(uintptr_t)k->site;
                k->period = pool->wrapPeriod[i] = rand()%15 == 1;
                k->flags = pool->flags[i] = rand()%19 == 1;
                k->axis = pool->wrapAxis[i] = rand()%30 == 1;
                if (rand()%40 == 1) plan->invalid[i/32] |= 1u << (i%32);
                for (int j = 0; j < 16; ++j) s->matrices[i].m[j] = i + b + j;
            }
        }
        memcpy(pools[0].invalidatedPrevious,plan->invalid,sizeof(plan->invalid));
        sPresentation.topologyMismatch = 0;
        psp_frame_interpolation_match_matrices(pools,pools+1);
        abortAt = 5000;
        assert(prepare(&job,&scratch,&mismatch,1) == JOB_OK);
        assert(mismatch == sPresentation.topologyMismatch);
        for (unsigned i = 0; i < plan->now; ++i) {
            int old = job.output.old[i];
            assert(old == sPreviousMatrix[i]);
            if (old < 0 || pools[0].wrapAxis[i]) continue;
            for (int j = 0; j < 16; ++j)
                assert(job.output.matrices[i].m[j] == old+1+j + ((int)i-old-1)*plan->alpha);
        }
        abortAt = 1;
        if (plan->now || plan->before) assert(prepare(&job,&scratch,&mismatch,1) == AUDIO_DUE);
    }
    memset(&job,0,sizeof(job));
    job.plan.before = LIMIT;
    for (unsigned i = 0; i < LIMIT; ++i) {
        job.data[1].keys[i].world = 1;
        job.data[1].keys[i].identity = i*4096;
    }
    assert(prepare(&job,&scratch,&mismatch,0) == TOO_DENSE);
    puts("5000 frame pairs, cancellation and collision limit passed");
}
"""
with tempfile.TemporaryDirectory() as temp:
    exe = str(Path(temp) / "batch")
    subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-no-pie",
                    "-Iexperiments/parallel", "-x", "c", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
