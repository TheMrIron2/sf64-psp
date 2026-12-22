"""Add the stable portrait trial to the persistent score image"""

from pathlib import Path
import runpy

base = runpy.run_path("experiments/native-hud/score.py")
out, edit = base["out"], base["edit"]
path = out / "fox_radio.c"
path.write_text('#include "experiments/frame-pacing/trace.h"\n' + Path("src/engine/fox_radio.c").read_text())
anchor = """        if (mirror) {
            for (i = 0, j = 0; i < 2; i++, j += 44 * 20) {"""
edit("fox_radio", anchor, """        f32 y = gRadioPortraitPosY + 20.0f + sp38;
        if ((Pace_ActorOptions() & (1u << 16)) && PspRenderer_UsesGu() &&
            gGameState == GSTATE_PLAY && gCamCount == 1 && !gVersusMode &&
            !mirror && gRadioPortraitScaleY == 1.0f &&
            portraitPosX >= 0.0f && portraitPosX < 460.0f && y >= 0.0f && y < 460.0f) {
            s32 x0 = (s32)(portraitPosX * 4.0f);
            s32 y0 = (s32)(y * 4.0f);
            gMasterDisp[0].words.w0 = 0x004c0000u;
            gMasterDisp[0].words.w1 = (uintptr_t)radioPortraitTex;
            gMasterDisp[1].words.w0 = (x0 << 12) | y0;
            gMasterDisp[1].words.w1 = ((s32)((portraitPosX + 44.0f) * 4.0f) << 12) |
                                      (s32)((y + 44.0f) * 4.0f);
            gMasterDisp += 2;
        } else if (mirror) {
            for (i = 0, j = 0; i < 2; i++, j += 44 * 20) {""")
anchor = '#include "experiments/native-hud/submit.inc.c"'
edit("gfx_psp_dl", anchor, anchor + '\n#include "experiments/native-hud/portrait.inc.c"')
anchor = "        if ((cmd->words.w0 & HUD_RECT_MASK)"
edit("gfx_psp_dl", anchor, """        if (cmd->words.w0 == HUD_PORTRAIT_TAG && PspGfxBackend_IsGu()) {
            if (ctx->stats.commandCount == PSP_GFX_DL_MAX_COMMANDS) return 0;
            HudPortrait_Submit(ctx, cmd);
            ctx->stats.commandCount += HUD_PORTRAIT_COMMANDS - 1;
            pc = cmd + HUD_PORTRAIT_COMMANDS;
            continue;
        }
""" + anchor)
