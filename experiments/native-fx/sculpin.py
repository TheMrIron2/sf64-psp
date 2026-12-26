"""Test chain traversal on the Sculpin skeleton."""
import subprocess
from pathlib import Path
import sys

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/native-fx/baseline.py", str(out)], check=True)
path = out / "fox_aq.c"
path.write_text(Path("src/overlays/ovl_i3/fox_aq.c").read_text())


def patch(unit, before, after):
    path = out / (unit + ".c")
    text = path.read_text()
    if text.count(before) != 1:
        raise ValueError(before)
    path.write_text(text.replace(before, after))


patch("fox_aq", '#include "global.h"', '#include "global.h"\n#include "experiments/frame-pacing/trace.h"')
patch("fox_aq", """#ifdef TARGET_PSP
    Aquas_SculpinDrawChain(this, jointTable);
#else""", """    if ((Pace_ActorOptions() & (1u << 20))) {
        Aquas_SculpinDrawChain(this, jointTable);
        return;
    }""")
call = "Aquas_AqSculpin_PostLimbDraw, this, gCalcMatrix);"
patch("fox_aq", call + "\n#endif", call)
trace = Path("experiments/frame-pacing/trace.inc.c").read_text()
patch("renderer_bridge", '#include "experiments/frame-pacing/trace.inc.c"',
      trace.replace("sPaceFirst = 3740;", """sPaceFirst = 3740;
            sGeImageTicks[0] = 3750;
            sGeImageTicks[1] = 3800;
            sGeImageTicks[2] = 3875;"""))
