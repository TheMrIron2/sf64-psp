"""Recreate the pre-integration producer in diagnostic copies."""
from pathlib import Path
import subprocess
import sys

out = Path(sys.argv[1])
subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)
path = out / "fox_edisplay.c"
data = path.read_text()
if "psp_draw_macbeth_effect" in data:
    start = data.index("#if defined(TARGET_PSP) && PSP_GFX_BACKEND_GU\n// Both draws")
    end = data.index("void Effect_DrawAllRange(", start)
    data = data[:start] + data[end:]
    data = data.replace("""        bool macbeth = gCurrentLevel == LEVEL_MACBETH && arg0 > 0;
        bool debrisRun = false;
""", "").replace("""                    if (macbeth) {
                        debrisRun = psp_draw_macbeth_effect(effect, arg0, debrisRun);
                    } else {
                        Effect_DrawOnRails(effect, arg0);
                    }""", "                    Effect_DrawOnRails(effect, arg0);").replace("""            if (debrisRun) {
                RCP_SetupDL(&gMasterDisp, SETUPDL_64);
                debrisRun = false;
            }
""", "")
    assert "debrisRun" not in data and "bool macbeth" not in data
    path.write_text(data)

# Allow the historical Aquas fixtures to use their original skeleton
data = Path("src/overlays/ovl_i3/fox_aq.c").read_text()
if "static void Aquas_SculpinDrawChain" in data:
    start = data.index("#ifdef TARGET_PSP\nstatic void Aquas_SculpinTransform")
    end = data.index("void Aquas_AqSculpin_Draw(", start)
    data = data[:start] + data[end:]
    start = data.index("#ifdef TARGET_PSP\n", data.index("void Aquas_AqSculpin_Draw("))
    end = data.index("#else\n", start) + len("#else\n")
    data = data[:start] + data[end:]
    data = data.replace("Aquas_AqSculpin_PostLimbDraw, this, gCalcMatrix);\n#endif",
                  "Aquas_AqSculpin_PostLimbDraw, this, gCalcMatrix);")
    assert "Aquas_SculpinDrawChain" not in data
(out / "fox_aq.c").write_text(data)
