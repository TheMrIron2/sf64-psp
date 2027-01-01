"""Compare the actual light helpers with host trigonometry."""
from pathlib import Path
import subprocess
import tempfile


def function(path, name):
    source = Path(path).read_text()
    start = source.index(name + '(')
    start = source.rfind('\n', 0, start) + 1
    end = source.index('\n}', start) + 2
    return source[start:end]


fixture = r'''
#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef float f32;
typedef int s32;
typedef unsigned char u8;
typedef struct { float x,y,z; } Vec3f;
typedef struct { float m[4][4]; } Matrix;
#define SQ(x) ((x)*(x))
#define MTXF_NEW 0
#define MTXF_APPLY 1
#define M_PI 3.14159265358979323846f
#define M_DTOR (M_PI / 180.0f)
#define SF64_MATRIX_SINCOS(a, s, c) do { s = sinf(a); c = cosf(a); } while (0)
static Matrix stack[2], *gCalcMatrix = stack;
static struct { float camRoll, camYaw, camPitch; } gPlayer[4];
static int gPlayerNum;
static float D_ctx_80177950;
'''
fixture += '\n'.join(function('src/sys/sys_matrix.c', name) for name in (
    'Matrix_Copy', 'Matrix_Push', 'Matrix_Pop', 'Matrix_RotateX', 'Matrix_RotateY',
    'Matrix_RotateZ', 'Matrix_MultVec3fNoTranslate'))
fixture += '\n' + function('src/libc_math64.c', 'Math_FAtanF')
fixture += '\n' + function('src/sys/sys_math.c', 'Math_Atan2F')
fixture += '\n' + '\n'.join(function('src/engine/fox_edisplay.c', name) for name in (
    'Display_SecondLightDirection', 'Display_SecondLightDirectionFast'))
fixture += r'''
static uint32_t seed = 0xc4812a9d;
static float random_signed(void) {
    seed = seed * 1664525u + 1013904223u;
    return (float)(seed >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

static float distance(Vec3f v) {
    return sqrtf(SQ(v.x) + SQ(v.y) + SQ(v.z));
}

int main(void) {
    unsigned differences = 0;
    int maxPacked = 0;
    float maxFloat = 0;
    const unsigned cases = 200000;
    Vec3f out;
    Vec3f exceptional[] = {{0,0,0}, {0.0009f,0,0}, {NAN,0,0}, {INFINITY,0,0}, {FLT_MAX,0,0}};
    memset(stack, 0x5a, sizeof(Matrix));
    Matrix saved = stack[0];
    for (unsigned i = 0; i < sizeof(exceptional)/sizeof(*exceptional); i++) {
        assert(!Display_SecondLightDirectionFast(&exceptional[i], distance(exceptional[i]), &out));
    }
    for (unsigned i = 0; i < cases; i++) {
        if (i % 8 == 0) {
            gPlayerNum = (gPlayerNum + 1) % 4;
            gPlayer[gPlayerNum].camRoll = random_signed() * 180;
            gPlayer[gPlayerNum].camYaw = random_signed() * M_PI;
            gPlayer[gPlayerNum].camPitch = random_signed() * M_PI;
            D_ctx_80177950 = (i % 16 == 0) ? -1.0f : 0.75f;
        }
        Vec3f delta = {random_signed() * 2000, random_signed() * 2000, random_signed() * 2000};
        if (i % 128 < 6) {
            delta = (Vec3f){0,0,0};
            float axis = (i & 1) ? -1.0f : 1.0f;
            if (i % 128 < 2) delta.x = axis;
            else if (i % 128 < 4) delta.y = axis;
            else delta.z = axis;
        }
        Vec3f old, fast;
        Display_SecondLightDirection(&delta, &old);
        assert(Display_SecondLightDirectionFast(&delta, distance(delta), &fast));
        assert(gCalcMatrix == stack && memcmp(&saved, stack, sizeof(saved)) == 0);
        const float a[] = {old.x,old.y,old.z}, b[] = {fast.x,fast.y,fast.z};
        bool changed = false;
        for (unsigned j = 0; j < 3; j++) {
            float error = fabsf(a[j] - b[j]);
            if (error > maxFloat) maxFloat = error;
            int packed = (int)(int8_t)(int)a[j] - (int)(int8_t)(int)b[j];
            if (packed < 0) packed = -packed;
            if (packed > maxPacked) maxPacked = packed;
            changed |= packed != 0;
        }
        differences += changed;
    }
    assert(maxFloat < 0.001f && maxPacked <= 1);
    gPlayer[gPlayerNum].camYaw = NAN;
    Vec3f axis = {1,0,0};
    assert(!Display_SecondLightDirectionFast(&axis, 1, &out));
    printf("%u cases, max component error %.8g, %u changed packed directions, max packed delta %d\n",
           cases, maxFloat, differences, maxPacked);
}
'''
with tempfile.TemporaryDirectory() as work:
    source = Path(work) / 'light.c'
    exe = Path(work) / 'light'
    source.write_text(fixture)
    subprocess.run(['cc', '-std=c99', '-O2', '-ffp-contract=off', str(source), '-lm', '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
