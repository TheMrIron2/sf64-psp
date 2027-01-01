#!/usr/bin/env python3
"""Exercise the actual GU ownership code with a scripted display controller."""

from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
device = (root / "src/psp/gfx/gfx_psp_gu_device.c").read_text()
queue = device[device.index("static int psp_gfx_gu_wait_for_display"):device.index("int PspGfxGuDevice_Init")]
present = device[device.index("int PspGfxGuDevice_Present"):device.index("void PspGfxGuDevice_Shutdown")]
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)
    (path / "queue.h").write_text(queue + present)
    subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-I", tmp,
                    str(Path(__file__).with_suffix(".c")), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True)
