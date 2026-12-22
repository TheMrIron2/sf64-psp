"""Toggle the integrated HUD gauges with bit 17 for same binary comparisons"""

from pathlib import Path
import runpy
import sys

attribute = "--attribute" in sys.argv
if attribute:
    sys.argv.remove("--attribute")
out = runpy.run_path("experiments/native-hud/prepare.py")["out"]


def edit(unit, old, new):
    path = out / (unit + ".c")
    source = path.read_text()
    assert source.count(old) == 1, old
    path.write_text(source.replace(old, new))


edit("fox_hud", "&& PspHudGauges_Available();",
     "&& (Pace_ActorOptions() & (1u << 17)) && PspHudGauges_Available();")
# prepare.py includes the trace header after this function
edit("fox_hud", '#include "src/psp/hud_gauges.h"',
     '#include "src/psp/hud_gauges.h"\n#include "experiments/frame-pacing/trace.h"')
submit = "static __attribute__((noinline)) void psp_gfx_dl_submit_hud_gauges("
edit("gfx_psp_dl", submit, "unsigned gHudGaugeDraws;\n\n" + submit)
draw = "    PspGfxBackendGu_DrawPersistentSprites((const PspGfxVertex*) record->words.w1, count, &state);"
edit("gfx_psp_dl", draw, draw + "\n    gHudGaugeDraws++;")

# Record activity so an inactive trial cannot pass a comparison
if not attribute:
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
        extern unsigned gHudGaugeDraws;
        fprintf(file, "gauge_draws=%u\\n", gHudGaugeDraws);
    }
"""))
