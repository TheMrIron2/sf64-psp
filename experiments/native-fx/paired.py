"""Compare identical ticks, player signatures and interpolation phases."""
import contextlib
import io
from pathlib import Path
from statistics import mean
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "frame-pacing"))
from report import Event, read_capture
from workload import capture


def analyze(path):
    meta, rows = read_capture(path)
    if int(meta["dropped"]):
        raise ValueError("incomplete trace")
    starts = {}
    start = None
    for at, event, a, b, tick, d, e in rows:
        if event == Event.SIM_BEGIN:
            start = at
        if event == Event.SIM_END and start is not None:
            starts[tick] = start
    _, frames = capture(path, True)
    for (tick, replay, _, _), frame in frames.items():
        if not replay and tick in starts:
            frame["path"] = frame["start"] + frame["ready"] - starts[tick]
    return frames


def paired(paths):
    with contextlib.redirect_stdout(io.StringIO()):
        runs = [analyze(path) for path in paths]
    common = set.intersection(*(set(run) for run in runs))
    captures = {int(f.stem.split("-")[2]) for path in paths for f in path.glob("ge-view-*.rgb565")}
    for phase in (0, 1):
        keys = sorted(k for k in common if k[1] == phase and k[0] not in captures)
        if not keys:
            continue
        print("Fresh" if not phase else "Replay", len(keys), "path frontend ready sync ground objects player effects sky in us")
        for path, run in zip(paths, runs):
            data = [run[k] for k in keys]
            rows = [(f.get("path", 0), f["frontend"], f["ready"], f["ge_wait"], *f["scene"]) for f in data]
            print(path.name, *(round(mean(col)) for col in zip(*rows)))


if __name__ == "__main__":
    paired([Path(p) for p in sys.argv[1:]])
