"""Instrument generated copies only."""
from pathlib import Path
import subprocess
import sys

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/native-fx/baseline.py", str(out)], check=True)


def edit(unit, *pairs):
    path = out / (unit + ".c")
    if unit in ("fox_beam", "fox_hud", "fox_radio"):
        data = '#include "PR/ultratypes.h"\n#include "src/psp/command_source.h"\n' + Path("src/engine", path.name).read_text()
    else:
        data = path.read_text()
    head = ""
    if unit == "fox_hud":
        head, data = data.split("void HUD_SinglePlayer(void) {")
        head += "void HUD_SinglePlayer(void) {"
    for old, new in pairs:
        if data.count(old) != 1:
            raise ValueError((unit, old))
        data = data.replace(old, new)
    path.write_text(head + data)


def bracket(call, tag, resume=16):
    return call, f"PSP_COMMAND_SOURCE_MARK(gMasterDisp++, {tag}); {call}\n    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, {resume});"


edit("fox_edisplay", ("void Effect_DrawAll(s32 arg0)", """#undef PSP_EFFECT_TYPE_MARK
#define PSP_EFFECT_TYPE_MARK(p,id) PSP_COMMAND_SOURCE_MARK(p, (id) == PSP_EFFECT_TYPE_END ? 12 : (id) - 200)
void Effect_DrawAll(s32 arg0)"""))
edit("fox_beam", bracket("PlayerShot_Draw(&gPlayerShots[i]);", "64 + gPlayerShots[i].obj.id", 11))
edit("fox_game", bracket("Radio_Draw();", 17), bracket("HUD_Draw();", 18),
     ("PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_HUD);",
      "PSP_COMMAND_SOURCE_MARK(gMasterDisp++, 16);"))
edit("fox_radio", bracket("gMsgCharIsPrinting =\n            Message_DisplayText(&gMasterDisp, gRadioMsg, printPosX, gRadioPrintPosY, gRadioMsgCharIndex);", 19, 17),
     bracket("""        Radio_Portrait_Draw();
        Radio_TextBox_Draw();

#ifdef TARGET_PSP
        Radio_PspGameplayGroupBegin();
#endif""", 20, 17))
edit("fox_hud", *(bracket(call, i, 18) for i, call in enumerate([
    "HUD_Radar();", "HUD_BoostGauge_Draw(246.0f, 28.0f);", "HUD_BombCounter_Draw(250.0f, 38.0f);",
    "HUD_Shield_GoldRings_Score(24.0f, 30.0f);", "HUD_LivesCount2_Draw(248.0f, 11.0f, gLifeCount[gPlayerNum]);"], 21)))
edit("gfx_psp_dl", ('#include "experiments/actor-geometry/audit.inc.c"',
     '#include "experiments/actor-geometry/audit.inc.c"\n' + Path("experiments/native-fx/census.inc.c").read_text()),
     ("    ActorAudit_Frame();", "    ActorAudit_Frame();\n    if (gPaceActive) census_begin(ctx);"),
     ("    psp_gfx_dl_run_internal(ctx, dl, 0);", """    psp_gfx_dl_run_internal(ctx, dl, 0);
    if (gPaceActive) census_mark(ctx, 0);"""),
     ("if (gPaceActive) Pace_TitaniaSource(PSP_COMMAND_SOURCE_TAG_ID(cmd->words.w1));",
      "if (gPaceActive) census_mark(ctx, PSP_COMMAND_SOURCE_TAG_ID(cmd->words.w1));"),
     ("ctx->stats.vertexCount += count;\n#endif", "ctx->stats.vertexCount += count;\n#else\n    ctx->stats.vertexCount += count;\n#endif"))
trace = Path("experiments/frame-pacing/trace.inc.c").read_text()
edit("renderer_bridge", ('#include "experiments/frame-pacing/trace.inc.c"',
     trace.replace("    Pace_GeSaveImages();", "    extern void Census_Save(void);\n    Census_Save();\n    Pace_GeSaveImages();")))
