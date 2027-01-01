"""Generate a separate two-window actor and producer diagnostic."""
from pathlib import Path
import re
import subprocess
import sys

from prepare_arena import replace


def prepare(build):
    out = build / "actor-hooks"
    subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)
    file = out / "renderer_bridge.c"
    trace = Path("experiments/frame-pacing/trace.inc.c").read_text()
    capture = Path("experiments/ge-optimisation/capture.inc.c").read_text()
    capture = replace(capture, "sGeTick % ACTOR_AUDIT_STRIDE == 0", "Workload_Window(sGeTick)")
    trace = replace(trace, '#include "experiments/ge-optimisation/capture.inc.c"', """
int Workload_Window(unsigned tick) {
    if (sPaceMode == 'B') return tick >= 870 && tick < 900;
    return sPaceMode == 'K' && tick >= 732 && tick < 758;
}
""" + capture)
    file.write_text(replace(file.read_text(), '#include "experiments/frame-pacing/trace.inc.c"', trace))

    file = out / "fox_edisplay.c"
    code = replace(file.read_text(), "gGameFrameCount % ACTOR_AUDIT_STRIDE == 0", "workload")
    code = replace(code, "void Object_DrawAll(s32 cullDirection) {", """extern int Workload_Window(unsigned tick);
void Object_DrawAll(s32 cullDirection) {
    int workload = Pace_TitaniaAudit() && Workload_Window(gGameFrameCount);
    unsigned start = 0, group = 0, visits = 0;
    Gfx* first = NULL;""")
    code = replace(code, "Gfx* packet = gMasterDisp++;", "Gfx* packet = gMasterDisp++; visits++;")
    code = replace(code, "                Scenery360_Draw(scenery360);",
                   "                ACTOR_AUDIT_MARK(scenery360->obj.id);\n                Scenery360_Draw(scenery360);")
    for name in ("SCENERY", "BOSS", "SPRITE", "ACTOR", "ITEM", None):
        anchor = (f"    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_{name});" if name else
                  "}\n\nvoid Effect_DrawAll(s32 arg0) {")
        code = replace(code, anchor, """    if (workload) {
        if (group) PACE_EVENT(PACE_SPIKE, 1, group, visits, gMasterDisp - first - visits,
                              sceKernelGetSystemTimeLow() - start);
        group++;
        visits = 0;
        first = gMasterDisp;
        start = sceKernelGetSystemTimeLow();
    }
""" + anchor)
    file.write_text(code)

    file = out / "gfx_psp_dl.c"
    code = replace(file.read_text(), "    ActorAudit_Frame();", """    ActorAudit_Frame();
    SceKernelThreadRunStatus start = { .size = sizeof(start) };
    if (sActorAuditActive) sceKernelReferThreadRunStatus(0, &start);
    const volatile PspDebugProfilerRegs* regs = gPaceActive ? sceKernelReferThreadProfiler() : NULL;
    unsigned cpu = 0, mem = 0, internal = 0, imiss = 0, dmiss = 0, wb = 0;
    if (regs) {
        cpu = regs->cpuck;
        mem = regs->memory;
        internal = regs->internal;
        imiss = regs->i_miss;
        dmiss = regs->d_miss;
        wb = regs->d_writeback;
    }
    unsigned begin = sceKernelGetSystemTimeLow();""")
    code = replace(code, "    sActorAuditActive = 0;", """    if (regs) {
        unsigned clocks = regs->cpuck - cpu;
        unsigned stalls = regs->memory - mem;
        unsigned cycles = regs->internal - internal;
        PACE_EVENT(PACE_SPIKE, 7, clocks, stalls, cycles, sceKernelGetSystemTimeLow() - begin);
        PACE_EVENT(PACE_SPIKE, 8, regs->i_miss - imiss, regs->d_miss - dmiss, regs->d_writeback - wb, 0);
    }
    if (sActorAuditActive) {
        unsigned elapsed = sceKernelGetSystemTimeLow() - begin;
        SceKernelThreadRunStatus end = { .size = sizeof(end) };
        int rc = sceKernelReferThreadRunStatus(0, &end);
        PACE_EVENT(PACE_SPIKE, 2, elapsed, rc ? 0 : end.runClocks.low - start.runClocks.low,
                   end.intrPreemptCount - start.intrPreemptCount, end.threadPreemptCount - start.threadPreemptCount);
    }
    sActorAuditActive = 0;""")
    audit = Path("experiments/actor-geometry/audit.inc.c").read_text()
    a = audit.index("    return sActorAuditSource", audit.index("int ActorAudit_TracksSource"))
    b = audit.index("\n}", a)
    code = replace(code, '#include "experiments/actor-geometry/audit.inc.c"', audit[:a] + "    return 1;" + audit[b:])
    code = replace(code, "            pc = psp_effect_batch_dispatch(ctx, cmd, depth);", """
            unsigned at = sActorAuditActive ? sceKernelGetSystemTimeLow() : 0;
            pc = psp_effect_batch_dispatch(ctx, cmd, depth);
            if (sActorAuditActive) PACE_EVENT(PACE_SPIKE, 5, cmd->words.w0 & PSP_EFFECT_SUB_MASK, pc - cmd,
                                             sceKernelGetSystemTimeLow() - at, sActorAuditSource);""")
    dyn = Path("src/psp/gfx/gfx_psp_dynafloor.inc.c").read_text()
    dyn = replace(dyn, "    if (count1 || count2) {", """    if (sActorAuditActive)
        PACE_EVENT(PACE_SPIKE, 6, count1 / 6, count2 / 6, fbCount, 0);
    if (count1 || count2) {""")
    a, b = dyn.index("int psp_bolse_arc_render"), dyn.index("static void psp_bolse_ground_load_tex")
    part = dyn[a:b]
    exits = iter(range(20))
    part = re.sub(r'return ([01]);', lambda m:
                  f'{{ if (sActorAuditActive) PACE_EVENT(PACE_SPIKE, 3, {next(exits)}, {m[1]}, 0, 0); {m[0]} }}', part)
    code = replace(code, '#include "src/psp/gfx/gfx_psp_dynafloor.inc.c"', dyn[:a] + part + dyn[b:])
    file.write_text('#include <pspkernel.h>\n' + code)
    file = out / "gfx_psp_retained_mesh.inc.c"
    code = replace(file.read_text(), '    if (boundsResult == RETAINED_CULL) {', '''    if (boundsResult == RETAINED_CULL) {
        ActorAudit_Outcome("culled");''')
    code = replace(code, '        if (!hit) {', '''        if (sActorAuditCall) {
            PACE_EVENT(PACE_SPIKE, 4, sActorAuditSource, hit, vertexCount, indexCount);
        }
        if (!hit) {''')
    file.write_text(code)


if __name__ == "__main__":
    prepare(Path(sys.argv[1]))
