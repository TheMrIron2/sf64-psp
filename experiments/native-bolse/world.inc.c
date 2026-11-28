extern int PspSettings_UseFastGraphics(void);
extern int World_Gu(void);
#include "src/psp/renderer.h"

u32 sOps[256], sTargets[512], sTargetCount;
int World_Enabled(void) {
    return gCurrentLevel == LEVEL_BOLSE && gCamCount == 1 && gWorldMode && PspSettings_UseFastGraphics() && World_Gu();
}
static void World_Audit(Gfx* start, Gfx** end, u32 startTime) {
    Gfx* cmd;
    gWorldStats.prep = sceKernelGetSystemTimeLow() - startTime;
    if (gWorldMode != 'a') return;
    for (cmd = start; cmd < *end; cmd++) {
        u32 op = cmd->words.w0 >> 24;
        sOps[op]++;
        if (op == G_DL) {
            unsigned i;
            for (i = 0; i < sTargetCount && sTargets[i] != cmd->words.w1; i++) {}
            if (i == sTargetCount && i < 512) sTargets[sTargetCount++] = cmd->words.w1;
        }
    }
}

extern Vtx aBoBaseElectricArcVTX2[];
extern u16 aBoGroundTex2[];
WorldPacket gWorldPackets[GFX_TASK_POOL_COUNT];

void World_Build(Gfx* start, Gfx** end, u32 startTime) {
    u32 now = sceKernelGetSystemTimeLow();
    unsigned pool = gGfxPool - gGfxPools;
    WorldPacket* packet = &gWorldPackets[pool];
    WorldInstance current = {0};
    const Gfx *lastSetup = NULL, *lastMatrix = NULL, *lastLight = NULL, *lastPrim = NULL, *lastEnv = NULL;
    const Gfx *lastFog = NULL, *lastFogColor = NULL;
    Gfx tail[20];
    unsigned count = 0, i;
    Gfx* cmd;
    gWorldStats.prep = now - startTime;
    if (gWorldMode == 'a') { World_Audit(start, end, startTime); return; }
    if (gWorldMode == 'c') return;
    packet->count = 0;
    packet->tick = gGameFrameCount;
    current.prim = current.env = 0xffffffff;
    for (cmd = start; cmd < *end; cmd++) {
        u32 w0 = cmd->words.w0, w1 = cmd->words.w1;
        unsigned op = w0 >> 24;
        switch (op) {
            case (u8)G_DL: {
                Gfx* child = (Gfx*)w1;
                unsigned long offset = w1 - (u32)gRcpSetupDLs;
                if (offset < sizeof(gRcpSetupDLs) && offset % sizeof(gRcpSetupDLs[0]) == 0) {
                    current.setup = offset / sizeof(gRcpSetupDLs[0]);
                    current.geometry = child[4].words.w1;
                    lastSetup = cmd;
                } else {
                    int id = World_Model(child);
                    if (id < 0 || !lastMatrix || !lastSetup || packet->count == ARRAY_COUNT(packet->instances)) goto fallback;
                    current.model = id;
                    packet->instances[packet->count++] = current;
                }
                break;
            }
            case PSP_RENDERER_DL_OP_MTXF:
                if (((w0 >> 16) & 255) != (G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH)) goto fallback;
                current.matrix = (const Mtx*)w1;
                lastMatrix = cmd;
                break;
            case (u8)G_MOVEMEM:
                if (((w0 >> 16) & 255) == G_MV_L0) {
                    current.light = (const Light*)w1;
                    lastLight = cmd;
                }
                break;
            case (u8)G_SETGEOMETRYMODE: current.geometry |= w1; break;
            case (u8)G_CLEARGEOMETRYMODE: current.geometry &= ~w1; break;
            case (u8)G_SETPRIMCOLOR: current.prim = w1; lastPrim = cmd; break;
            case (u8)G_SETENVCOLOR: current.env = w1; lastEnv = cmd; break;
            case (u8)G_SETTIMG: current.ground = w1 == (u32)aBoGroundTex2; break;
            case (u8)G_SETFOGCOLOR: lastFogColor = cmd; break;
            case (u8)G_MOVEWORD: if ((w0 & 255) == G_MW_FOG) lastFog = cmd; break;
            case (u8)G_SETTILE: case (u8)G_LOADBLOCK: case (u8)G_RDPTILESYNC: case (u8)G_RDPLOADSYNC: case (u8)G_SETOTHERMODE_H: break;
            default: goto fallback;
        }
    }
    if (!packet->count) return;
    for (i=0; i<34; i++) {
        packet->arc[i][0]=aBoBaseElectricArcVTX2[i].v.ob[0];
        packet->arc[i][1]=aBoBaseElectricArcVTX2[i].v.ob[1];
        packet->arc[i][2]=aBoBaseElectricArcVTX2[i].v.ob[2];
    }
    if (lastSetup) tail[count++] = *lastSetup;
    if (lastMatrix) tail[count++] = *lastMatrix;
    if (lastPrim) tail[count++] = *lastPrim;
    if (lastEnv) tail[count++] = *lastEnv;
    if (lastFogColor) tail[count++] = *lastFogColor;
    if (lastFog) tail[count++] = *lastFog;
    if (lastLight && lastLight > start && lastLight+8 <= *end) {
        for (i=0; i<9; i++) tail[count++] = (lastLight-1)[i];
    }
    if ((unsigned)(*end-start) < count+1) goto fallback;
    start->words.w0 = WORLD_COMMAND;
    start->words.w1 = pool;
    for (i=0; i<count; i++) start[1+i] = tail[i];
    *end = start+1+count;
    packet->prep = now-startTime;
    packet->pack = sceKernelGetSystemTimeLow()-now;
    return;
fallback:
    gWorldStats.missed++;
}
