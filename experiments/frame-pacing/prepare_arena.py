#!/usr/bin/env python3
"""Compare the original and current free paths with the same three surfaces."""

from pathlib import Path
import subprocess
import sys

BASE = "531574f206f86e274461d85e32c169f01c9ba761"
TEXTURE = "src/psp/gfx/gfx_psp_gu_texture.c"


def legacy():
    code = subprocess.check_output(["git", "show", f"{BASE}:{TEXTURE}"], text=True)
    start = code.index("static void psp_gfx_gu_texture_arena_coalesce(void);")
    end = code.index("static int psp_gfx_gu_texture_dimensions", start)
    return code[start:end].replace("psp_gfx_gu_texture_arena_free", "legacy_free")


def replace(code, old, new):
    if code.count(old) != 1:
        raise ValueError(f"Expected one occurrence of {old}")
    return code.replace(old, new)


def prepare(build):
    out = build / "actor-hooks"
    subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)
    (build / "arena.mk").write_text("$(eval $(call actor_hook,src/psp/gfx/gfx_psp_gu_texture))\n")
    code = Path(TEXTURE).read_text()
    start = code.index("static int psp_gfx_gu_texture_arena_free(")
    code = code[:start] + legacy() + code[start:]
    code = replace(code, "void PspGfxGuTexture_BeginFrame(void) {", """void PspGfxGuTexture_BeginFrame(void) {
    paceFrees = paceFreeUs = paceReserves = paceReserveUs = 0;""")
    code = replace(code, "            psp_gfx_gu_texture_arena_free(entry->arenaOffset);", """
            unsigned at = sceKernelGetSystemTimeLow();
            if (Pace_ActorOptions() & 1u) legacy_free(entry->arenaOffset);
            else psp_gfx_gu_texture_arena_free(entry->arenaOffset);
            paceFreeUs += sceKernelGetSystemTimeLow() - at;
            paceFrees++;""")
    code = replace(code, "        index = psp_gfx_gu_texture_reserve_entry(", """        unsigned at = sceKernelGetSystemTimeLow();
        index = psp_gfx_gu_texture_reserve_entry(""")
    code = replace(code, "                                                 &arenaAllocated);", """                                                 &arenaAllocated);
        paceReserveUs += sceKernelGetSystemTimeLow() - at;
        paceReserves++;""")
    counters = "unsigned paceFrees, paceFreeUs, paceReserves, paceReserveUs;\n"
    (out / Path(TEXTURE).name).write_text('#include "experiments/frame-pacing/trace.h"\n' + counters + code)
    bridge = out / "renderer_bridge.c"
    bridge.write_text("extern " + counters + replace(bridge.read_text(),
        "PACE_EVENT(PACE_FRONTEND_END, taskIndex, 0, 0, 0, 0);",
        "PACE_EVENT(PACE_FRONTEND_END, taskIndex, paceFrees, paceFreeUs, paceReserves, paceReserveUs);"))


if __name__ == "__main__":
    prepare(Path(sys.argv[1]))
