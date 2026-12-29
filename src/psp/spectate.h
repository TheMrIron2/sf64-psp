#ifndef PSP_SPECTATE_H
#define PSP_SPECTATE_H

#include "PR/controller.h"

typedef struct {
    f32 bannerX, bannerScale, upperPanelScale, lowerPanelScale, menuAlpha;
    s32 pointsShown, scoresShown[4], totalScore, scoreFlash, menuOption, wipeFrame;
} PspVersusResults;

void Versus_GetResults(PspVersusResults* results);
void Versus_ApplyResults(const PspVersusResults* results);
void PspSpectate_Start(void);
void PspSpectate_Stop(void);
int PspSpectate_IsWatching(void);
const char* PspSpectate_Status(void);
void PspSpectate_BeforeGame(void);
int PspSpectate_OverrideSimulation(void);
void PspSpectate_Capture(void);
int PspSpectate_CameraSelection(void);
void PspSpectate_CycleCamera(void);
int PspSpectate_FullViewSlot(void);
int PspSpectate_PlayerSlot(void);
void PspSpectate_SeatPlayers(void);
void PspSpectate_FillRemotePads(OSContPad* pads);

#endif
