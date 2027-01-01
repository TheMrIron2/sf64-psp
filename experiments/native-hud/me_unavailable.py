"""Force the normal unavailable ME fallback in a prepared PSP fixture."""

from pathlib import Path
import sys


path = Path(sys.argv[1]) / "actor-hooks" / "audio_me.c"
source = path.read_text()
boot = "    sBootResult = meLibDefaultInit();"
assert source.count(boot) == 1
path.write_text(source.replace(boot, "    sBootResult = -1;"))
