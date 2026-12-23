int Sixty_Level(int* start);

// sets the checkpoint before the level reads it and makes the boss leave the sand without being shot
void Sixty_Begin(void) {
    extern s32* D_i5_801BBEF0;
    int start;
    int level = Sixty_Level(&start);

    if (gGameState != GSTATE_PLAY || gCurrentLevel != level) return;
    if (gPlayState < PLAY_UPDATE && start) {
        const ObjectInit* object = SEGMENTED_TO_VIRTUAL(gLevelObjectInits[level]);
        int i;

        for (i = 0; object[i].id > OBJ_INVALID && object[i].zPos1 < start; i++) {}
        gSavedObjectLoadIndex = i;
        gSavedPathProgress = start;
    }
    if (gPlayState == PLAY_UPDATE && gCurrentLevel == LEVEL_TITANIA && gBosses[0].obj.id == OBJ_BOSS_TI_GORAS) {
        if (gBosses[0].state == 2) gBosses[0].swork[31] = 90;
        if (gBosses[0].state == 3) D_i5_801BBEF0[27] = 0;
    }
}
