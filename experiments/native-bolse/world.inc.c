extern int PspSettings_UseFastGraphics(void);
extern int World_Gu(void);
#include "src/psp/renderer.h"

#ifdef NATIVE_BOLSE_MANUAL
extern void World_Status(int level, int active, u32 w0, u32 w1, int setup, u32 base);

int World_RegionEnabled(void) {
    return (World_MissionFlags(gCurrentLevel) & WORLD_POLICY_ORDERED) && gCamCount == 1 && gWorldMode &&
           PspSettings_UseFastGraphics() && World_Gu();
}
#endif
u32 sOps[256], sTargets[512], sTargetCount;
#ifdef NATIVE_BOLSE_MANUAL
static u32 World_Signature(void);
#include "experiments/native-bolse/schedule-pack.inc.c"
#endif
int World_Enabled(void) {
#ifdef NATIVE_BOLSE_MANUAL
    int enabled = World_MissionFlags(gCurrentLevel) & WORLD_POLICY_BOLSE;
#else
    int enabled = gCurrentLevel == LEVEL_BOLSE;
#endif
    return enabled && gCamCount == 1 && gWorldMode && PspSettings_UseFastGraphics() && World_Gu();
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
extern u16 aBoGroundTex1[], aBoGroundTex2[];
unsigned gWorldShieldPhase;
static int World_KnownSetup(unsigned setup) {
    switch (setup) {
        case 14: case 21: case 27: case 29: case 33: case 34: case 41: case 43:
        case 38: case 40: case 46: case 49: case 55: case 57: case 64: case 66: case 67: return 1;
        default: return 0;
    }
}
WorldPacket gWorldPackets[GFX_TASK_POOL_COUNT];
#ifdef NATIVE_BOLSE_MANUAL
Gfx gWorldBolseTail[GFX_TASK_POOL_COUNT][21];
#endif

static u32 World_Signature(void) {
    extern s32 sRandSeed1, sRandSeed2, sRandSeed3;
    const Vec3f* points[] = {&gPlayer[0].pos, &gPlayer[0].cam.eye, &gPlayer[0].cam.at, &gBosses[0].obj.pos,
                             &gActors[1].obj.pos, &gActors[2].obj.pos};
    u32 hash=2166136261U;
    unsigned i, j;
    for (i=0; i<ARRAY_COUNT(points); i++) {
        const u8* bytes=(const u8*)points[i];
        for (j=0; j<sizeof(Vec3f); j++) hash=(hash^bytes[j])*16777619U;
    }
    return (((hash^sRandSeed1)*16777619U^sRandSeed2)*16777619U^sRandSeed3)*16777619U;
}

void World_Build(Gfx* start, Gfx** end, u32 startTime) {
    u32 now = sceKernelGetSystemTimeLow();
    unsigned pool = gGfxPool - gGfxPools;
    WorldPacket* packet = &gWorldPackets[pool];
    WorldInstance current = {0};
    const Gfx *lastSetup = NULL, *lastMatrix = NULL, *lastLight = NULL, *lastPrim = NULL, *lastEnv = NULL;
    const Gfx *lastFog = NULL, *lastFogColor = NULL, *lastTexture = NULL;
    int geometryChanged = 0;
#ifdef NATIVE_BOLSE_MANUAL
    Gfx* marker = start++;
    Gfx* tail = gWorldBolseTail[pool];
#else
    Gfx tail[20];
#endif
    unsigned count = 0, i;
    Gfx* cmd;
    gWorldStats.prep = now - startTime;
    packet->prep = now - startTime;
    packet->pack = 0;
    packet->tick = gGameFrameCount;
#ifndef NATIVE_BOLSE_MANUAL
    packet->signature = World_Signature();
#endif
    if (gWorldMode == 'a') { World_Audit(start, end, startTime); return; }
    if (gWorldMode == 'c') return;
    now = sceKernelGetSystemTimeLow();
    packet->count = 0;
    packet->hasFog = 0;
    packet->shieldPhase = gWorldShieldPhase;
    current.prim = current.env = current.textureScale = 0xffffffff;
    for (cmd = start; cmd < *end; cmd++) {
        u32 w0 = cmd->words.w0, w1 = cmd->words.w1;
        unsigned op = w0 >> 24;
        if (w0 == WORLD_SOURCE_COMMAND) {
            current.source = w1;
            continue;
        }
        switch (op) {
            case (u8)G_DL: {
                Gfx* child = (Gfx*)w1;
                if (((w0 >> 16) & 255) != G_DL_PUSH) goto fallback;
                unsigned long offset = w1 - (u32)gRcpSetupDLs;
                if (offset < sizeof(gRcpSetupDLs) && offset % sizeof(gRcpSetupDLs[0]) == 0) {
                    current.setup = offset / sizeof(gRcpSetupDLs[0]);
                    if (!World_KnownSetup(current.setup)) goto fallback;
                    current.geometry = child[4].words.w1;
                    lastSetup = cmd;
                    lastTexture = NULL;
                    current.textureScale = 0xffffffff;
                    geometryChanged = 0;
                } else {
                    int id = World_BolseModel(child);
                    if (id < 0 || !lastMatrix || !lastSetup ||
                        packet->count == ARRAY_COUNT(packet->instances)) goto fallback;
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
                if (((w0 >> 16) & 255) < G_MV_L0 || ((w0 >> 16) & 255) > G_MV_L7) goto fallback;
                if (((w0 >> 16) & 255) == G_MV_L0) {
                    current.light = (const Light*)w1;
                    lastLight = cmd;
                }
                break;
            case (u8)G_SETGEOMETRYMODE: current.geometry |= w1; geometryChanged = 1; break;
            case (u8)G_CLEARGEOMETRYMODE: current.geometry &= ~w1; geometryChanged = 1; break;
            case (u8)G_TEXTURE:
                if ((w0 & 0x00ffffff) != 1 || !lastSetup) goto fallback;
                current.textureScale = w1;
                lastTexture = cmd;
                break;
            case (u8)G_SETPRIMCOLOR: current.prim = w1; lastPrim = cmd; break;
            case (u8)G_SETENVCOLOR: current.env = w1; lastEnv = cmd; break;
            case (u8)G_SETTIMG:
                if (w1 != (u32)aBoGroundTex1 && w1 != (u32)aBoGroundTex2) goto fallback;
                current.ground = w1 == (u32)aBoGroundTex2;
                break;
            case (u8)G_SETFOGCOLOR: lastFogColor = cmd; break;
            case (u8)G_MOVEWORD:
                if ((w0 & 255) == G_MW_FOG) {
                    lastFog = cmd;
                    packet->fog = w1;
                    packet->hasFog = 1;
                } else if ((w0 & 255) != G_MW_NUMLIGHT) goto fallback;
                break;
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
    if (lastTexture) tail[count++] = *lastTexture;
    if (geometryChanged) {
        tail[count].words.w0 = (u32)(u8)G_CLEARGEOMETRYMODE << 24;
        tail[count++].words.w1 = 0xffffffff;
        tail[count].words.w0 = (u32)(u8)G_SETGEOMETRYMODE << 24;
        tail[count++].words.w1 = current.geometry;
    }
    if (lastMatrix) tail[count++] = *lastMatrix;
    if (lastPrim) tail[count++] = *lastPrim;
    if (lastEnv) tail[count++] = *lastEnv;
    if (lastFogColor) tail[count++] = *lastFogColor;
    if (lastFog) tail[count++] = *lastFog;
    if (lastLight && lastLight > start && lastLight+8 <= *end) {
        for (i=0; i<9; i++) tail[count++] = (lastLight-1)[i];
    }
#ifdef NATIVE_BOLSE_MANUAL
    gSPEndDisplayList(&tail[count]);
    marker->words.w0 = WORLD_COMMAND;
    marker->words.w1 = ((unsigned)(*end - start) << 8) | pool;
#else
    if ((unsigned)(*end-start) < count+1) goto fallback;
    start->words.w0 = WORLD_COMMAND;
    start->words.w1 = pool;
    for (i=0; i<count; i++) start[1+i] = tail[i];
    *end = start+1+count;
#endif
    packet->pack = sceKernelGetSystemTimeLow()-now;
#ifdef NATIVE_BOLSE_MANUAL
    World_Status(gCurrentLevel, 1, 0, 0, -1, (u32)gRcpSetupDLs);
#endif
    return;
fallback:
#ifdef NATIVE_BOLSE_MANUAL
    {
        u32 w0 = cmd < *end ? cmd->words.w0 : 0;
        u32 w1 = cmd < *end ? cmd->words.w1 : 0;
        unsigned long offset = w1 - (u32)gRcpSetupDLs;
        int setup = lastSetup ? (int)((lastSetup->words.w1 - (u32)gRcpSetupDLs) / sizeof(gRcpSetupDLs[0])) : -1;
        if ((w0 >> 24) == (u8)G_DL && offset < sizeof(gRcpSetupDLs) && offset % sizeof(gRcpSetupDLs[0]) == 0)
            setup = offset / sizeof(gRcpSetupDLs[0]);
        World_Status(gCurrentLevel, 0, w0, w1, setup, (u32)gRcpSetupDLs);
    }
#endif
    gWorldStats.missed++;
}
