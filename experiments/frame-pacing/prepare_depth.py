"""Compare the GE far clip path with a positive software margin in one PRX."""
from pathlib import Path
import subprocess
import sys

from prepare_arena import replace


def prepare(build):
    out = build / "actor-hooks"
    subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)
    file = out / "gfx_psp_dl.c"
    terrain = Path("src/psp/gfx/gfx_psp_titania.inc.c").read_text()
    terrain = replace(terrain, "            float coord = center[component] * sign;", """
            if (geFarClip && component == 2 && sign < 0) span = 0.99998f;
            float coord = center[component] * sign;""")
    terrain = replace(terrain, "(geFarClip && component == 2 && sign < 0)) continue;",
                      "(geFarClip && component == 2 && sign < 0 && (Pace_ActorOptions() & 256))) continue;")
    code = replace(file.read_text(), '#include "src/psp/gfx/gfx_psp_titania.inc.c"', terrain)
    dyn = Path("src/psp/gfx/gfx_psp_dynafloor.inc.c").read_text()
    if dyn.count("PspGfxGuDevice_SetFarClip(") != 4:
        raise ValueError("unexpected number of projection changes")
    dyn = dyn.replace("PspGfxGuDevice_SetFarClip(", "if (Pace_ActorOptions() & 256) PspGfxGuDevice_SetFarClip(")
    file.write_text(replace(code, '#include "src/psp/gfx/gfx_psp_dynafloor.inc.c"', dyn))


if __name__ == "__main__":
    prepare(Path(sys.argv[1]))
