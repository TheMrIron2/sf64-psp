"""Generate the order preserving Macbeth run trial."""
from pathlib import Path
import subprocess
import sys

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/native-fx/baseline.py", str(out)], check=True)
path = out / "fox_edisplay.c"
data = path.read_text()
start = "        s32 pass, slot;"
call = "                    Effect_DrawOnRails(effect, arg0);"
last = "                PSP_EFFECT_TYPE_MARK(gMasterDisp++, PSP_EFFECT_TYPE_END);\n            }"
assert data.count(start) == data.count(call) == data.count(last) == 1
data = data.replace(start, start + """
        int debrisRun = 0;
        int macbeth = (Pace_ActorOptions() & (1u << 20)) && gCurrentLevel == LEVEL_MACBETH && arg0 > 0;""")
data = data.replace(call, """                    if (macbeth && effect->obj.id == OBJ_EFFECT_357 && effect->alpha == 0 &&
                        effect->info.unk_14 != -1) {
                        if (!debrisRun) RCP_SetupDL(&gMasterDisp, SETUPDL_29);
                        debrisRun = 1;
                        Boss_SetMatrix(&effect->obj, 0);
                        Graphics_SetScaleMtx(effect->scale2);
                        if (effect->index & 1) {
                            gSPDisplayList(gMasterDisp++, aDebris1DL);
                        } else {
                            gSPDisplayList(gMasterDisp++, aDebris2DL);
                        }
                    } else {
                        if (debrisRun) RCP_SetupDL(&gMasterDisp, SETUPDL_64);
                        debrisRun = 0;
                        if (macbeth && effect->obj.id == OBJ_EFFECT_ELECTRIC_ARC && effect->info.unk_14 != -1) {
                            Boss_SetMatrix(&effect->obj, 0);
                            Effect_ElectricArc_Draw(effect);
                        } else {
                            Effect_DrawOnRails(effect, arg0);
                        }
                    }""")
data = data.replace(last, last + """
            if (debrisRun) RCP_SetupDL(&gMasterDisp, SETUPDL_64);
            debrisRun = 0;""")
path.write_text(data)
