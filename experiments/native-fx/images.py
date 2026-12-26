"""Match Fresh and Replay separately and check colours and pillarboxing."""
from array import array
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "frame-pacing"))
from report import read_capture
from workload import actor


def images(folder):
    meta, rows = read_capture(folder)
    frames = actor["presentations"](rows)
    found = {}
    replay = [f for f in frames if f["signature"][1] and 3797 <= f["signature"][0] < 3830]
    if meta["mode"] == "A" and any(folder.glob("ge-view-*-replay.rgb565")):
        # The writer replaces earlier files for the same tick
        replay = {f["signature"][0]: f for f in replay[:5]}
    else:
        replay = {}
    for path in folder.glob("ge-view-*.rgb565"):
        tick, phase = int(path.stem.split("-")[2]), int(path.stem.endswith("-replay"))
        samples = [f for f in frames if f["signature"][:2] == (tick, phase)]
        if phase and tick in replay:
            samples = [replay[tick]]
        if len(samples) != 1:
            raise ValueError((path, len(samples)))
        pixels = array("H", path.read_bytes())
        if sys.byteorder == "big":
            pixels.byteswap()
        if len(pixels) != 480 * 272:
            raise ValueError(path)
        scene = pixels[4800:]
        if meta["display"] == "1" and any(v for i, v in enumerate(scene) if not 59 <= i % 480 < 421):
            raise ValueError(f"nonblack border in {path}")
        frame = samples[0]
        found[tick, phase] = (frame["signature"][2], frame["interpolation"]), scene
    if not found or int(meta["dropped"]):
        raise ValueError(folder)
    return found


def delta(x, y):
    return max(abs((x >> s & mask) - (y >> s & mask)) * scale
               for s, mask, scale in [(0, 31, 2), (5, 63, 1), (11, 31, 2)])


if __name__ == "__main__":
    left, right = map(images, map(Path, sys.argv[1:]))
    for key in sorted(left.keys() | right.keys()):
        if key not in left or key not in right or left[key][0] != right[key][0]:
            print(*key, "unmatched")
            continue
        a, b = left[key][1], right[key][1]
        changes = [delta(x, y) for x, y in zip(a, b) if x != y]
        print(*key, "changed", len(changes), "above 2", sum(d > 2 for d in changes),
              "above 8", sum(d > 8 for d in changes), "max", max(changes, default=0))
