#ifndef PSP_SPECTATE_H
#define PSP_SPECTATE_H

#include "PR/controller.h"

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
