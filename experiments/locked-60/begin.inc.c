#include "PR/R4300.h"
#include "experiments/locked-60/scenes.h"

extern bool gGoToTitle;
unsigned gMapSkip;

int Sixty_Level(int* start);
void Sixty_LogMine(int slot, int state, int status, float x, float y, float z, float ground);
bool Ground_801B6E20(f32, f32, f32*, f32*, f32*);
void Sixty_LogBoss(int state, int timer, int period, unsigned fcr);

// sets the checkpoint before the level reads it and makes the boss leave the sand without being shot
void Sixty_Begin(void) {
    extern s32* D_i5_801BBEF0;
    extern u8 D_i5_801B8C0C[];
    int start;
    int level = Sixty_Level(&start);

    // a start of 1 leaves out one part of the map every 40 ticks
    if (level == SIXTY_MAP && start == 1) {
        int part = gGameFrameCount / 40 % 13;

        gMapSkip = part ? 1u << (part - 1) : 0;
    }
    // a start of 1 pushes the stick right and a start of 2 pushes it left
    if (level == SIXTY_TITLE && start && gGameState == GSTATE_TITLE && gGameFrameCount > 60) {
        gControllerPress[gMainController].stick_x = start == 1 ? 60 : -60;
    }
    // start skips the prologue
    if (level == SIXTY_MAP && gGameState == GSTATE_MAP && gGameFrameCount == 40) {
        gControllerPress[gMainController].button |= START_BUTTON;
    }
    // a start of 2 opens the briefing of the first planet without the level select
    if (level == SIXTY_MAP && start == 2) gMapSkip = 4096;
    if (level == SIXTY_MAP && start == 2 && gGameState == GSTATE_MAP && gGameFrameCount == 150) {
        gControllerPress[gMainController].button |= A_BUTTON;
    }
    // a start of 3 seeds a six mission campaign on the world map
    if (level == SIXTY_MAP && start == 3 && gGameState == GSTATE_MAP && gMapState == 2 && gGameFrameCount == 50) {
        static const PlanetId route[7] = {
            PLANET_CORNERIA, PLANET_SECTOR_Y, PLANET_AQUAS, PLANET_ZONESS,
            PLANET_MACBETH,  PLANET_AREA_6,   PLANET_VENOM,
        };
        static const s32 hits[7] = { 215, 198, 176, 264, 241, 312, 0 };
        static const s32 paths[6] = { 15, 16, 17, 14, 20, 21 };
        int i;

        gLastGameState = GSTATE_PLAY;
        gMissionNumber = 6;
        gTotalHits = 1406;
        for (i = 0; i < 7; i++) {
            gMissionPlanet[i] = route[i];
            gMissionHitCount[i] = hits[i];
            gMissionMedal[i] = i < 6 ? 1 : 0;
            gMissionTeamStatus[i] = 0x00FFFFFF;
        }
        for (i = 0; i < 6; i++) {
            gPlanetPathStatus[paths[i]] = 3;
        }
        gSaveFile.save.data.planet[PLANET_CORNERIA].normalMedal = 1;
        gSaveFile.save.data.planet[PLANET_SECTOR_Y].normalMedal = 1;
        gSaveFile.save.data.planet[PLANET_AQUAS].normalMedal = 1;
        gSaveFile.save.data.planet[PLANET_ZONESS].normalMedal = 1;
        gSaveFile.save.data.planet[PLANET_MACBETH].normalMedal = 1;
        gSaveFile.save.data.planet[PLANET_AREA_6].normalMedal = 1;
    }
    if (gGameState != GSTATE_PLAY || gCurrentLevel != level) return;
    if (gPlayState < PLAY_UPDATE && start) {
        const ObjectInit* object = SEGMENTED_TO_VIRTUAL(gLevelObjectInits[level]);
        int i;

        for (i = 0; object[i].id > OBJ_INVALID && object[i].zPos1 < start; i++) {}
        gSavedObjectLoadIndex = i;
        gSavedPathProgress = start;
    }
    // a start ending in 3 records each land mine against the ground under it
    // a start ending in 4 also keeps firing
    if (gPlayState == PLAY_UPDATE && start % 10 == 4) {
        gControllerHold[gMainController].button |= A_BUTTON;
        if (gGameFrameCount % 4 == 0) gControllerPress[gMainController].button |= A_BUTTON;
    }
    if (gPlayState == PLAY_UPDATE && (start % 10 == 3 || start % 10 == 4)) {
        for (int i = 0; i < ARRAY_COUNT(gActors); i++) {
            const Actor* actor = &gActors[i];
            f32 x, y, z;

            if (actor->obj.status == OBJ_FREE || actor->obj.id != OBJ_ACTOR_TI_LANDMINE) continue;
            Ground_801B6E20(actor->obj.pos.x, actor->obj.pos.z + gPathProgress, &x, &y, &z);
            Sixty_LogMine(i, actor->state, actor->obj.status, actor->obj.pos.x, actor->obj.pos.y,
                          actor->obj.pos.z + gPathProgress, y);
        }
    }
    if (gPlayState == PLAY_UPDATE && gCurrentLevel == LEVEL_TITANIA && gBosses[0].obj.id == OBJ_BOSS_TI_GORAS &&
        D_i5_801BBEF0) {
        static int last = -1;
        u32 fcr;

        // a start ending in 1 shoots a claw before its shake period is set and 2 also traps the divide by zero
        if (start % 10 == 2) __asm__ volatile("ctc1 %0, $31" : : "r"(FPCSR_FS | FPCSR_EV | FPCSR_EZ));
        __asm__ volatile("cfc1 %0, $31" : "=r"(fcr));
        if (start % 10 && start % 10 < 3 && (gBosses[0].state != last || D_i5_801BBEF0[33])) {
            Sixty_LogBoss(gBosses[0].state, D_i5_801BBEF0[33], D_i5_801BBEF0[35], fcr);
        }
        last = gBosses[0].state;
        if (gBosses[0].state == 2 && start % 10 && start % 10 < 3) {
            gBosses[0].dmgType = DMG_BEAM;
            for (gBosses[0].dmgPart = 0; D_i5_801B8C0C[gBosses[0].dmgPart] != 1; gBosses[0].dmgPart++) {}
        } else if (gBosses[0].state == 2) gBosses[0].swork[31] = 90;
        if (gBosses[0].state == 3) D_i5_801BBEF0[27] = 0;
    }
}
