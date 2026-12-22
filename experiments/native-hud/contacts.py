"""Prepare the native radar contact trial"""

from pathlib import Path
import runpy

out = runpy.run_path("experiments/native-hud/prepare.py")["out"]


def replace_once(text, old, new):
    assert text.count(old) == 1, old
    return text.replace(old, new)


path = out / "fox_hud.c"
source = path.read_text()
entry = "s32 HUD_RadarMarks_Update(void) {"
source = replace_once(source, entry, '#include "experiments/native-hud/contact-record.inc.c"\n\n' + entry)
anchor = """    Matrix_Push(&gGfxMatrix);
    Matrix_Translate(gGfxMatrix, x1, y1, z1, MTXF_APPLY);"""
source = replace_once(source, anchor, """    bool nativeContacts = (Pace_ActorOptions() & HUD_CONTACT_TRIAL) && PspRenderer_UsesGu() &&
                          !gVersusMode && gCamCount == 1 &&
                          !__builtin_memcmp(gGfxMatrix, &gIdentityMatrix, sizeof(Matrix));
""" + anchor)
anchor = """        Matrix_Push(&gGfxMatrix);
        Matrix_Translate(gGfxMatrix, gRadarMarks[i].pos.x"""
source = replace_once(source, anchor, """        if (nativeContacts && HudContact_Record(&gRadarMarks[i], scale)) {
            gRadarMarks[i].enabled = false;
            continue;
        }

""" + anchor)
path.write_text(source)
path = out / "gfx_psp_dl.c"
source = path.read_text()
anchor = "static int psp_gfx_dl_run_internal(PspGfxDlContext* ctx, const Gfx* dl, u32 depth);"
source = replace_once(source, anchor, anchor + '\n#if PSP_GFX_BACKEND_GU\n#include "experiments/native-hud/contact-submit.inc.c"\n#endif')
anchor = "        if (PSP_HUD_GAUGES_MATCH(cmd->words.w0)"
source = replace_once(source, anchor, """        if (HUD_CONTACT_MATCH(cmd->words.w0) && PspGfxBackend_IsGu()) {
            pc = HudContact_Submit(ctx, cmd);
            continue;
        }
""" + anchor)
path.write_text(source)
