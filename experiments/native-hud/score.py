"""Prepare the persistent score widget trial"""

from pathlib import Path
import runpy

out = runpy.run_path("experiments/native-hud/prepare.py")["out"]


def edit(unit, old, new):
    path = out / (unit + ".c")
    source = path.read_text()
    assert source.count(old) == 1, old
    path.write_text(source.replace(old, new))


anchor = "void HUD_Score_Draw(f32 x, f32 y) {"
edit("fox_hud", anchor, anchor + """
    if ((Pace_ActorOptions() & (1u << 17)) && PspRenderer_UsesGu() && gCamCount == 1 && !gVersusMode &&
        x == 24.0f && y == 30.0f && gHitCount >= 0 && gHitCount == gDisplayedHitCount) {
        gMasterDisp->words.w0 = 0x004b0000u;
        gMasterDisp->words.w1 = gHitCount % 1000;
        gMasterDisp++;
        return;
    }
""")
anchor = "static int psp_gfx_dl_run_internal(PspGfxDlContext* ctx, const Gfx* dl, u32 depth);"
edit("gfx_psp_dl", anchor, anchor + '\n#if PSP_GFX_BACKEND_GU\n#include "experiments/native-hud/score.inc.c"\n#endif')
anchor = "        if ((cmd->words.w0 & HUD_RECT_MASK)"
edit("gfx_psp_dl", anchor, """        if (cmd->words.w0 == HUD_SCORE_TAG && cmd->words.w1 < 1000 && PspGfxBackend_IsGu()) {
            HudScore_Submit(ctx, cmd->words.w1, depth);
            continue;
        }
""" + anchor)
anchor = "    sRadioGlyphLookupAttempted = 0;"
edit("gfx_psp_dl", anchor, anchor + "\n    sHudScoreIssued = 0;")
anchor = "void PspGfxBackendGu_DrawSprites("
edit("gfx_psp_backend_gu", anchor, '#include "experiments/native-hud/score-backend.inc.c"\n\n' + anchor)

anchor = "                    HUD_Draw();"
edit("fox_game", anchor, """                    if ((Pace_ActorOptions() & (1u << 19)) && gCurrentLevel == LEVEL_MACBETH) {
                        if (gGameFrameCount == 740) {
                            gHitCount = gDisplayedHitCount = 127;
                        }
                        if (gGameFrameCount == 750) gHitCount += 2;
                    }
""" + anchor)
