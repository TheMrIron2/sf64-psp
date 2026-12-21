"""Measure reuse of the current single GU sublist on unchanged Macbeth tasks."""
from pathlib import Path
import subprocess
import sys

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)


def edit(data, before, after):
    assert data.count(before) == 1, before
    return data.replace(before, after)


p = out / "fox_game.c"
text = p.read_text()
entry = "void Game_Update(void) {"
text = edit(text, entry, Path("experiments/native-fx/quiet.inc.c").read_text() + "\n" + entry)
tag = "            gMasterDisp->words.w0 = PSP_HUD_SUBLIST_BEGIN;"
text = edit(text, tag, """            quietStart = gMasterDisp;
            quietBase = gGfxMtx;
            quietRadio = gRadioState == 0;
""" + tag)
tag = "            gMasterDisp->words.w0 = PSP_HUD_SUBLIST_END;"
text = edit(text, tag, """            if (gPaceActive && (Pace_ActorOptions() & (1u << 20))) {
                quietStart->words.w1 = quiet_revision();
            }
""" + tag)
p.write_text(text)
path = Path("src/psp/gfx/gfx_psp_dynafloor.inc.c")
text = path.read_text()
text = edit(text, "    u32 replayCommands;", "    u32 replayCommands;\n    u32 revision;")
text = edit(text, "    u32 epoch, generation, texEpoch;", """    u32 epoch, generation, texEpoch;
    u32 revision = pc[-1].words.w1;""")
text = edit(text, """        sHudSublistState.generation == generation && sHudSublistState.texEpoch == texEpoch &&
        sHudSublistState.widescreen == widescreen && sHudSublistState.quality == quality &&
        sHudSublistState.startPc == pc) {""", """        sHudSublistState.texEpoch == texEpoch &&
        sHudSublistState.widescreen == widescreen && sHudSublistState.quality == quality &&
        ((sHudSublistState.generation == generation && sHudSublistState.startPc == pc) ||
         (revision && revision == sHudSublistState.revision))) {
        if (generation != sHudSublistState.generation) {
            PACE_EVENT(PACE_SPIKE, 122, generation, revision, 0, 0);
            sHudSublistState.generation = generation;
            sHudSublistState.endPc = pc + (sHudSublistState.endPc - sHudSublistState.startPc);
            sHudSublistState.startPc = pc;
        }""")
text = edit(text, "        sHudSublistState.capturing = 1;", """        sHudSublistState.capturing = 1;
        sHudSublistState.revision = revision;""")
p = out / "gfx_psp_dl.c"
p.write_text(edit(p.read_text(), '#include "src/psp/gfx/gfx_psp_dynafloor.inc.c"', text))
