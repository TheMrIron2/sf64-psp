"""Add only HUD and radio scopes to a prepared native HUD trial."""

from pathlib import Path
import sys


generated = Path(sys.argv[1]) / "actor-hooks"
widgets = "--widgets" in sys.argv[2:]


def edit(file, *pairs):
    path = generated / f"{file}.c"
    source = path.read_text()
    for old, new in pairs:
        if source.count(old) != 1:
            raise ValueError(f"{path}: unexpected hook count for {old!r}")
        source = source.replace(old, new)
    path.write_text(source)


def bracket(call, scope, resume='PSP_COMMAND_SOURCE_HUD'):
    return call, f"""{{
        const int measure = gPaceActive;
        if (measure) PSP_COMMAND_SOURCE_MARK(gMasterDisp++, {scope});
        const Gfx* first = gMasterDisp;
        unsigned start = measure ? sceKernelGetSystemTimeLow() : 0;
        {call}
        if (measure) {{
            FxRecorded({scope}, gMasterDisp - first, sceKernelGetSystemTimeLow() - start);
            PSP_COMMAND_SOURCE_MARK(gMasterDisp++, {resume});
        }}
    }}"""


includes = '''#include "PR/ultratypes.h"
#include "src/psp/command_source.h"
#include "experiments/frame-pacing/trace.h"
extern void FxRecorded(unsigned scope, unsigned commands, unsigned us);

'''
edit("fox_hud", ('#include "global.h"', includes + '#include "global.h"'),
     *[bracket(call, scope) for scope, call in enumerate([
         """if (gPlayState != PLAY_PAUSE) {
        HUD_Radar();
    }""",
         "HUD_BoostGauge_Draw(246.0f, 28.0f);", "HUD_BombCounter_Draw(250.0f, 38.0f);",
         "HUD_Shield_GoldRings_Score(24.0f, 30.0f);",
         "HUD_LivesCount2_Draw(248.0f, 11.0f, gLifeCount[gPlayerNum]);",
     ], 21)])

radio = generated / "fox_radio.c"
source = radio.read_text() if widgets else Path("src/engine/fox_radio.c").read_text()
radio.write_text(includes + source)
if widgets:
    old = """        Radio_Portrait_Draw();
        Radio_TextBox_Draw();

#ifdef TARGET_PSP
        Radio_PspGameplayGroupBegin();
#endif"""
    new = ("        " + bracket("Radio_Portrait_Draw();", 20)[1] + "\n        " +
           bracket("Radio_TextBox_Draw();", 27)[1] + old[old.index("\n\n#ifdef"):])
    edit("fox_radio", (old, new))
    edit("fox_hud", bracket("HUD_Score_Draw(xPos, yPos);", 26, 24))
edit("fox_radio", bracket(
    """gMsgCharIsPrinting =
            Message_DisplayText(&gMasterDisp, gRadioMsg, printPosX, gRadioPrintPosY, gRadioMsgCharIndex);""", 19))

signature = "void sceGuDrawArray(int prim, int vtype, int count, const void* indices, const void* vertices) {"
edit("gfx_psp_gu_device", (signature, """unsigned fxDraws, fxTriangles, fxSprites;
unsigned FxListPos(void) { return (unsigned)gu_list->current; }

""" + signature + """
    fxDraws++;
    if (prim == GU_TRIANGLES) fxTriangles += count / 3;
    if (prim == GU_TRIANGLE_STRIP && count >= 3) fxTriangles += count - 2;
    if (prim == GU_SPRITES) fxSprites += count / 2;"""))
edit("gfx_psp_backend_gu",
     ("    return PspGfxGuTexture_Find(request, result);", """    extern unsigned fxFinds, fxHits;
    int hit = PspGfxGuTexture_Find(request, result);
    fxFinds++;
    fxHits += !!hit;
    return hit;"""),
     ("    return PspGfxGuTexture_Create(request, result);", """    extern unsigned fxCreates;
    fxCreates++;
    return PspGfxGuTexture_Create(request, result);"""))

audit = '#include "experiments/actor-geometry/audit.inc.c"'
detail = Path("experiments/native-fx/detail.inc.c").read_text().replace("FX_SCOPES = 640", "FX_SCOPES = 28" if widgets else "FX_SCOPES = 26")
edit("gfx_psp_dl",
     (audit, audit + "\n" + detail),
     ("    ActorAudit_Frame();", "    ActorAudit_Frame();\n    if (gPaceActive) census_begin(ctx);"),
     ("    psp_gfx_dl_run_internal(ctx, dl, 0);",
      "    psp_gfx_dl_run_internal(ctx, dl, 0);\n    if (gPaceActive) census_mark(ctx, 0);"),
     ("if (gPaceActive) Pace_TitaniaSource(PSP_COMMAND_SOURCE_TAG_ID(cmd->words.w1));",
      """if (gPaceActive) {
                unsigned source = PSP_COMMAND_SOURCE_TAG_ID(cmd->words.w1);
                Pace_TitaniaSource(source);
                census_mark(ctx, source);
            }"""))

trace = Path("experiments/frame-pacing/trace.inc.c").read_text()
if "--fortuna" in sys.argv[2:]:
    old = "            sPaceLevel = LEVEL_BOLSE;"
    assert trace.count(old) == 1
    trace = trace.replace(old, "            sPaceLevel = options & (1u << 19) ? LEVEL_FORTUNA : LEVEL_BOLSE;")
edit("renderer_bridge", ('#include "experiments/frame-pacing/trace.inc.c"',
     trace.replace("    Pace_GeSaveImages();", "    extern void Census_Save(void);\n    Census_Save();\n    Pace_GeSaveImages();")))
