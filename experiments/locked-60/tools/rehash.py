"""Refresh the source hashes in the asset registry, after reviewing the changed game sources"""
from pathlib import Path
import hashlib
import re
import subprocess

registry = Path("src/psp/gfx/native_assets.json")
text = registry.read_bytes().decode()
for name in subprocess.run(["git", "diff", "HEAD", "--name-only"], capture_output=True, text=True).stdout.split():
    if name.endswith((".c", ".h")) and Path(name).exists():
        digest = hashlib.sha256(Path(name).read_bytes()).hexdigest()
        text, count = re.subn(rf'("{re.escape(name)}": ")[0-9a-f]{{64}}', lambda m: m[1] + digest, text)
        if count:
            print(name, count)
registry.write_bytes(text.encode())
