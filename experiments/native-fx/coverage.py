"""Verify retained selection after updating reviewed source digests."""
import hashlib
import json
from pathlib import Path
import sys

before, after = map(Path, sys.argv[1:])
for name in ("native_assets.json", "retained_assets.json"):
    old, new = (json.loads((root / name).read_text()) for root in (before, after))
    changed = set()
    for a, b in zip(old, new):
        if a == b:
            continue
        assert name == "retained_assets.json"
        previous, current = a["source_sha256"], b["source_sha256"]
        assert previous.keys() == current.keys()
        for source, digest in current.items():
            if digest != previous[source]:
                assert source in ("src/engine/fox_edisplay.c", "src/overlays/ovl_i3/fox_aq.c",
                                  "src/overlays/ovl_i5/fox_ma.c")
                assert hashlib.sha256(Path(source).read_bytes()).hexdigest() == digest
                previous[source] = digest
                changed.add(source)
    assert old == new
    print(name, len(new), "entries unchanged except", sorted(changed))
