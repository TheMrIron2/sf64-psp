"""Isolate lighting on retained meshes newly admitted in 4:3."""
from pathlib import Path
import subprocess
import sys

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/native-fx/baseline.py", str(out)], check=True)
path = out / "gfx_psp_retained_mesh.inc.c"
text = path.read_text()


def replace(before, after):
    global text
    assert text.count(before) == 1
    text = text.replace(before, after)


start = "    sideClipOk = !psp_gfx_dl_has_subviewport(ctx)"
replace(start, """    PspGfxViewportPolicy clipViewport = viewport;
    int cpuLight = 0;
    if (viewport == PSP_GFX_VIEWPORT_CENTERED_UI && ctx->projection[3][3] == 0.0f &&
        gPaceActive && (Pace_ActorOptions() & (1u << 20)) && PspGfxBackendGu_MeshViewportSupported(viewport)) {
        clipViewport = PSP_GFX_VIEWPORT_FULL;
    }
""" + start)
replace("PspGfxBackendGu_MeshSideClipSupported(viewport);",
        "PspGfxBackendGu_MeshSideClipSupported(clipViewport);")
light = "        if (PspSettings_GetGeLighting() != PSP_GE_LIGHTING_OFF && (!shadePrim || primWhiteOpaque)) {"
replace(light, """        if (sideClipOk && clipViewport != viewport && (Pace_ActorOptions() & (1u << 21))) {
            cpuLight = psp_gfx_dl_retained_classify_bounds(program, drawModelview,
                (const n64psp_mat4f*)ctx->projection, 1.0f) != RETAINED_ADMIT;
        }
""" + light.replace("if (", "if (!cpuLight && "))
path.write_text(text)
