"""Measure four independent Macbeth side tile bounds at presentation time."""
from pathlib import Path
import subprocess
import sys

out = Path(sys.argv[1]) / "actor-hooks"
subprocess.run([sys.executable, "experiments/native-fx/baseline.py", str(out)], check=True)


def edit(unit, *pairs):
    path = out / (unit + ".c")
    text = path.read_text()
    for before, after in pairs:
        if text.count(before) != 1:
            raise ValueError(before)
        text = text.replace(before, after)
    path.write_text(text)


(out / "fox_bg.c").write_text(Path("src/engine/fox_bg.c").read_text())
edit("fox_bg", ("""        gSPDisplayList(gMasterDisp++, dList);
        Matrix_Pop(&gGfxMatrix);
    }
}

static void Background_DrawWideZonessWater""", """        gSPDisplayList(gMasterDisp++, dList);
        if (dList == aMaGroundDL) gMasterDisp[-1].words.w0 |= 0x6200u | (side > 0) | ((z > 0) << 1);
        Matrix_Pop(&gGfxMatrix);
    }
}

static void Background_DrawWideZonessWater"""))

trace = Path("experiments/frame-pacing/trace.inc.c").read_text()
edit("renderer_bridge", ('#include "experiments/frame-pacing/trace.inc.c"', trace),
     ("    if (sPaceSaved || sPaceLevel < 0) return;", """    static int initialized;
    if (sPaceSaved || sPaceLevel < 0) return;
    if (gGameState == GSTATE_PLAY && gCurrentLevel == sPaceLevel && !gGameFrameCount) initialized = 1;
    if (!initialized) return;"""))

anchor = '#include "gfx_psp_titania_dust.inc.c"'
edit("gfx_psp_dl", (anchor, anchor + """

static unsigned sideSeen, sideCulled;
extern Gfx aMaGroundDL[];

static int __attribute__((noinline)) side_hidden(PspGfxDlContext* ctx, unsigned tile) {
    static const float pos[3] = {0, 0, 0};
    static const float ext[3] = {4001, 1, 6001};
    sideSeen |= 1u << tile;
    if (!(Pace_ActorOptions() & (1u << 21)) || !ctx->hasProjection || !ctx->hasModelview ||
        ctx->projection[3][3] != 0.0f || psp_gfx_dl_has_subviewport(ctx) ||
        ctx->hudCanvasScaleX != 1.0f || ctx->terrainDepthBias || psp_gfx_dl_depth_bias_enabled(ctx)) return 0;
    if (psp_gfx_dl_retained_classify_bounds_exact(pos, ext, (const n64psp_mat4f*)ctx->modelview,
            (const n64psp_mat4f*)ctx->projection, 1.0f) != RETAINED_CULL) return 0;
    sideCulled |= 1u << tile;
    return 1;
}"""),
     ("                sRetainedReplaySite = cmd;", """                sRetainedReplaySite = cmd;
                if ((cmd->words.w0 & 0xFFFCu) == 0x6200u && child == aMaGroundDL &&
                    gPaceActive && side_hidden(ctx, cmd->words.w0 & 3)) {
                    sRetainedCallerLevels &= ~(1u << depth);
                    ctx->stats.commandCount += 4;
                    continue;
                }"""),
     ("    if (gPaceActive) Pace_TitaniaSourcesEnd();", """    if (gPaceActive) {
        Pace_TitaniaSourcesEnd();
        if (sideSeen) PACE_EVENT(PACE_SPIKE, 121, sideSeen, sideCulled, Pace_GeReplay(), 0);
    }
    sideSeen = sideCulled = 0;"""))
