#!/usr/bin/env python3
"""Check audio data placement captures and compare matched steady-state trials."""

import argparse
from pathlib import Path
import runpy

MIXER = runpy.run_path("experiments/me-mixer/report.py")


def load(path, audit):
    meta = dict(line.split("=", 1) for line in (path / "frame-pacing.done").read_text().splitlines())
    data = dict(line.split("=", 1) for line in (path / "audio-data.done").read_text().splitlines())
    stats = {key: int(value, 16 if key == "arena" else 10) for key, value in data.items()}
    options = int(meta["options"])
    pcm = bool(options & (1 << 18))
    reverb = bool(options & (1 << 19))
    lookup = bool(options & (1 << 20))
    immutable = bool(options & (1 << 21))
    transitions = bool(options & (1 << 29))
    if (stats["errors"] or stats["reverb_stale"] or stats["checked"] != 1 or stats["complete"] != 1
            or not 0x803D8000 <= stats["arena"] < 0x80400000):
        raise ValueError(f"{path}: arena or ownership fault")
    for field in ("pcm_fills", "pcm_samples", "pcm_bytes", "pcm_ticks"):
        if bool(stats[field]) != pcm:
            raise ValueError(f"{path}: unexpected {field}={stats[field]}")
    if pcm and (stats["pcm_fills"] != 1 or stats["pcm_bytes"] > 128 * 1024):
        raise ValueError(f"{path}: PCM was repopulated or exceeded its fixed budget")
    reverb_transfers = (1 + transitions) if reverb else 0
    if (stats["reverb_imports"] != reverb_transfers or stats["reverb_exports"] != reverb_transfers
            or stats["reverb_bytes"] != (24576 if reverb else 0)):
        raise ValueError(f"{path}: unexpected reverb placement or scope")
    if bool(stats["audited_reads"]) != audit or bool(stats["audited_writes"]) != (audit and reverb):
        raise ValueError(f"{path}: audit did not exercise the requested data")
    print(f"{path.parent.name}/{path.name} audio-data arena={stats['arena']:08x} "
          f"PCM samples={stats['pcm_samples']} bytes={stats['pcm_bytes']} fill ticks={stats['pcm_ticks']} "
          f"reverb bytes={stats['reverb_bytes']} transfers={stats['reverb_imports']}/{stats['reverb_exports']} "
          f"lookup control={lookup} immutable maintenance bypass={immutable} "
          f"audit loads/saves={stats['audited_reads']}/{stats['audited_writes']}")
    heavy = (1049, 1070) if meta["mode"] == "Z" else (870, 900)
    trial = MIXER["read_trial"](path, audit, heavy, stack_floor=0x803D8000)
    config, flags, hashes = trial.identity
    trial.identity = config, flags & ~(0xF << 18), hashes
    return trial


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="+", type=Path)
    parser.add_argument("--paired", action="store_true")
    parser.add_argument("--audit", action="store_true")
    args = parser.parse_args()
    if args.paired and (args.audit or len(args.captures) % 2):
        parser.error("--paired requires complete timing pairs")
    trials = [load(path, args.audit) for path in args.captures]
    if args.paired:
        pairs = [MIXER["compare"](a, b) for a, b in zip(trials[::2], trials[1::2])]
        if len(pairs) > 1:
            MIXER["paired_summary"](pairs)
