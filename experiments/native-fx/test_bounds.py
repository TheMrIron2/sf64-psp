"""Cross-check the production extent test against double precision corner distances."""
from pathlib import Path
import subprocess
import tempfile

mesh = Path("src/psp/gfx/gfx_psp_retained_mesh.inc.c").read_text()
start = mesh.index("enum { RETAINED_CULL,")
end = mesh.index("static inline", start)
program = """
#include <n64psp/math.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#define PspGfxColor_IsFinite isfinite
""" + mesh[start:end] + """
static float sample(void) {
    return 2.0f * ((float)rand() / RAND_MAX) - 1.0f;
}

int main(void) {
    const float center[3] = {0, 0, 0}, extent[3] = {4001, 1, 6001};
    unsigned rejected = 0;
    for (unsigned i = 0; i < 100000; i++) {
        n64psp_mat4f view = {0}, projection = {0};
        float a = sample() * 3.14159f, b = sample() * 3.14159f;
        float ca = cosf(a), sa = sinf(a), cb = cosf(b), sb = sinf(b);
        view.m[0][0] = ca * cb;
        view.m[0][1] = ca * sb;
        view.m[0][2] = sa;
        view.m[1][0] = -sb;
        view.m[1][1] = cb;
        view.m[2][0] = -sa * cb * 0.5f;
        view.m[2][1] = -sa * sb * 0.5f;
        view.m[2][2] = ca * 0.5f;
        for (int j = 0; j < 3; j++) view.m[3][j] = sample() * 12000;
        view.m[3][3] = 1;
        projection.m[0][0] = i & 1 ? 1.1f : 1.45f;
        projection.m[1][1] = 1.95f;
        projection.m[2][2] = -1.001f;
        projection.m[2][3] = -1;
        projection.m[3][2] = -20;
        if (psp_gfx_dl_retained_classify_bounds_exact(center, extent, &view, &projection, 1) != RETAINED_CULL) continue;
        rejected++;
        unsigned mask = 63;
        for (int x = -4000; x <= 4000; x += 8000) {
            for (int z = -6000; z <= 6000; z += 12000) {
                double eye[4], clip[4] = {0};
                for (int j = 0; j < 4; j++)
                    eye[j] = view.m[3][j] + (double)x * view.m[0][j] + (double)z * view.m[2][j];
                for (int j = 0; j < 4; j++)
                    for (int k = 0; k < 4; k++) clip[j] += eye[k] * projection.m[k][j];
                for (int j = 0; j < 3; j++) {
                    if (clip[3] + clip[j] >= 0) mask &= ~(1u << (2*j));
                    if (clip[3] - clip[j] >= 0) mask &= ~(2u << (2*j));
                }
            }
        }
        if (!mask) return 1;
    }
    printf("%u of 100000 rejected with a shared outside plane\\n", rejected);
    return !rejected || rejected == 100000;
}
"""
with tempfile.TemporaryDirectory() as directory:
    binary = Path(directory) / "test"
    subprocess.run(["cc", "-O2", "-std=c11", "-Ilib/n64psp/include", "-x", "c", "-",
                    "lib/n64psp/src/math/math_api.c", "lib/n64psp/src/math/math_scalar.c",
                    "-lm", "-o", binary], input=program, text=True, check=True)
    subprocess.run([binary], check=True)
