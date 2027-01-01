"""Build diagnostic copies with a toggle for the native radio glyphs"""

from pathlib import Path
import subprocess
import sys


def replace_once(source, old, new):
    if source.count(old) != 1:
        raise ValueError(f"Unexpected hook count for {old!r}")
    return source.replace(old, new)


if len(sys.argv) != 2:
    raise SystemExit("usage: prepare.py BUILD_DIR")

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)
trace = '#include "global.h"\n#include "experiments/frame-pacing/trace.h"'

path = Path("src/engine/fox_message.c")
message = replace_once(path.read_text(), '#include "global.h"', trace)
message = replace_once(message, "nativeGlyphs = gGameState",
                       "nativeGlyphs = (Pace_ActorOptions() & (1u << 21)) && gGameState")
(out / path.name).write_text(message)

path = Path("src/engine/fox_hud.c")
(out / path.name).write_text(replace_once(path.read_text(), '#include "global.h"', trace))
