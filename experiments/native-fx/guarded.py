"""Gate the shipping Macbeth run in a single measurement image."""
from pathlib import Path
import subprocess
import sys

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)
path = out / "fox_edisplay.c"
data = path.read_text()
needle = "bool macbeth = "
assert data.count(needle) == 1
path.write_text(data.replace(needle, needle + "(Pace_ActorOptions() & (1u << 20)) && "))
