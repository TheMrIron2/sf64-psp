#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/psp/dl_tidy.h"
#include "src/psp/command_source.h"
#include "src/psp/renderer.h"
#include "src/psp/zoness_water_cull.h"

enum { COMMANDS = 400, EVENTS = 4000 };

static Vtx sVertices[4] = { { { { 1, 2, 3 } } } };
// not zero so they are linked as data like the lists of the game
static Gfx sPlain[4][5] = { { { { 1 } } } };
static Gfx sChanges[5][3] = { { { { 1 } } } };
static Lights7 sLights[6];
static Mtx sMatrices[5];
static Gfx sBuilt[2];

typedef struct {
    u32 geometry, low, high, combine[2], texture[2], prim[2], env[2], fogColor[2], fog;
    uintptr_t matrix;
    unsigned char lights[8][6];
} State;

typedef struct {
    u32 w0;
    uintptr_t w1;
    State state;
} Event;

static Event sEvents[2][EVENTS];
static u32 sEventCount;

static void run(State* s, const Gfx* cmd, const Gfx* end, Event* events, int exact) {
    for (; cmd < end; cmd++) {
        u32 w0 = cmd->words.w0, op = w0 >> 24, mask, length;
        uintptr_t w1 = cmd->words.w1;
        int draws = 0;

        mask = (length = w0 & 255) >= 32 ? ~0u : (1u << length) - 1;
        mask <<= (w0 >> 8 & 255) & 31;
        if (exact) draws = 1;
        else if (op == (u8) G_ENDDL) return;
        else if (op == (u8) G_RDPPIPESYNC) continue;
        else if (op == (u8) G_NOOP && PSP_COMMAND_SOURCE_TAG_MATCH(w1)) continue;
        else if (op == (u8) G_NOOP && (w1 >> 16) == PSP_RENDERER_DL_RADAR_TAG >> 16) exact = 1, draws = 1;
        else if (op == PSP_RENDERER_DL_OP_MTXF) s->matrix = w1;
        else if (op == (u8) G_SETPRIMCOLOR) s->prim[0] = w0, s->prim[1] = w1;
        else if (op == (u8) G_SETENVCOLOR) s->env[0] = w0, s->env[1] = w1;
        else if (op == (u8) G_SETFOGCOLOR) s->fogColor[0] = w0, s->fogColor[1] = w1;
        else if (op == (u8) G_MOVEWORD && (w0 & 255) == G_MW_FOG) s->fog = w1;
        else if (op == (u8) G_MOVEWORD) assert((w0 & 255) == G_MW_NUMLIGHT);
        else if (op == (u8) G_MOVEMEM) {
            const Light* light = (const Light*) w1;
            u32 slot = ((w0 >> 16 & 255) - G_MV_L0) / 2;

            memcpy(s->lights[slot], light->l.col, 3);
            if (slot < 7) memcpy(s->lights[slot] + 3, light->l.dir, 3);
        }
        else if (op == (u8) G_SETGEOMETRYMODE) s->geometry |= w1;
        else if (op == (u8) G_CLEARGEOMETRYMODE) s->geometry &= ~w1;
        else if (op == (u8) G_SETOTHERMODE_L) s->low = (s->low & ~mask) | (w1 & mask);
        else if (op == (u8) G_SETOTHERMODE_H) s->high = (s->high & ~mask) | (w1 & mask);
        else if (op == (u8) G_SETCOMBINE) s->combine[0] = w0, s->combine[1] = w1;
        else if (op == (u8) G_TEXTURE) s->texture[0] = w0, s->texture[1] = w1;
        else if (op == (u8) G_DL) {
            run(s, (const Gfx*) w1, (const Gfx*) w1 + 9, events, 0);
        } else draws = 1;
        if (draws) {
            assert(sEventCount < EVENTS);
            events[sEventCount++] = (Event) { w0, w1, *s };
        }
        if (op == (u8) G_NOOP && PSP_WATER_GROUP_MARKER_MATCH(w0)) {
            // the counted commands have to follow unchanged
            u32 i;

            for (i = 1; i <= (w0 & 255); i++) {
                events[sEventCount++] = (Event) { cmd[i].words.w0, cmd[i].words.w1, *s };
            }
        }
    }
}

static u32 pick(u32 count) {
    return rand() % count;
}

static Gfx* build(Gfx* out) {
    static const s16 setups[] = { SETUPDL_29, SETUPDL_60, SETUPDL_64, SETUPDL_66, SETUPDL_67, SETUPDL_36 };
    Gfx* end = out + COMMANDS - 12;
    u32 i;

    while (out < end) {
        switch (pick(28)) {
            case 0: case 1: case 2: case 3: case 4: case 5:
                gSPDisplayList(out++, gRcpSetupDLs[pick(20) ? setups[pick(6)] : pick(SETUPDL_MAX)]);
                break;
            case 6: case 7: case 8: case 9:
                PSP_RENDERER_DL_MTXF(out++, &sMatrices[pick(5)], G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
                break;
            case 10: case 11: gSPDisplayList(out++, sPlain[pick(4)]); break;
            case 12: gSPDisplayList(out++, sChanges[pick(5)]); break;
            case 13: gDPSetPrimColor(out++, 0, 0, pick(2) * 255, 255, 255, 255); break;
            case 14: gDPSetEnvColor(out++, pick(2) * 255, 255, 255, 255); break;
            case 15: gDPSetFogColor(out++, pick(2) * 255, 255, 255, 255); break;
            case 16: gSPFogPosition(out++, 990 + pick(2), 1000); break;
            case 17: case 18:
                // the macro reads its argument once for each light
                i = pick(6);
                gSPSetLights7(out++, sLights[i]);
                break;
            case 19: gSPSetGeometryMode(out++, G_CULL_BACK); break;
            case 20: gSPClearGeometryMode(out++, pick(2) ? G_CULL_BACK : G_ZBUFFER); break;
            case 21: gDPPipeSync(out++); break;
            case 22: gDPNoOpTag(out++, PSP_COMMAND_SOURCE_TAG(pick(16))); break;
            case 23: gSP1Triangle(out++, 0, 1, 2, 0); break;
            case 24:
                if (pick(3)) {
                    gDPNoOpTag(out++, PSP_RENDERER_DL_MARKER(pick(21)));
                } else if (!pick(20)) {
                    PSP_RENDERER_DL_RADAR_RANGE(out++, 5);
                } else {
                    gSPDisplayList(out++, sBuilt);
                }
                break;
            // no setup touches this bit
            case 26: gSPSetGeometryMode(out++, G_CLIPPING); break;
            case 27:
                switch (pick(5)) {
                    case 0: gSPClearGeometryMode(out++, G_CLIPPING); break;
                    case 1: gDPSetTextureFilter(out++, pick(2) ? G_TF_POINT : G_TF_BILERP); break;
                    case 2: gDPSetAlphaCompare(out++, pick(2) ? G_AC_NONE : G_AC_THRESHOLD); break;
                    case 3: gDPSetCombineMode(out++, G_CC_PRIMITIVE, G_CC_PRIMITIVE); break;
                    case 4: gSPTexture(out++, 1000, 1000, 0, G_TX_RENDERTILE, G_ON); break;
                }
                break;
            case 25: {
                u32 count = pick(6);

                out->words.w0 = PSP_WATER_GROUP_MARKER | count;
                out++->words.w1 = 0;
                for (i = 0; i < count; i++) gSPDisplayList(out++, i & 1 ? gRcpSetupDLs[SETUPDL_29] : sPlain[0]);
                break;
            }
        }
    }
    return out;
}

int main(void) {
    static Gfx list[COMMANDS + 64], copy[COMMANDS + 64];
    unsigned long before = 0, after = 0;
    u32 i, round, count;

    for (i = 0; i < sizeof(sLights); i++) ((u8*) sLights)[i] = i / sizeof(Lights7) < 3 ? 40 : rand();
    // blocks that differ only in the direction or the colour of one light
    sLights[4] = sLights[3];
    sLights[4].l[4].l.dir[1] ^= 64;
    sLights[5] = sLights[3];
    sLights[5].l[0].l.col[2] ^= 64;
    gSPVertex(&sPlain[0][0], sVertices, 4, 0);
    gSP1Triangle(&sPlain[0][1], 0, 1, 2, 0);
    gSPEndDisplayList(&sPlain[0][2]);
    gDPPipeSync(&sPlain[1][0]);
    gSPDisplayList(&sPlain[1][1], sPlain[0]);
    gSPEndDisplayList(&sPlain[1][2]);
    gDPSetTextureLUT(&sPlain[2][0], G_TT_RGBA16);
    gSP1Triangle(&sPlain[2][1], 0, 1, 2, 0);
    gDPSetTextureLUT(&sPlain[2][2], G_TT_NONE);
    gSPEndDisplayList(&sPlain[2][3]);
    gDPSetTextureLUT(&sPlain[3][0], G_TT_RGBA16);
    gSP1Triangle(&sPlain[3][1], 0, 1, 2, 0);
    gSPEndDisplayList(&sPlain[3][2]);
    gSPClearGeometryMode(&sChanges[0][0], G_CULL_BACK | G_ZBUFFER);
    gSP1Triangle(&sChanges[0][1], 0, 1, 2, 0);
    gDPSetPrimColor(&sChanges[1][0], 0, 0, 9, 9, 9, 9);
    gSPVertex(&sChanges[1][1], sVertices, 4, 0);
    gSPDisplayList(&sChanges[2][0], sChanges[0]);
    gDPSetEnvColor(&sChanges[2][1], 7, 7, 7, 7);
    gSPLight(&sChanges[3][0], &sLights[4].l[0], 5);
    gSPVertex(&sChanges[3][1], sVertices, 4, 0);
    gSPDisplayList(&sChanges[4][0], gRcpSetupDLs[SETUPDL_60]);
    gSP1Triangle(&sChanges[4][1], 0, 1, 2, 0);
    for (i = 0; i < 5; i++) {
        gSPEndDisplayList(&sChanges[i][2]);
    }
    gSPSetGeometryMode(&sBuilt[0], G_LIGHTING);
    gSPEndDisplayList(&sBuilt[1]);
    for (round = 0; round < 20000; round++) {
        State first, second;
        Gfx* end = build(list);
        Gfx* tidied;

        // the list has to work after any state
        for (i = 0; i < sizeof(first); i++) ((u8*) &first)[i] = rand();
        memset(((u8*) &first) + offsetof(State, matrix) - 4, 0, 4);
        second = first;
        memcpy(copy, list, sizeof(copy));
        sEventCount = 0;
        run(&first, copy, copy + (end - list), sEvents[0], 0);
        count = sEventCount;
        tidied = PspDisplayList_Tidy(list, end);
        assert(tidied <= end);
        sEventCount = 0;
        run(&second, list, tidied, sEvents[1], 0);
        assert(count == sEventCount);
        for (i = 0; i < count; i++) {
            if (memcmp(&sEvents[0][i], &sEvents[1][i], sizeof(Event))) {
                printf("round %u event %u differs\n", round, i);
                return 1;
            }
        }
        if (memcmp(&first, &second, sizeof(first))) {
            printf("round %u ends differently\n", round);
            return 1;
        }
        before += end - list;
        after += tidied - list;
    }
    printf("tidied lists draw the same with %lu%% of the commands\n", after * 100 / before);
    return 0;
}
