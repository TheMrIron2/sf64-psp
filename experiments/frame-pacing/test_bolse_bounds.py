#!/usr/bin/env python3
"""Exercise the renderer's terrain guards with projected boxes on the host."""

from pathlib import Path
import subprocess
import tempfile

terrain = Path("src/psp/gfx/gfx_psp_titania.inc.c").read_text()
device = Path("src/psp/gfx/gfx_psp_gu_device.c").read_text()
ground = Path("src/psp/gfx/gfx_psp_dynafloor.inc.c").read_text()
source = """
#include <assert.h>
#include <string.h>
typedef unsigned u32;
typedef struct { float m[4][4]; } n64psp_mat4f;
typedef struct { float center[3], extent[3]; unsigned zeroNormal; } PspTitaniaBounds;
"""
source += terrain[terrain.index("enum { TITANIA_COMPAT"):terrain.index("static void psp_titania_compat_core")]
source += ground[ground.index("static int psp_bolse_classify"):ground.index("static __attribute__((noinline)) int psp_bolse_arc_render")]
source += device[device.index("#define PSP_GU_DEPTH_NEAR"):device.index("#define PSP_GU_CLEAR_COLOR")]
source += """
#define GU_PROJECTION 0
typedef struct { float m[16]; } ScePspFMatrix4;
static float matrix[16], scale;
static void sceGuSetMatrix(int mode, const ScePspFMatrix4* projection) {
    assert(mode == GU_PROJECTION);
    memcpy(matrix, projection, sizeof(matrix));
}
static void sceGuSendCommandf(int cmd, float value) {
    assert(cmd == 0x44);
    scale = value;
}
"""
source += device[device.index("void PspGfxGuDevice_SetFarClip"):].split("\n}", 1)[0] + "\n}"
source += """
int main(void) {
    float projection[16];
    for (unsigned i = 0; i < 16; i++) projection[i] = (float)i + 1;
    PspGfxGuDevice_SetFarClip(projection, 1);
    assert(scale == 32768);
    for (unsigned i = 0; i < 16; i++) {
        if (i % 4 == 2) assert(matrix[i] * scale == projection[i] * -32768);
        else assert(matrix[i] == projection[i]);
    }
    PspGfxGuDevice_SetFarClip(projection, 0);
    assert(scale == -32768 && !memcmp(matrix, projection, sizeof(matrix)));
    const float side[2] = { 8, 12 };
    n64psp_mat4f m = { .m = { {1}, {0,1}, {0,0,1}, {0,0,0,1000} } };
    PspTitaniaBounds box = { .center = {0,0,998.9f}, .extent = {1,1,1} };
    assert(psp_titania_classify(&box, &m, side) == TITANIA_COMPAT);
    assert(psp_bolse_classify(&box, &m, side) == TITANIA_NATIVE);
    box.center[2] = 998.99f;
    assert(psp_bolse_classify(&box, &m, side) == TITANIA_NATIVE);
    box.center[2] = 999.5f;
    assert(psp_bolse_classify(&box, &m, side) == TITANIA_NATIVE);
    assert(psp_titania_classify(&box, &m, side) == TITANIA_COMPAT);
    box.center[2] = 1002;
    assert(psp_bolse_classify(&box, &m, side) == TITANIA_CULL);
    box.center[2] = -998.9f;
    assert(psp_bolse_classify(&box, &m, side) == TITANIA_COMPAT);
    box.center[2] = 0;
    box.extent[0] = 8000;
    assert(psp_bolse_classify(&box, &m, side) == TITANIA_COMPAT);
    box.extent[0] = 1;
    m.m[0][3] = 1000;
    assert(psp_bolse_classify(&box, &m, side) == TITANIA_COMPAT);
    m.m[0][3] = 0;
    m.m[2][3] = 1;
    box.center[2] = 998.9f;
    m.m[3][3] = 0.1f;
    assert(psp_bolse_classify(&box, &m, side) == TITANIA_NATIVE);
    m.m[0][2] = 0.2f;
    assert(psp_bolse_classify(&box, &m, side) == TITANIA_NATIVE);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "bounds"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-x", "c", "-", "-o", exe],
                   input=source, text=True, check=True)
    subprocess.run([exe], check=True)
