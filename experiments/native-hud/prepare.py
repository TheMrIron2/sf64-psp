"""Build the native HUD trial from generated copies of the PSP sources."""

from pathlib import Path
import re
import subprocess
import sys


def replace_once(source, old, new):
    if source.count(old) != 1:
        raise ValueError(f"Unexpected hook count for {old!r}")
    return source.replace(old, new)


if len(sys.argv) not in (2, 3) or (len(sys.argv) == 3 and sys.argv[2] != "--glyphs-only"):
    raise SystemExit("usage: prepare.py BUILD_DIR [--glyphs-only]")

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)

path = Path("src/engine/fox_message.c")
message = replace_once(path.read_text(), '#include "global.h"',
                       '#include "global.h"\n#include "experiments/frame-pacing/trace.h"')
message = replace_once(message, "nativeGlyphs = gGameState",
                       "nativeGlyphs = (Pace_ActorOptions() & (1u << 21)) && gGameState")
(out / path.name).write_text(message)

if len(sys.argv) == 3 and sys.argv[2] == "--glyphs-only":
    sys.exit()

path = Path("src/engine/fox_hud.c")
hud = path.read_text()
functions = {
    "TextureRect_CI8_2", "HUD_MsgWindowBg_Draw", "HUD_RadarWindowFrame_Draw",
    "HUD_ShieldGaugeEdgeRight_Draw", "HUD_ShieldGaugeEdgeLeft_Draw",
    "HUD_ShieldGaugeFrame_Draw", "HUD_ShieldGaugeBars_Draw", "HUD_BoostGaugeFrame_Draw",
    "HUD_BoostGaugeOverheat_Draw", "HUD_BoostGaugeCool_Draw", "HUD_LivesCount2_Draw",
    "HUD_RadarMarks_Update", "HUD_VS_X_Draw", "HUD_BombCounter_Draw", "HUD_Score_Draw",
}
found = set()

def convert_rectangles(match):
    name = match[1]
    code = match[0]
    if name not in functions:
        return code
    found.add(name)
    if name == "TextureRect_CI8_2":
        return replace_once(code, "    gDPPipeSync", """    if (HudNative_Record(gfxP, texture, palette, HUD_RECT_CI8, tWidth, tHeight,
                         xPos, yPos, xScale, yScale, xWidth, yWidth)) {
        return;
    }
    gDPPipeSync""")
    return re.sub(r"\bLib_TextureRect_(IA8_MirX|IA8|CI4|CI8)\(", r"HudNative_\1(", code)

hud = re.sub(r"^(?:void|s32) (\w+)\([^;]*?\) \{\n.*?^}", convert_rectangles, hud,
             flags=re.MULTILINE | re.DOTALL)
assert found == functions, functions - found
hud = replace_once(hud, '#include "global.h"', '''#include "global.h"
#define HUD_NATIVE_GAUGES
#include "experiments/native-hud/record.inc.c"''')
(out / path.name).write_text(hud)

path = Path("src/engine/fox_std_lib.c")
std = path.read_text()
begin = std.index("void Graphics_DisplayHUDNumber(")
end = std.index("\nu8* sSmallNumberTex", begin)
std = std[:begin] + std[begin:end].replace("Lib_TextureRect_CI4(", "HudNative_CI4(") + std[end:]
std = replace_once(std, '#include "global.h"', '''#include "global.h"
#include "experiments/native-hud/record.inc.c"''')
(out / path.name).write_text(std)

path = out / "gfx_psp_dl.c"
dl = path.read_text()
start = dl.index("static void psp_gfx_dl_handle_texture_rectangle(")
end = dl.index("static void psp_gfx_dl_handle_set_primitive_color(", start)
old = dl[start:end]
local = old.index("    float x0;")
params = old.index("    float s1;")
guard = old.index("    if ((psp_gfx_dl_opcode(half1)")
rest = old.index("#if PSP_GFX_BACKEND_GU\n    if (sprites", guard)
shared = """static __attribute__((noinline)) void psp_gfx_dl_draw_texture_rectangle(
    PspGfxDlContext* ctx, s32 x0Raw, s32 y0Raw, s32 x1Raw, s32 y1Raw,
    float s0, float t0, float dsdx, float dtdy, int flip) {
    float x0, y0, x1, y1;
"""
dl = dl[:start] + shared + old[params:guard] + old[rest:] + old[:local] + old[guard:rest] + """    psp_gfx_dl_draw_texture_rectangle(ctx, x0Raw, y0Raw, x1Raw, y1Raw,
                                      s0, t0, dsdx, dtdy, flip);
}

""" + dl[end:]
decode = """    float s0 = (s16)(half1->words.w1 >> 16) / 32.0f;
    float t0 = (s16)half1->words.w1 / 32.0f;
    float dsdx = (s16)(half2->words.w1 >> 16) / 1024.0f;
    float dtdy = (s16)half2->words.w1 / 1024.0f;
"""
dl = replace_once(dl, "    psp_gfx_dl_draw_texture_rectangle(ctx, x0Raw", decode +
                  "    psp_gfx_dl_draw_texture_rectangle(ctx, x0Raw")
anchor = '#include "src/psp/gfx/gfx_psp_native_assets.inc.c"'
dl = replace_once(dl, anchor, '''#if PSP_GFX_BACKEND_GU
#include "experiments/native-hud/submit.inc.c"
#endif

''' + anchor)
anchor = "#if PSP_GFX_BACKEND_GU && !defined(WORLD_GE_LEGACY)\n        if ((cmd->words.w0"
dl = replace_once(dl, anchor, """#if PSP_GFX_BACKEND_GU
        if ((cmd->words.w0 & HUD_RECT_MASK) == HUD_RECT_TAG &&
            PspGfxBackend_IsGu()) {
            if (ctx->stats.commandCount + HUD_RECT_COMMANDS - 1 > PSP_GFX_DL_MAX_COMMANDS) {
                ctx->stats.commandLimitHit++;
                return 0;
            }
            HudNative_Submit(ctx, cmd);
            ctx->stats.commandCount += HUD_RECT_COMMANDS - 1;
            pc = cmd + HUD_RECT_COMMANDS;
            continue;
        }
#endif
""" + anchor)
path.write_text(dl)
