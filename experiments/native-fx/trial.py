"""Generate an on rails run folding trial without per draw timers."""
from pathlib import Path
import subprocess
import sys

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/native-fx/baseline.py", str(out)], check=True)
path = out / "fox_edisplay.c"
data = path.read_text()
assert data.count("if (psp_effect_is_batched(this))") == 2
data = data.replace("if (psp_effect_is_batched(this))", """if (psp_effect_is_batched(this) ||
            ((Pace_ActorOptions() & (1u << 20)) && gCurrentLevel == LEVEL_MACBETH &&
             (this->obj.id == OBJ_EFFECT_357 || this->obj.id == OBJ_EFFECT_ELECTRIC_ARC)))""")
start = "        s32 pass, slot;"
end = "                PSP_EFFECT_TYPE_MARK(gMasterDisp++, PSP_EFFECT_TYPE_END);"
assert data.count(start) == data.count(end) == 1
data = data.replace(start, start + """
        int run = 0;
        int trial = (Pace_ActorOptions() & (1u << 20)) && gCurrentLevel == LEVEL_MACBETH &&
                    gLevelMode != LEVELMODE_ALL_RANGE && arg0 > 0;
        Gfx* first;""").replace("                effect = &gEffects[i];", """                effect = &gEffects[i];
                first = gMasterDisp;""")
data = data.replace(end, """                if (trial && effect->obj.id == OBJ_EFFECT_357 && gMasterDisp == first + 4 &&
                    (first[2].words.w1 == (u32)aDebris1DL || first[2].words.w1 == (u32)aDebris2DL)) {
                    if (run) {
                        first[-1] = first[1];
                        first[0] = first[2];
                        first[1] = first[3];
                        gMasterDisp -= 2;
                    }
                    run = 1;
                } else {
                    run = 0;
                }
""" + end)
path.write_text(data)
