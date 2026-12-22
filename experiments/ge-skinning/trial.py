"""Toggle the skinned actors with bit 17 for same binary comparisons"""

from pathlib import Path
import subprocess
import sys

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)


def edit(unit, old, new):
    path = out / (unit + ".c")
    source = path.read_text()
    assert source.count(old) == 1, old
    path.write_text(source.replace(old, new))


for name, model in (("ovl_i3/fox_aq", "SCULPIN"), ("ovl_i5/fox_ma", "TRAIN")):
    source = Path(f"src/overlays/{name}.c")
    (out / source.name).write_text(source.read_text())
    edit(source.stem, '#include "global.h"', '#include "global.h"\n#include "experiments/frame-pacing/trace.h"')
    call = f"PspSkinned_Available(PSP_SKINNED_{model})"
    invert = "!" if model == "TRAIN" else ""
    edit(source.stem, invert + call, f"{invert}((Pace_ActorOptions() & (1u << 17)) && {call})")

# Record activity so an inactive trial cannot pass a comparison
edit("gfx_psp_dl", '#include "gfx_psp_skinned.inc.c"',
     """unsigned gSkinnedCalls, gSkinnedDraws, gSkinnedFallbacks, gSkinnedReject;
#include "gfx_psp_skinned.inc.c\"""")
edit("gfx_psp_dl", "            psp_gfx_dl_submit_skinned(ctx, cmd, depth);",
     "            gSkinnedCalls++;\n            psp_gfx_dl_submit_skinned(ctx, cmd, depth);")
trace = Path("experiments/frame-pacing/trace.inc.c").read_text()
opened = """    file = fopen("host0:/frame-pacing.done", "w");
    if (file == NULL) return;
"""
aquas = "            sPaceLevel = LEVEL_AQUAS;\n"
assert trace.count(opened) == trace.count(aquas) == 1
trace = trace.replace(aquas, aquas + """            sGeImageTicks[0] = 3760;
            sGeImageTicks[1] = 3800;
            sGeImageTicks[2] = 3850;
""")
edit("renderer_bridge", '#include "experiments/frame-pacing/trace.inc.c"', trace.replace(opened, opened + """    {
        extern unsigned gSkinnedCalls, gSkinnedDraws, gSkinnedFallbacks, gSkinnedReject;
        fprintf(file, "skinned_calls=%u\\nskinned_draws=%u\\nskinned_fallbacks=%u\\nskinned_reject_line=%u\\n",
                gSkinnedCalls, gSkinnedDraws, gSkinnedFallbacks, gSkinnedReject);
    }
"""))

skinned = Path("src/psp/gfx/gfx_psp_skinned.inc.c").read_text()
for old, count in (("    PspGfxBackendGu_SetBone(0, &root->m[0][0]);\n", "gSkinnedDraws"),
                   ("        skinned_restore(ctx, model, matrices, depth);\n", "gSkinnedFallbacks")):
    assert skinned.count(old) == 1
    skinned = skinned.replace(old, f"        {count}++;\n" + old)
lines = skinned.splitlines()
inside = False
for i, line in enumerate(lines):
    if line.startswith("static "):
        inside = "skinned_build" in line or "skinned_visit" in line or "skinned_span" in line
    if inside:
        # keep the first check that refused the model
        lines[i] = line.replace("return 0;", f"{{ if (!gSkinnedReject) gSkinnedReject = {i + 1}; return 0; }}")
(out / "gfx_psp_skinned.inc.c").write_text("\n".join(lines) + "\n")
edit("gfx_psp_dl", '#include "gfx_psp_skinned.inc.c"', f'#include "{(out / "gfx_psp_skinned.inc.c")}"')
