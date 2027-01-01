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
int PspSpectate_FullViewSlot(void);
int PspSpectate_PlayerSlot(void);
int PspSpectate_CanSendInput(void);
int Option_VersusHandicapActive(void);
int Option_VersusStageActive(void);
void PspSpectate_SeatPlayers(void);
int PspSpectate_GuestsLeft(void);
int PspSpectate_KeepsSound(void);
u8 Audio_GetRequestedBgm(void);
void PspSpectate_OnPlaySfx(u32 id, const f32* source, u8 token);
void PspSpectate_OnStopSfx(u32 id, const f32* source, u8 token);
void PspSpectate_FillRemotePads(OSContPad* pads);

#endif
