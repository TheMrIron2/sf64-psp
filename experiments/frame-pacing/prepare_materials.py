"""Test a second cache for streamed meshes without changing production allocation."""
from pathlib import Path
import subprocess
import sys

from prepare_arena import replace


def prepare(build):
    out = build / "actor-hooks"
    subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)
    file = out / "gfx_psp_retained_mesh.inc.c"
    code = replace(file.read_text(), "    int replayStream = sRetainedReplayPending;", """
    PspGfxRetainedSpanCache* spans = program->spanCache;
    int replayStream = sRetainedReplayPending;
    if (stream && !lighting && spans && program->count >= 5 && program->count <= 32 &&
        (Pace_ActorOptions() & 1)) {
        static PspGfxRetainedSpanCache alternate[44];
        static const PspGfxRetainedProgram* owners[2];
        unsigned bank = program->count > 12;
        PspGfxRetainedSpanCache* other = alternate + (bank ? 12 : 0);
        if (owners[bank] != program) {
            for (i = 0; i < program->count; i++) {
                other[i].valid = 0;
                other[i].complete = spans[i].complete;
                other[i].needsExternalPalette = spans[i].needsExternalPalette;
            }
            owners[bank] = program;
        }
        spans = other;
    }""")
    code = replace(code, "program->spanCache ? &program->spanCache[i] : NULL", "spans ? &spans[i] : NULL")
    file.write_text(code)


if __name__ == "__main__":
    prepare(Path(sys.argv[1]))
