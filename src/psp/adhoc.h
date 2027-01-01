#ifndef PSP_ADHOC_H
#define PSP_ADHOC_H

#include "PR/ultratypes.h"

#define PSP_ADHOC_MAX_ROOMS 8
#define PSP_ADHOC_WORLD_MAX_BYTES 32768

typedef enum {
    PSP_ADHOC_IDLE,
    PSP_ADHOC_STARTING,
    PSP_ADHOC_HOSTING,
    PSP_ADHOC_SEARCHING,
    PSP_ADHOC_RESULTS,
    PSP_ADHOC_JOINING,
    PSP_ADHOC_CONNECTED,
    PSP_ADHOC_STOPPING,
    PSP_ADHOC_ERROR
} PspAdhocState;

typedef enum {
    PSP_ADHOC_HOST_LOBBY,
    PSP_ADHOC_HOST_SETUP,
    PSP_ADHOC_HOST_PLAYING,
    PSP_ADHOC_HOST_PAUSED,
    PSP_ADHOC_HOST_HANDICAP,
    PSP_ADHOC_HOST_STAGE
} PspAdhocHostPhase;

typedef struct {
    u8 mac[6];
    u8 roomId;
    u8 matchType;
    u32 session;
    u8 bssid[6];
    int channel;
    char group[9];
} PspAdhocRoom;

typedef struct {
    PspAdhocState state;
    int roomCount;
    PspAdhocRoom rooms[PSP_ADHOC_MAX_ROOMS];
    int roomId;
    int peerCount;
    int rttMs;
    int channel;
    char status[60];
    PspAdhocHostPhase hostPhase;
    int hostStage;
    u32 hostFrame;
    u32 worldSnapshots;
    int worldBytes;
    int scans;
    int scanGroups;
    int slot;
    int playerSlots;
    u8 handicapSlots;
    u8 handicapReady;
    u8 handicapChoices;
    // the match setup screen of the host
    u8 setupStep;
    u8 setupStage;
    u8 setupLimit;
    // the sequence the host plays or zero when unknown
    u8 hostMusic;
} PspAdhocView;

typedef struct {
    u16 button;
    s8 stickX, stickY;
} PspAdhocInput;

void PspAdhoc_Host(int matchType);
void PspAdhoc_Search(int matchType);
void PspAdhoc_Join(const PspAdhocRoom* room);
void PspAdhoc_Stop(void);
void PspAdhoc_GetView(PspAdhocView* view);
void PspAdhoc_SetHostProgress(PspAdhocHostPhase phase, int stage, u32 frame);
void PspAdhoc_SetHostHandicap(u8 slots, u8 ready, u8 choices);
void PspAdhoc_SetHostSetup(u8 step, u8 stage, u8 limit);
void PspAdhoc_SetHostMusic(u8 music);
int PspAdhoc_PublishWorld(const void* data, int bytes);
int PspAdhoc_ReadWorld(void* data, int capacity, u32* sequence);
// a guest is given a seat from 1 to 3
void PspAdhoc_SubmitInput(const PspAdhocInput* input);
// the newest sample number and a recent sample by number
u32 PspAdhoc_InputSequence(void);
int PspAdhoc_GetInput(u32 sequence, PspAdhocInput* input);
// the host takes one sample per tick and learns its number
int PspAdhoc_ReadInput(int slot, PspAdhocInput* input, u32* sequence);
void PspAdhoc_Shutdown(void);

#endif
