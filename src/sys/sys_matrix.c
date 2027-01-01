#include "sys.h"

#if defined(TARGET_PSP)
#include <n64psp/trig.h>
#include "src/psp/frame_interpolation.h"
#include "src/psp/renderer.h"

#define SF64_MATRIX_SINCOS(angle, outSn, outCs) \
    n64psp_sincosf((angle), &(outSn), &(outCs))

// the stacks are aligned but callers may pass any local matrix
#define MATRIX_STACK_ALIGN __attribute__((aligned(16)))
#define MATRIX_IS_ALIGNED(mtx) ((((uintptr_t) (mtx)) & 0xF) == 0)

static inline u32 Matrix_Bits(f32 value) {
    union {
        f32 f;
        u32 u;
    } bits = { value };

    return bits.u;
}

// turns row a towards row b
static inline void Matrix_TurnRows(f32* a, f32* b, f32 sn, f32 cs) {
    __asm__ volatile(".set push\n"
                     ".set noreorder\n"
                     "lv.q C000, 0(%0)\n"
                     "lv.q C010, 0(%1)\n"
                     "mtv %2, S020\n"
                     "mtv %3, S021\n"
                     "vscl.q C100, C000, S021\n"
                     "vscl.q C110, C010, S020\n"
                     "vscl.q C120, C010, S021\n"
                     "vscl.q C130, C000, S020\n"
                     "vadd.q C100, C100, C110\n"
                     "vsub.q C120, C120, C130\n"
                     "sv.q C100, 0(%0)\n"
                     "sv.q C120, 0(%1)\n"
                     ".set pop\n"
                     : : "r"(a), "r"(b), "r"(Matrix_Bits(sn)), "r"(Matrix_Bits(cs)) : "memory");
}
#else
#define MATRIX_STACK_ALIGN
#define SF64_MATRIX_SINCOS(angle, outSn, outCs) \
    do {                                        \
        (outSn) = __sinf(angle);                \
        (outCs) = __cosf(angle);                \
    } while (0)
#endif

Mtx gIdentityMtx = { {
    {
        { 1, 0, 0, 0 },
        { 0, 1, 0, 0 },
        { 0, 0, 1, 0 },
        { 0, 0, 0, 1 },
    },
    {
        { 0, 0, 0, 0 },
        { 0, 0, 0, 0 },
        { 0, 0, 0, 0 },
        { 0, 0, 0, 0 },
    },
} };

Matrix gIdentityMatrix = { {
    { 1.0f, 0.0f, 0.0f, 0.0f },
    { 0.0f, 1.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 1.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 1.0f },
} };

Matrix* gGfxMatrix;
Matrix sGfxMatrixStack[0x20] MATRIX_STACK_ALIGN;
Matrix* gCalcMatrix;
Matrix sCalcMatrixStack[0x20] MATRIX_STACK_ALIGN;

// Copies src Matrix into dst
void Matrix_Copy(Matrix* dst, Matrix* src) {
    s32 i;

#ifdef TARGET_PSP
    if (MATRIX_IS_ALIGNED(dst) && MATRIX_IS_ALIGNED(src)) {
        __asm__ volatile("lv.q C000, 0(%1)\n"
                         "lv.q C010, 16(%1)\n"
                         "lv.q C020, 32(%1)\n"
                         "lv.q C030, 48(%1)\n"
                         "sv.q C000, 0(%0)\n"
                         "sv.q C010, 16(%0)\n"
                         "sv.q C020, 32(%0)\n"
                         "sv.q C030, 48(%0)\n"
                         : : "r"(dst), "r"(src) : "memory");
        return;
    }
#endif
    for (i = 0; i < 4; i++) {
        dst->m[i][0] = src->m[i][0];
        dst->m[i][1] = src->m[i][1];
        dst->m[i][2] = src->m[i][2];
        dst->m[i][3] = src->m[i][3];
    }
}

// Makes a copy of the stack's current matrix and puts it on the top of the stack
void Matrix_Push(Matrix** mtxStack) {
    Matrix_Copy(*mtxStack + 1, *mtxStack);
    (*mtxStack)++;
}

// Removes the top matrix of the stack
void Matrix_Pop(Matrix** mtxStack) {
    (*mtxStack)--;
}

// Copies tf into mtx (MTXF_NEW) or applies it to mtx (MTXF_APPLY)
void Matrix_Mult(Matrix* mtx, Matrix* tf, u8 mode) {
    f32 rx;
    f32 ry;
    f32 rz;
    f32 rw;
    s32 i0;
    s32 i1;
    s32 i2;
    s32 i3;

    if (mode == 1) {
        rx = mtx->m[0][0];
        ry = mtx->m[1][0];
        rz = mtx->m[2][0];
        rw = mtx->m[3][0];

        for (i0 = 0; i0 < 4; i0++) {
            mtx->m[i0][0] = (rx * tf->m[i0][0]) + (ry * tf->m[i0][1]) + (rz * tf->m[i0][2]) + (rw * tf->m[i0][3]);
        }

        rx = mtx->m[0][1];
        ry = mtx->m[1][1];
        rz = mtx->m[2][1];
        rw = mtx->m[3][1];

        for (i1 = 0; i1 < 4; i1++) {
            mtx->m[i1][1] = (rx * tf->m[i1][0]) + (ry * tf->m[i1][1]) + (rz * tf->m[i1][2]) + (rw * tf->m[i1][3]);
        }

        rx = mtx->m[0][2];
        ry = mtx->m[1][2];
        rz = mtx->m[2][2];
        rw = mtx->m[3][2];

        for (i2 = 0; i2 < 4; i2++) {
            mtx->m[i2][2] = (rx * tf->m[i2][0]) + (ry * tf->m[i2][1]) + (rz * tf->m[i2][2]) + (rw * tf->m[i2][3]);
        }

        rx = mtx->m[0][3];
        ry = mtx->m[1][3];
        rz = mtx->m[2][3];
        rw = mtx->m[3][3];

        for (i3 = 0; i3 < 4; i3++) {
            mtx->m[i3][3] = (rx * tf->m[i3][0]) + (ry * tf->m[i3][1]) + (rz * tf->m[i3][2]) + (rw * tf->m[i3][3]);
        }
    } else {
        Matrix_Copy(mtx, tf);
    }
}

// Creates a translation matrix in mtx (MTXF_NEW) or applies one to mtx (MTXF_APPLY)
void Matrix_Translate(Matrix* mtx, f32 x, f32 y, f32 z, u8 mode) {
    f32 rx;
    f32 ry;
    s32 i;

#ifdef TARGET_PSP
    if ((mode == 1) && MATRIX_IS_ALIGNED(mtx)) {
        __asm__ volatile("lv.q C000, 0(%0)\n"
                         "lv.q C010, 16(%0)\n"
                         "lv.q C020, 32(%0)\n"
                         "lv.q C030, 48(%0)\n"
                         "mtv %1, S100\n"
                         "mtv %2, S101\n"
                         "mtv %3, S102\n"
                         "vscl.q C000, C000, S100\n"
                         "vscl.q C010, C010, S101\n"
                         "vscl.q C020, C020, S102\n"
                         "vadd.q C000, C000, C010\n"
                         "vadd.q C020, C020, C030\n"
                         "vadd.q C000, C000, C020\n"
                         "sv.q C000, 48(%0)\n"
                         : : "r"(mtx), "r"(Matrix_Bits(x)), "r"(Matrix_Bits(y)), "r"(Matrix_Bits(z)) : "memory");
        return;
    }
#endif
    if (mode == 1) {
        for (i = 0; i < 4; i++) {
            rx = mtx->m[0][i];
            ry = mtx->m[1][i];

            mtx->m[3][i] += (rx * x) + (ry * y) + (mtx->m[2][i] * z);
        }
    } else {
        mtx->m[3][0] = x;
        mtx->m[3][1] = y;
        mtx->m[3][2] = z;
        mtx->m[0][1] = mtx->m[0][2] = mtx->m[0][3] = mtx->m[1][0] = mtx->m[1][2] = mtx->m[1][3] = mtx->m[2][0] =
            mtx->m[2][1] = mtx->m[2][3] = 0.0f;
        mtx->m[0][0] = mtx->m[1][1] = mtx->m[2][2] = mtx->m[3][3] = 1.0f;
    }
}

// Creates a scale matrix in mtx (MTXF_NEW) or applies one to mtx (MTXF_APPLY)
void Matrix_Scale(Matrix* mtx, f32 xScale, f32 yScale, f32 zScale, u8 mode) {
    f32 rx;
    f32 ry;
    s32 i;

#ifdef TARGET_PSP
    if ((mode == 1) && MATRIX_IS_ALIGNED(mtx)) {
        __asm__ volatile("lv.q C000, 0(%0)\n"
                         "lv.q C010, 16(%0)\n"
                         "lv.q C020, 32(%0)\n"
                         "mtv %1, S100\n"
                         "mtv %2, S101\n"
                         "mtv %3, S102\n"
                         "vscl.q C000, C000, S100\n"
                         "vscl.q C010, C010, S101\n"
                         "vscl.q C020, C020, S102\n"
                         "sv.q C000, 0(%0)\n"
                         "sv.q C010, 16(%0)\n"
                         "sv.q C020, 32(%0)\n"
                         : : "r"(mtx), "r"(Matrix_Bits(xScale)), "r"(Matrix_Bits(yScale)),
                             "r"(Matrix_Bits(zScale)) : "memory");
        return;
    }
#endif
    if (mode == 1) {
        for (i = 0; i < 4; i++) {
            rx = mtx->m[0][i];
            ry = mtx->m[1][i];

            mtx->m[0][i] = rx * xScale;
            mtx->m[1][i] = ry * yScale;
            mtx->m[2][i] *= zScale;
        }
    } else {
        mtx->m[0][0] = xScale;
        mtx->m[1][1] = yScale;
        mtx->m[2][2] = zScale;
        mtx->m[0][1] = mtx->m[0][2] = mtx->m[0][3] = mtx->m[1][0] = mtx->m[1][2] = mtx->m[1][3] = mtx->m[2][0] =
            mtx->m[2][1] = mtx->m[2][3] = mtx->m[3][0] = mtx->m[3][1] = mtx->m[3][2] = 0.0f;
        mtx->m[3][3] = 1.0f;
    }
}

// Creates rotation matrix about the X axis in mtx (MTXF_NEW) or applies one to mtx (MTXF_APPLY)
void Matrix_RotateX(Matrix* mtx, f32 angle, u8 mode) {
    f32 cs;
    f32 sn;
    f32 ry;
    f32 rz;
    s32 i;

    SF64_MATRIX_SINCOS(angle, sn, cs);
#ifdef TARGET_PSP
    if ((mode == 1) && MATRIX_IS_ALIGNED(mtx)) {
        Matrix_TurnRows(mtx->m[1], mtx->m[2], sn, cs);
        return;
    }
#endif
    if (mode == 1) {
        for (i = 0; i < 4; i++) {
            ry = mtx->m[1][i];
            rz = mtx->m[2][i];

            mtx->m[1][i] = (ry * cs) + (rz * sn);
            mtx->m[2][i] = (rz * cs) - (ry * sn);
        }
    } else {
        mtx->m[1][1] = mtx->m[2][2] = cs;
        mtx->m[1][2] = sn;
        mtx->m[2][1] = -sn;
        mtx->m[0][0] = mtx->m[3][3] = 1.0f;
        mtx->m[0][1] = mtx->m[0][2] = mtx->m[0][3] = mtx->m[1][0] = mtx->m[1][3] = mtx->m[2][0] = mtx->m[2][3] =
            mtx->m[3][0] = mtx->m[3][1] = mtx->m[3][2] = 0.0f;
    }
}

// Creates rotation matrix about the Y axis in mtx (MTXF_NEW) or applies one to mtx (MTXF_APPLY)
void Matrix_RotateY(Matrix* mtx, f32 angle, u8 mode) {
    f32 cs;
    f32 sn;
    f32 rx;
    f32 rz;
    s32 i;

    SF64_MATRIX_SINCOS(angle, sn, cs);
#ifdef TARGET_PSP
    if ((mode == 1) && MATRIX_IS_ALIGNED(mtx)) {
        Matrix_TurnRows(mtx->m[2], mtx->m[0], sn, cs);
        return;
    }
#endif
    if (mode == 1) {
        for (i = 0; i < 4; i++) {
            rx = mtx->m[0][i];
            rz = mtx->m[2][i];

            mtx->m[0][i] = (rx * cs) - (rz * sn);
            mtx->m[2][i] = (rx * sn) + (rz * cs);
        }
    } else {
        mtx->m[0][0] = mtx->m[2][2] = cs;
        mtx->m[0][2] = -sn;
        mtx->m[2][0] = sn;
        mtx->m[1][1] = mtx->m[3][3] = 1.0f;
        mtx->m[0][1] = mtx->m[0][3] = mtx->m[1][0] = mtx->m[1][2] = mtx->m[1][3] = mtx->m[2][1] = mtx->m[2][3] =
            mtx->m[3][0] = mtx->m[3][1] = mtx->m[3][2] = 0.0f;
    }
}

// Creates rotation matrix about the Z axis in mtx (MTXF_NEW) or applies one to mtx (MTXF_APPLY)
void Matrix_RotateZ(Matrix* mtx, f32 angle, u8 mode) {
    f32 cs;
    f32 sn;
    f32 rx;
    f32 ry;
    s32 i;

    SF64_MATRIX_SINCOS(angle, sn, cs);
#ifdef TARGET_PSP
    if ((mode == 1) && MATRIX_IS_ALIGNED(mtx)) {
        Matrix_TurnRows(mtx->m[0], mtx->m[1], sn, cs);
        return;
    }
#endif
    if (mode == 1) {
        for (i = 0; i < 4; i++) {
            rx = mtx->m[0][i];
            ry = mtx->m[1][i];

            mtx->m[0][i] = (rx * cs) + (ry * sn);
            mtx->m[1][i] = (ry * cs) - (rx * sn);
        }
    } else {
        mtx->m[0][0] = mtx->m[1][1] = cs;
        mtx->m[0][1] = sn;
        mtx->m[1][0] = -sn;
        mtx->m[2][2] = mtx->m[3][3] = 1.0f;
        mtx->m[0][2] = mtx->m[0][3] = mtx->m[1][2] = mtx->m[1][3] = mtx->m[2][0] = mtx->m[2][1] = mtx->m[2][3] =
            mtx->m[3][0] = mtx->m[3][1] = mtx->m[3][2] = 0.0f;
    }
}

// Creates rotation matrix about a given vector axis in mtx (MTXF_NEW) or applies one to mtx (MTXF_APPLY).
// The vector specifying the axis does not need to be a unit vector.
void Matrix_RotateAxis(Matrix* mtx, f32 angle, f32 axisX, f32 axisY, f32 axisZ, u8 mode) {
    f32 rx;
    f32 ry;
    f32 rz;
    f32 norm;
    f32 cxx;
    f32 cyx;
    f32 czx;
    f32 cxy;
    f32 cyy;
    f32 czy;
    f32 cxz;
    f32 cyz;
    f32 czz;
    f32 xx;
    f32 yy;
    f32 zz;
    f32 xy;
    f32 yz;
    f32 xz;
    f32 sinA;
    f32 cosA;

    norm = sqrtf((axisX * axisX) + (axisY * axisY) + (axisZ * axisZ));
    if (norm != 0.0) {
        axisX /= norm;
        axisY /= norm;
        axisZ /= norm;
        SF64_MATRIX_SINCOS(angle, sinA, cosA);
        xx = axisX * axisX;
        yy = axisY * axisY;
        zz = axisZ * axisZ;
        xy = axisX * axisY;
        yz = axisY * axisZ;
        xz = axisX * axisZ;

        if (mode == 1) {
            cxx = (1.0f - xx) * cosA + xx;
            cyx = (1.0f - cosA) * xy + axisZ * sinA;
            czx = (1.0f - cosA) * xz - axisY * sinA;

            cxy = (1.0f - cosA) * xy - axisZ * sinA;
            cyy = (1.0f - yy) * cosA + yy;
            czy = (1.0f - cosA) * yz + axisX * sinA;

            cxz = (1.0f - cosA) * xz + axisY * sinA;
            cyz = (1.0f - cosA) * yz - axisX * sinA;
            czz = (1.0f - zz) * cosA + zz;

            // loop doesn't seem to work here.
            rx = mtx->m[0][0];
            ry = mtx->m[0][1];
            rz = mtx->m[0][2];
            mtx->m[0][0] = (rx * cxx) + (ry * cxy) + (rz * cxz);
            mtx->m[0][1] = (rx * cyx) + (ry * cyy) + (rz * cyz);
            mtx->m[0][2] = (rx * czx) + (ry * czy) + (rz * czz);

            rx = mtx->m[1][0];
            ry = mtx->m[1][1];
            rz = mtx->m[1][2];
            mtx->m[1][0] = (rx * cxx) + (ry * cxy) + (rz * cxz);
            mtx->m[1][1] = (rx * cyx) + (ry * cyy) + (rz * cyz);
            mtx->m[1][2] = (rx * czx) + (ry * czy) + (rz * czz);

            rx = mtx->m[2][0];
            ry = mtx->m[2][1];
            rz = mtx->m[2][2];
            mtx->m[2][0] = (rx * cxx) + (ry * cxy) + (rz * cxz);
            mtx->m[2][1] = (rx * cyx) + (ry * cyy) + (rz * cyz);
            mtx->m[2][2] = (rx * czx) + (ry * czy) + (rz * czz);
        } else {
            mtx->m[0][0] = (1.0f - xx) * cosA + xx;
            mtx->m[0][1] = (1.0f - cosA) * xy + axisZ * sinA;
            mtx->m[0][2] = (1.0f - cosA) * xz - axisY * sinA;
            mtx->m[0][3] = 0.0f;

            mtx->m[1][0] = (1.0f - cosA) * xy - axisZ * sinA;
            mtx->m[1][1] = (1.0f - yy) * cosA + yy;
            mtx->m[1][2] = (1.0f - cosA) * yz + axisX * sinA;
            mtx->m[1][3] = 0.0f;

            mtx->m[2][0] = (1.0f - cosA) * xz + axisY * sinA;
            mtx->m[2][1] = (1.0f - cosA) * yz - axisX * sinA;
            mtx->m[2][2] = (1.0f - zz) * cosA + zz;
            mtx->m[2][3] = 0.0f;

            mtx->m[3][0] = mtx->m[3][1] = mtx->m[3][2] = 0.0f;
            mtx->m[3][3] = 1.0f;
        }
    }
}

// Converts the current Gfx matrix to a Mtx
void Matrix_ToMtx(Mtx* dest) {
    s32 intVal;
    u16(*iPart)[4] = dest->u.i;
    u16(*fPart)[4] = dest->u.f;
    Matrix* src = gGfxMatrix;

    intVal = src->m[0][0] * 0x10000;
    iPart[0][0] = intVal >> 0x10;
    fPart[0][0] = intVal % 0x10000U;

    intVal = src->m[0][1] * 0x10000;
    iPart[0][1] = intVal >> 0x10;
    fPart[0][1] = intVal % 0x10000U;

    intVal = src->m[0][2] * 0x10000;
    iPart[0][2] = intVal >> 0x10;
    fPart[0][2] = intVal % 0x10000U;

    intVal = src->m[0][3] * 0x10000;
    iPart[0][3] = intVal >> 0x10;
    fPart[0][3] = intVal % 0x10000U;

    intVal = src->m[1][0] * 0x10000;
    iPart[1][0] = intVal >> 0x10;
    fPart[1][0] = intVal % 0x10000U;

    intVal = src->m[1][1] * 0x10000;
    iPart[1][1] = intVal >> 0x10;
    fPart[1][1] = intVal % 0x10000U;

    intVal = src->m[1][2] * 0x10000;
    iPart[1][2] = intVal >> 0x10;
    fPart[1][2] = intVal % 0x10000U;

    intVal = src->m[1][3] * 0x10000;
    iPart[1][3] = intVal >> 0x10;
    fPart[1][3] = intVal % 0x10000U;

    intVal = src->m[2][0] * 0x10000;
    iPart[2][0] = intVal >> 0x10;
    fPart[2][0] = intVal % 0x10000U;

    intVal = src->m[2][1] * 0x10000;
    iPart[2][1] = intVal >> 0x10;
    fPart[2][1] = intVal % 0x10000U;

    intVal = src->m[2][2] * 0x10000;
    iPart[2][2] = intVal >> 0x10;
    fPart[2][2] = intVal % 0x10000U;

    intVal = src->m[2][3] * 0x10000;
    iPart[2][3] = intVal >> 0x10;
    fPart[2][3] = intVal % 0x10000U;

    intVal = src->m[3][0] * 0x10000;
    iPart[3][0] = intVal >> 0x10;
    fPart[3][0] = intVal % 0x10000U;

    intVal = src->m[3][1] * 0x10000;
    iPart[3][1] = intVal >> 0x10;
    fPart[3][1] = intVal % 0x10000U;

    intVal = src->m[3][2] * 0x10000;
    iPart[3][2] = intVal >> 0x10;
    fPart[3][2] = intVal % 0x10000U;

    intVal = src->m[3][3] * 0x10000;
    iPart[3][3] = intVal >> 0x10;
    fPart[3][3] = intVal % 0x10000U;
}

// Converts the Mtx src to a Matrix, putting the result in dest
void Matrix_FromMtx(Mtx* src, Matrix* dest) {
    dest->m[0][0] = ((src->u.i[0][0] << 0x10) | src->u.f[0][0]) * (1.0f / 0x10000);
    dest->m[0][1] = ((src->u.i[0][1] << 0x10) | src->u.f[0][1]) * (1.0f / 0x10000);
    dest->m[0][2] = ((src->u.i[0][2] << 0x10) | src->u.f[0][2]) * (1.0f / 0x10000);
    dest->m[0][3] = ((src->u.i[0][3] << 0x10) | src->u.f[0][3]) * (1.0f / 0x10000);
    dest->m[1][0] = ((src->u.i[1][0] << 0x10) | src->u.f[1][0]) * (1.0f / 0x10000);
    dest->m[1][1] = ((src->u.i[1][1] << 0x10) | src->u.f[1][1]) * (1.0f / 0x10000);
    dest->m[1][2] = ((src->u.i[1][2] << 0x10) | src->u.f[1][2]) * (1.0f / 0x10000);
    dest->m[1][3] = ((src->u.i[1][3] << 0x10) | src->u.f[1][3]) * (1.0f / 0x10000);
    dest->m[2][0] = ((src->u.i[2][0] << 0x10) | src->u.f[2][0]) * (1.0f / 0x10000);
    dest->m[2][1] = ((src->u.i[2][1] << 0x10) | src->u.f[2][1]) * (1.0f / 0x10000);
    dest->m[2][2] = ((src->u.i[2][2] << 0x10) | src->u.f[2][2]) * (1.0f / 0x10000);
    dest->m[2][3] = ((src->u.i[2][3] << 0x10) | src->u.f[2][3]) * (1.0f / 0x10000);
    dest->m[3][0] = ((src->u.i[3][0] << 0x10) | src->u.f[3][0]) * (1.0f / 0x10000);
    dest->m[3][1] = ((src->u.i[3][1] << 0x10) | src->u.f[3][1]) * (1.0f / 0x10000);
    dest->m[3][2] = ((src->u.i[3][2] << 0x10) | src->u.f[3][2]) * (1.0f / 0x10000);
    dest->m[3][3] = ((src->u.i[3][3] << 0x10) | src->u.f[3][3]) * (1.0f / 0x10000);
}

// Applies the transform matrix mtx to the vector src, putting the result in dest
void Matrix_MultVec3f(Matrix* mtx, Vec3f* src, Vec3f* dest) {
    dest->x = (mtx->m[0][0] * src->x) + (mtx->m[1][0] * src->y) + (mtx->m[2][0] * src->z) + mtx->m[3][0];
    dest->y = (mtx->m[0][1] * src->x) + (mtx->m[1][1] * src->y) + (mtx->m[2][1] * src->z) + mtx->m[3][1];
    dest->z = (mtx->m[0][2] * src->x) + (mtx->m[1][2] * src->y) + (mtx->m[2][2] * src->z) + mtx->m[3][2];
}

// Applies the linear part of the transformation matrix mtx to the vector src, ignoring any translation that mtx might
// have. Puts the result in dest.
void Matrix_MultVec3fNoTranslate(Matrix* mtx, Vec3f* src, Vec3f* dest) {
    dest->x = (mtx->m[0][0] * src->x) + (mtx->m[1][0] * src->y) + (mtx->m[2][0] * src->z);
    dest->y = (mtx->m[0][1] * src->x) + (mtx->m[1][1] * src->y) + (mtx->m[2][1] * src->z);
    dest->z = (mtx->m[0][2] * src->x) + (mtx->m[1][2] * src->y) + (mtx->m[2][2] * src->z);
}

// Expresses the rotational part of the transform mtx as Tait-Bryan angles, in the yaw-pitch-roll (intrinsic YXZ)
// convention used in worldspace calculations
void Matrix_GetYPRAngles(Matrix* mtx, Vec3f* rot) {
    Matrix invYP;
    Vec3f origin = { 0.0f, 0.0f, 0.0f };
    Vec3f originP;
    Vec3f zHat = { 0.0f, 0.0f, 1.0f };
    Vec3f zHatP;
    Vec3f xHat = { 1.0f, 0.0f, 0.0f };
    Vec3f xHatP;

    Matrix_MultVec3fNoTranslate(mtx, &origin, &originP);
    Matrix_MultVec3fNoTranslate(mtx, &zHat, &zHatP);
    Matrix_MultVec3fNoTranslate(mtx, &xHat, &xHatP);
    zHatP.x -= originP.x;
    zHatP.y -= originP.y;
    zHatP.z -= originP.z;
    xHatP.x -= originP.x;
    xHatP.y -= originP.y;
    xHatP.z -= originP.z;
    rot->y = Math_Atan2F(zHatP.x, zHatP.z);
    rot->x = -Math_Atan2F(zHatP.y, sqrtf(SQ(zHatP.x) + SQ(zHatP.z)));
    Matrix_RotateX(&invYP, -rot->x, MTXF_NEW);
    Matrix_RotateY(&invYP, -rot->y, MTXF_APPLY);
    Matrix_MultVec3fNoTranslate(&invYP, &xHatP, &xHat);
    rot->x *= M_RTOD;
    rot->y *= M_RTOD;
    rot->z = Math_Atan2F(xHat.y, xHat.x) * M_RTOD;
}

// Expresses the rotational part of the transform mtx as Tait-Bryan angles, in the extrinsic XYZ convention used in
// modelspace calculations
void Matrix_GetXYZAngles(Matrix* mtx, Vec3f* rot) {
    Matrix invYZ;
    Vec3f origin = { 0.0f, 0.0f, 0.0f };
    Vec3f originP;
    Vec3f xHat = { 1.0f, 0.0f, 0.0f };
    Vec3f xHatP;
    Vec3f yHat = { 0.0f, 1.0f, 0.0f };
    Vec3f yHatP;

    Matrix_MultVec3fNoTranslate(mtx, &origin, &originP);
    Matrix_MultVec3fNoTranslate(mtx, &xHat, &xHatP);
    Matrix_MultVec3fNoTranslate(mtx, &yHat, &yHatP);
    xHatP.x -= originP.x;
    xHatP.y -= originP.y;
    xHatP.z -= originP.z;
    yHatP.x -= originP.x;
    yHatP.y -= originP.y;
    yHatP.z -= originP.z;
    rot->z = Math_Atan2F(xHatP.y, xHatP.x);
    rot->y = -Math_Atan2F(xHatP.z, sqrtf(SQ(xHatP.x) + SQ(xHatP.y)));
    Matrix_RotateY(&invYZ, -rot->y, MTXF_NEW);
    Matrix_RotateZ(&invYZ, -rot->z, MTXF_APPLY);
    Matrix_MultVec3fNoTranslate(&invYZ, &yHatP, &yHat);
    rot->x = Math_Atan2F(yHat.z, yHat.y) * M_RTOD;
    rot->y *= M_RTOD;
    rot->z *= M_RTOD;
}

// Creates a look-at matrix from Eye, At, and Up in mtx (MTXF_NEW) or applies one to mtx (MTXF_APPLY).
// A look-at matrix is a rotation-translation matrix that maps y to Up, z to (At - Eye), and translates to Eye
void Matrix_LookAt(Matrix* mtx, f32 xEye, f32 yEye, f32 zEye, f32 xAt, f32 yAt, f32 zAt, f32 xUp, f32 yUp, f32 zUp,
                   u8 mode) {
    Matrix lookAt;

    guLookAtF(lookAt.m, xEye, yEye, zEye, xAt, yAt, zAt, xUp, yUp, zUp);
    Matrix_Mult(mtx, &lookAt, mode);
}

// Converts the current Gfx matrix to a Mtx and sets it to the display list
#ifdef TARGET_PSP
static void Matrix_SetGfxMtxFromMatrixTagged(Gfx** gfx, const Matrix* src, u32 flags, const void* drawSite);
#endif

void Matrix_SetGfxMtx(Gfx** gfx) {
#ifdef TARGET_PSP
    Matrix_SetGfxMtxFromMatrixTagged(gfx, gGfxMatrix, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW,
                                     __builtin_return_address(0));
#else
    Matrix_SetGfxMtxFlags(gfx, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
#endif
}

void Matrix_SetGfxMtxFlags(Gfx** gfx, u32 flags) {
#ifdef TARGET_PSP
    Matrix_SetGfxMtxFromMatrixTagged(gfx, gGfxMatrix, flags, __builtin_return_address(0));
#else
    Matrix_ToMtx(gGfxMtx);
    gSPMatrix((*gfx)++, gGfxMtx++, flags);
#endif
}

#ifdef TARGET_PSP
typedef char MatrixMtxSizeCheck[(sizeof(Matrix) == sizeof(Mtx)) ? 1 : -1];

void Matrix_SetGfxMtxFromMatrix(Gfx** gfx, const Matrix* src, u32 flags) {
    Matrix_SetGfxMtxFromMatrixTagged(gfx, src, flags, __builtin_return_address(0));
}

static void Matrix_SetGfxMtxFromMatrixTagged(Gfx** gfx, const Matrix* src, u32 flags, const void* drawSite) {
    Mtx* dest = gGfxMtx++;

    *(Matrix*) dest = *src;
    PspFrameInterpolation_RecordMatrix(dest, flags, drawSite);
    PSP_RENDERER_DL_MTXF((*gfx)++, dest, flags);
}
#endif
