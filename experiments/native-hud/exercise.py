"""Add deterministic HUD value changes to the Macbeth image fixture."""

from pathlib import Path
import sys


path = Path(sys.argv[1]) / "actor-hooks" / "fox_game.c"
source = path.read_text()
call = "        HUD_Draw();"
assert source.count(call) == 1
stimulus = """        if (gCurrentLevel == LEVEL_MACBETH && (Pace_ActorOptions() & (1u << 19))) {
            switch (gGameFrameCount) {
                case 730:
                    gHitCount += 8;
                    gLifeCount[0] = 12;
                    gBombCount[0] = 5;
                    gGoldRingCount[0] = 1;
                    break;
                case 752:
                    gBombCount[0] = 3;
                    gGoldRingCount[0] = 2;
                    break;
                case 792:
                    gHitCount += 16;
                    gBombCount[0] = 4;
                    gGoldRingCount[0] = 3;
                    break;
            }
            if (gGameFrameCount >= 724 && gGameFrameCount < 808) {
                gPlayer[0].boostMeter = (gGameFrameCount - 724) % 80;
                gPlayer[0].boostCooldown = (gGameFrameCount & 16) != 0;
            }
        }
"""
path.write_text(source.replace(call, stimulus + call))
