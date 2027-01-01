"""Measure unchanged producer output on consecutive single view tasks."""
from pathlib import Path
import runpy

out = runpy.run_path("experiments/native-fx/detail.py")["out"]
calls = ["Radio_Draw();", "HUD_Draw();", "HUD_BoostGauge_Draw(246.0f, 28.0f);",
         "HUD_BombCounter_Draw(250.0f, 38.0f);", "HUD_Shield_GoldRings_Score(24.0f, 30.0f);",
         "HUD_LivesCount2_Draw(248.0f, 11.0f, gLifeCount[gPlayerNum]);",
         "HUD_Score_Update(xPos, yPos);", "HUD_PlayerShieldGauge_Draw(20.0f, 18.0f);",
         "HUD_GoldRings_Draw();"]
for unit in ("fox_game", "fox_hud"):
    p = out / (unit + ".c")
    data = p.read_text()
    include = '#include "global.h"'
    helpers = Path("experiments/native-fx/hud.inc.c").read_text() if unit == "fox_game" else (
        '#include "experiments/frame-pacing/trace.h"\nextern void HudCompare(int, Gfx*, Mtx*, unsigned);')
    assert data.count(include) == 1
    data = data.replace(include, include + "\n" + helpers)
    for i, call in enumerate(calls):
        if (unit == "fox_game") != (i < 2):
            continue
        pos = data.rindex(call)
        data = data[:pos] + f"""{{
        Gfx* first = gMasterDisp;
        Mtx* base = gGfxMtx;
        unsigned start = sceKernelGetSystemTimeLow();
        {call}
        if (gPaceActive) HudCompare({i}, first, base, sceKernelGetSystemTimeLow() - start);
    }}""" + data[pos + len(call):]
    if unit == "fox_game":
        begin = "gMasterDisp->words.w0 = PSP_HUD_SUBLIST_BEGIN;"
        end = "gMasterDisp->words.w0 = PSP_HUD_SUBLIST_END;"
        assert data.count(begin) == data.count(end) == 1
        data = data.replace(begin, """sequence++;
            hudStart = gMasterDisp;
            hudBase = gGfxMtx;
            """ + begin).replace(end, "if (gPaceActive) HudCompare(9, hudStart, hudBase, 0);\n            " + end)
        data = data.replace("static unsigned sequence;", "static unsigned sequence; static Gfx* hudStart; static Mtx* hudBase;")
    p.write_text(data)
p = out / "renderer_bridge.c"
p.write_text(p.read_text().replace("    Census_Save();", "    extern void HudSave(void); HudSave(); Census_Save();"))
p = out / "gfx_psp_dl.c"
p.write_text(p.read_text() + r"""
void HudSave(void) {
    extern void HudResults(unsigned, unsigned*);
    FILE* f = fopen("host0:/hud.csv", "w");
    if (!f) return;
    fprintf(f, "id,visits,adjacent,changed,overflow,generated,us\n");
    for (unsigned i = 0; i < 10; i++) {
        unsigned r[6];
        HudResults(i, r);
        fprintf(f, "%u,%u,%u,%u,%u,%u,%u\n", i, r[0], r[1], r[2], r[3], r[4], r[5]);
    }
    fclose(f);
}
""")
