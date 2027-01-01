"""Generate a same image Aquas triangle stream trial."""
import subprocess
from pathlib import Path
import sys

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/native-fx/baseline.py", str(out)], check=True)
tags = "#define FX_BUBBLE 0x00546e00u\n#define FX_SILT 0x00546f00u\n"


def patch(unit, before, after):
    path = out / (unit + ".c")
    text = path.read_text()
    if text.count(before) != 1:
        raise ValueError(before)
    path.write_text(text.replace(before, after))


start = "void Effect_DrawOnRails(Effect* this, s32 arg1) {"
patch("fox_edisplay", start, tags + start + """
    if ((Pace_ActorOptions() & (1u << 20)) && gCurrentLevel == LEVEL_AQUAS &&
        arg1 > 0 && (this->obj.id == OBJ_EFFECT_BUBBLE || this->obj.id == OBJ_EFFECT_364) &&
        !(gControllerHold[3].button & (Z_TRIG | A_BUTTON)) && PspTitaniaDust_Enabled()) {
        Gfx* record = gMasterDisp;
        if (this->info.unk_14 == -1) this->obj.pos.y += gCameraShakeY;
        Boss_SetMatrix(&this->obj, 0);
        if (this->info.unk_14 == -1) this->obj.pos.y -= gCameraShakeY;
        Graphics_SetScaleMtx(this->scale2);
        record->words.w0 = (this->obj.id == OBJ_EFFECT_BUBBLE ? FX_BUBBLE : FX_SILT) | (u8)this->unk_4A;
        return;
    }""")
include = '#include "gfx_psp_titania_dust.inc.c"'
patch("gfx_psp_dl", include, include + "\n" + tags + Path("experiments/native-fx/aquas.inc.c").read_text())
call = "pc = psp_effect_batch_dispatch(ctx, cmd, depth);"
patch("gfx_psp_dl", call, """if ((cmd->words.w0 & PSP_EFFECT_SUB_MASK) >= FX_BUBBLE)
                pc = fx_triangles(ctx, cmd, depth);
            else """ + call)
trace = Path("experiments/frame-pacing/trace.inc.c").read_text()
patch("renderer_bridge", '#include "experiments/frame-pacing/trace.inc.c"',
      trace.replace("sPaceFirst = 3740;", """sPaceFirst = 3740;
            sGeImageTicks[0] = 3750;
            sGeImageTicks[1] = 3800;
            sGeImageTicks[2] = 3875;"""))
