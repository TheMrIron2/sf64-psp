"""Add shield upgrade, UI scaling and pause to the Macbeth image fixture"""

from pathlib import Path
import sys


path = Path(sys.argv[1]) / "actor-hooks" / "fox_game.c"
source = path.read_text()
call = "        HUD_Draw();"
assert source.count(call) == 1
stimulus = """        if (gCurrentLevel == LEVEL_MACBETH) {
            extern int gPspUiScalingEnabled;
            unsigned options = Pace_ActorOptions();

            gPspUiScalingEnabled = (options >> 18) & 1;
            if (options & (1u << 16)) {
                if (gGameFrameCount == 726) gPlayer[0].shields = 90;
                if (gGameFrameCount == 728) gGoldRingCount[0] = 3;
                if ((options & (1u << 19)) && gGameFrameCount == 800) gPlayState = PLAY_PAUSE;
            }
        }
"""
path.write_text(source.replace(call, stimulus + call))
