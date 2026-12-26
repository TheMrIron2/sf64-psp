"""CAPTURE FIRST LAST  events of a sampled run in ms after each refresh"""
from pathlib import Path
import struct
import sys

NAMES = {3: "sim[", 4: "]sim", 10: "dispatch", 11: "draw[", 12: "]list", 14: "]ge", 15: "swap[", 16: "]swap",
         19: "audio[", 20: "]audio", 21: "synth[", 22: "]synth"}
first, last = int(sys.argv[2]), int(sys.argv[3])
shown, refresh, line = False, 0, []
for at, event, *values in struct.iter_unpack("<7I", (Path(sys.argv[1]) / "frame-pacing.bin").read_bytes()):
    if event == 3:
        shown = first <= values[2] <= last
    if event == 1:
        if line:
            print(" ".join(line))
        refresh, line = at, []
    elif shown and event in NAMES:
        line.append(f"{NAMES[event]}{(at - refresh) / 1000:.1f}")
