#!/usr/bin/env python3
"""Check all ten-span hit patterns with partial and state-only material updates."""
from pathlib import Path
import subprocess
import tempfile

mesh = Path("src/psp/gfx/gfx_psp_retained_mesh.inc.c").read_text()
hit = "if (!skippedMaterial) skippedMaterial = (int) i + 1;"
assert mesh.count(hit) == 2
start = mesh.index("    if (*skippedMaterial && !texturePrefix)")
end = mesh.index("    psp_gfx_dl_resolve_effective_material_state(ctx);", start)
skip = mesh.index("        if (!span->count) {", mesh.index("void psp_gfx_dl_retained_draw("))
skip_end = mesh.index("        vertexFirst =", skip)
source = """
#include <assert.h>
typedef unsigned u32;
typedef struct { unsigned flags, value; } Material;
typedef struct { unsigned count; Material material; } Span;
typedef struct { Span spans[11]; } Program;
typedef struct { unsigned field[3], applied; } State;

static void psp_gfx_dl_retained_material(State* ctx, const Material* material) {
    for (unsigned j = 0; j < 3; j++) {
        if (material->flags & (1u << j)) ctx->field[j] = material->value;
    }
    ctx->applied++;
}
static void miss(State* ctx, Program* program, unsigned i, int* skippedMaterial, int texturePrefix) {
    Span* span = program->spans + i;
""" + mesh[start:end] + """
}
int main(void) {
    for (unsigned mask = 0; mask < 1024; mask++) {
        for (unsigned empty = 0; empty < 1024; empty++) {
            State state = {0}, reference = {0};
            State* ctx = &state;
            Program program;
            int skippedMaterial = 0, texturePrefix = 0;
            for (unsigned i = 0; i <= 10; i++) {
                Span* span = program.spans + i;
                span->count = !(empty & (1u << i));
                span->material = (Material){1u << (i % 3), i + 1};
                psp_gfx_dl_retained_material(&reference, &span->material);
""" + mesh[skip:skip_end] + """
                if (mask & (1u << i)) {
                    """ + hit + """
                } else {
                    miss(ctx, &program, i, &skippedMaterial, texturePrefix);
                    for (unsigned j = 0; j < 3; j++) assert(ctx->field[j] == reference.field[j]);
                    assert(ctx->applied == reference.applied);
                }
            }
        }
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "materials"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-x", "c", "-", "-o", exe],
                   input=source, text=True, check=True)
    subprocess.run([exe], check=True)
