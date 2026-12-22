"""Report per presentation scope costs."""
import csv
from pathlib import Path
import sys

NAMES = ("other stars backdrop ground player reflection scenery boss sprites actors items shots effects "
         "reflected details indicators overlays radio hud glyphs portrait_box radar boost bombs score_shield lives score box").split()


def report(path):
    with (path / "census.csv").open() as stream:
        rows = list(csv.reader(stream))
    print(path, *rows[0])
    for phase, frames, key, *columns in (map(int, row) for row in rows[1:]):
        if key < len(NAMES):
            name = NAMES[key]
        elif key >= 256:
            name = f"actor{key-256}"
        elif key == 135:
            name = "smoke_pass"
        elif key >= 139:
            name = f"effect{key+200}"
        else:
            name = f"shot{key-64}"
        print(phase, frames, name, *(round(n/frames, 2) for n in columns))


if __name__ == "__main__":
    for folder in sys.argv[1:]:
        report(Path(folder))
