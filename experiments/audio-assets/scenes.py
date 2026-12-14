"""Additional seeded campaign windows selected before the frame 180 jump."""


def scenes(gen, edit):
    path = gen/'renderer_bridge.c'
    src = path.read_text()
    src = edit(src, '    if (sPaceMode == \'B\') {', '''    if (gAguLimit >= 100 && gAguLimit <= 123) {
        sPaceLevel = gAguLimit-100;
        sPaceFirst = 480;
        sPaceLast = 625;
        if (sPaceLevel >= 20) {
            sPaceFirst = 330;
            sPaceLast = 495;
        }
    }
    if (sPaceMode == 'B') {''')
    src = edit(src, '    if (sPaceSaved || sPaceLevel < 0)', '''    extern u32 gSysFrameCount;
    if (sPaceSaved || sPaceLevel < 0)''')
    src = edit(src, '        if (gGameState == GSTATE_PLAY && gCurrentLevel == sPaceLevel && gGameFrameCount < sPaceLast) return;',
               '''        if (sPaceLevel >= 20 ? gSysFrameCount < sPaceLast :
            (gGameState == GSTATE_PLAY && gCurrentLevel == sPaceLevel && gGameFrameCount < sPaceLast)) return;''')
    src = edit(src, '    if (gGameState == GSTATE_PLAY && gCurrentLevel == sPaceLevel && gGameFrameCount >= sPaceFirst &&',
               '''    if ((sPaceLevel >= 20 ? gSysFrameCount >= sPaceFirst :
        (gGameState == GSTATE_PLAY && gCurrentLevel == sPaceLevel && gGameFrameCount >= sPaceFirst)) &&''')
    src = edit(src, '    fprintf(file, "quality=', r'''    fprintf(file, "game_state=%u\n", (unsigned)gGameState);
    fprintf(file, "quality=''')
    path.write_text(src)
    path = gen/'fox_game.c'
    src = edit(path.read_text(),'        gNextLevel = fixtureLevel;', '''        if (fixtureLevel == 20) {
            gNextGameState = GSTATE_NONE;
        } else if (fixtureLevel == 21) {
            gNextGameState = GSTATE_MENU;
            gOptionMenuStatus = OPTION_WAIT;
        } else if (fixtureLevel == 22) {
            gNextGameState = GSTATE_ENDING;
            AUDIO_SET_SPEC(SFX_LAYOUT_DEFAULT, AUDIOSPEC_ENDING);
        } else if (fixtureLevel == 23) {
            gPlayerInactive[0] = gPlayerInactive[1] = false;
            gPlayerInactive[2] = gPlayerInactive[3] = true;
            gVsMatchType = VS_MATCH_POINTS;
            gVsPointsToWin = 3;
            gVersusStage = VS_STAGE_CORNERIA;
            gOptionMenuStatus = OPTION_UPDATE;
            gNextGameState = GSTATE_VS_INIT;
        } else {
            gNextLevel = fixtureLevel;
        }''')
    path.write_text(src)
