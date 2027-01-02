"""Compare Corneria flights with adaptive audio fixed across graphics trials."""

import argparse
from pathlib import Path
import runpy

poll = runpy.run_path(str(Path(__file__).resolve().parents[1] / "me-poll.py"))
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("flights", type=Path, nargs="+")
args = parser.parse_args()
columns = {}
baseline = None
for directory in args.flights:
    metrics, control = poll["measure"](directory, stock=True, slow=True)
    identity = (control.settings, control.tier, control.used)
    if baseline is None:
        baseline = identity
    elif identity != baseline:
        raise ValueError(f"{directory}: settings or PCM tier changed")
    columns[directory.name] = metrics

print("Distributions show median / p95 / p99 / maximum.\n")
print("| Measure | " + " | ".join(columns) + " |")
print("| --- |" + " ---: |" * len(columns))
for key in next(iter(columns.values())):
    print(f"| {key} | " + " | ".join(values[key] for values in columns.values()) + " |")
