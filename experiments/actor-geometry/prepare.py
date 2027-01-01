"""Generate profiling hooks against the standard unified PSP target."""

from collections import defaultdict
import json
import os
from pathlib import Path
import runpy
import sys


out = Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
hooks = defaultdict(list)
sources = ["experiments/frame-pacing/hooks.py", "experiments/ge-optimisation/wide_hooks.py",
           "experiments/actor-geometry/hooks.py"]
if os.environ.get("ACTOR_FIGHTER_TRIAL") == "1":
    sources.append("experiments/actor-geometry/fighter_hooks.py")
elif os.environ.get("ACTOR_PERSISTENT_TRIAL") == "1":
    sources.append("experiments/actor-geometry/persistent_hooks.py")
    manifest = json.loads(Path("src/psp/gfx/native_assets.json").read_text())
    (out / "actor-trial-assets.inc").write_text("".join(
        f"ACTOR_DECLARATION({row['name']})\n" for row in manifest["retained"]["assets"] if row.get("persistent_actor")
    ))
for path in sources:
    for source, edits in runpy.run_path(path)["HOOKS"].items():
        hooks[source].extend(edits)

for source, edits in hooks.items():
    data = Path(source).read_text()
    for old, new, *count in edits:
        if data.count(old) != (count[0] if count else 1):
            raise ValueError(f"{source}: unexpected hook count for {old!r}")
        data = data.replace(old, new)
    generated = out / Path(source).name
    if not generated.exists() or generated.read_text() != data:
        generated.write_text(data)
