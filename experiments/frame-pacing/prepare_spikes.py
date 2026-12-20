#!/usr/bin/env python3
"""Attribute long effect calls and texture conversions in a separate build."""

from pathlib import Path
import subprocess
import sys

from prepare_arena import TEXTURE, replace


def prepare(build):
    out = build / "actor-hooks"
    subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)
    (build / "spikes.mk").write_text("$(eval $(call actor_hook,src/psp/gfx/gfx_psp_gu_texture))\n")
    code = Path(TEXTURE).read_text()
    decode = "    psp_gfx_gu_texture_decode(request, uploadWidth, uploadHeight, psm, softenAlpha, (u8*) decodeData);"
    code = replace(code, decode, """    unsigned paceDecode = sceKernelGetSystemTimeLow();
""" + decode + """
    paceDecode = sceKernelGetSystemTimeLow() - paceDecode;
    if (paceDecode >= 500) {
        PACE_EVENT(PACE_SPIKE, paceDecode, (uintptr_t) request->pixels, uploadWidth, uploadHeight,
                   0x80000000u | request->format);
    }""")
    (out / Path(TEXTURE).name).write_text('#include "experiments/frame-pacing/trace.h"\n' + code)
    dl = out / "gfx_psp_dl.c"
    code = replace(dl.read_text(), "            ActorAuditCall actorCall;", """            ActorAuditCall actorCall;
            unsigned paceSource = sTitaniaSource;
            unsigned paceCall = gPaceActive && (paceSource == PSP_COMMAND_SOURCE_EFFECTS ||
                paceSource == PSP_COMMAND_SOURCE_SHOTS || paceSource == PSP_COMMAND_SOURCE_BOSS)
                ? sceKernelGetSystemTimeLow() : 0;""")
    code = replace(code, "            if (actorAudit) ActorAudit_Close(&actorCall, ctx);", """
            if (paceCall) {
                unsigned elapsed = sceKernelGetSystemTimeLow() - paceCall;
                if (elapsed >= 500) PACE_EVENT(PACE_SPIKE, elapsed, (uintptr_t) child, depth, paceSource, 0);
            }
            if (actorAudit) ActorAudit_Close(&actorCall, ctx);""")
    dl.write_text(code)


if __name__ == "__main__":
    prepare(Path(sys.argv[1]))
