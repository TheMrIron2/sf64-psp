"""Consolidate three unoccupied HUD slots without skipping any game updates."""
from pathlib import Path
import subprocess
import sys

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)
hud = Path("src/engine/fox_hud.c").read_text()
start = "void HUD_GoldRings_Draw(void) {"
loop = """    // One for each gold ring slot
    for (i = 0; i < 3; i++) {"""
assert hud.count(start) == hud.count(loop) == 1
hud = hud.replace(start, '#include "experiments/frame-pacing/trace.h"\n' +
                  Path("experiments/native-fx/rings.inc.c").read_text() + start)
hud = hud.replace(loop, """    i = 0;
    if ((Pace_ActorOptions() & (1u << 20)) && !sGoldRingsIwork[1] &&
        !sGoldRingsIwork[2] && !sGoldRingsIwork[3]) {
        HUD_EmptyRingRow();
        i = 3;
    }
    for (; i < 3; i++) {""")
(out / "fox_hud.c").write_text(hud)
