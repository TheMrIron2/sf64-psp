static int sFixtureStarted;
extern s32 sRandSeed1, sRandSeed2, sRandSeed3;
extern int Bench_Scene(void);
extern void Bench_Arm(void);

s32 Bench_SimulationFrame(void) {
    if (gGameState != GSTATE_PLAY || !gPlayer) return -1;
    if (gPlayer[0].state != PLAYERSTATE_ACTIVE && gPlayer[0].state != PLAYERSTATE_U_TURN) return -1;
    return gGameFrameCount;
}

static void Bench_Start(void) {
    int scene = Bench_Scene();
    sFixtureStarted = 1;
    sCurrentPlanetId = scene == 'a' ? PLANET_AQUAS : scene == 'c' ? PLANET_CORNERIA :
                       scene == 'm' ? PLANET_METEO : PLANET_BOLSE;
    Map_CurrentLevel_Setup();
    Map_PositionCursor();
    Map_LevelStart_AudioSpecSetup(gCurrentLevel);
    sLevelStartState = 0;
    D_menu_801CD968 = 0;
    Map_PlayLevel();
    sRandSeed1 = 1234;
    sRandSeed2 = 5678;
    sRandSeed3 = 9012;
    Bench_Arm();
}
