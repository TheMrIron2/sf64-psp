"""Measure fixed pose train drawing with the integrated effect producer."""
from pathlib import Path
import subprocess
import sys
import textwrap

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)
data = Path("src/overlays/ovl_i5/fox_ma.c").read_text()
data = data.replace('#include "global.h"', '#include "global.h"\n#include "experiments/frame-pacing/trace.h"')
marker = "// Actors 205, 206, 208, 209, 210, 211, 212, 213"
assert data.count(marker) == 1
data = data.replace(marker, Path("experiments/native-fx/train.inc.c").read_text() + marker)
for animation, code in [("D_MA_602EA0C", "Macbeth_DrawChassis();"),
                        ("D_MA_6027A04", """Macbeth_DrawFixedPart(D_MA_6027AF0, 6, 1);
Macbeth_DrawFixedPart(D_MA_6027AF0, 5, 2);""")]:
    pos = data.index("Animation_GetFrameData(&" + animation, data.index(marker))
    start = data.rindex("\n", 0, pos) + 1
    end = data.index("\n", data.index("Animation_DrawSkeleton", pos))
    body = data[start:end]
    pad = data[start:pos]
    alt = pad + "if (Pace_ActorOptions() & (1u << 20)) {\n" + textwrap.indent(code, pad+"    ")
    alt += "\n" + pad + "} else {\n" + textwrap.indent(body, "    ") + "\n" + pad + "}"
    data = data[:start] + alt + data[end:]
(out / "fox_ma.c").write_text(data)
