"""Count side tile rejections by phase and recover the submitted order."""
from collections import Counter
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "frame-pacing"))
from report import Event, read_capture

for name in sys.argv[1:]:
    meta, rows = read_capture(Path(name))
    masks = [Counter(), Counter()]
    if int(meta["dropped"]):
        raise ValueError("incomplete trace")
    for _, event, tag, seen, rejected, phase, _ in rows:
        if event == Event.SPIKE and tag == 121:
            if seen != 15 or rejected & ~seen:
                raise ValueError((seen, rejected))
            masks[phase][rejected] += 1
    for phase, counts in enumerate(masks):
        n = sum(counts.values())
        if not n:
            raise ValueError("missing tile samples")
        print(name, ("Fresh", "Replay")[phase], n, counts, "rejected by side",
              [sum(c for m, c in counts.items() if m & (1 << bit)) for bit in range(4)])
