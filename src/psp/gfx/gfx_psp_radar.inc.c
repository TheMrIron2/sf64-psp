#include "gfx.h"

extern Gfx aOrbDL[];

enum {
    PSP_RADAR_ORB_COMMANDS = 5,
    PSP_RADAR_ORB_TEXTURE_COMMANDS = 8,
    PSP_RADAR_ORB_COMMAND_BUDGET = PSP_RADAR_ORB_COMMANDS + 9 + 11,
};

static unsigned psp_gfx_dl_radar_count(const Gfx* cmd, const Gfx* end) {
    const u32 matrix = ((u32)PSP_GFX_OP_PORT_MTXF << 24) | (G_MTX_LOAD << 16) | sizeof(Mtx);
    const u32 call = (u32)(u8)G_DL << 24;
    unsigned count = 0;

    static const Gfx triangles = gsSP2Triangles(1, 2, 3, 0, 1, 3, 0, 0);
    if (aOrbDL[8].words.w0 >> 24 != PSP_GFX_OP_F3D_VTX ||
        aOrbDL[9].words.w0 != triangles.words.w0 || aOrbDL[9].words.w1 != triangles.words.w1 ||
        !psp_gfx_dl_is_end(psp_gfx_dl_opcode(aOrbDL + 10))) return 0;

    while (end - cmd >= PSP_RADAR_ORB_COMMANDS &&
           cmd[0].words.w0 == matrix &&
           cmd[1].words.w0 == call && cmd[1].words.w1 == (uintptr_t)gRcpSetupDLs[SETUPDL_62] &&
           cmd[2].words.w0 == ((u32)G_SETPRIMCOLOR << 24) && cmd[2].words.w1 == 0xffffffffu &&
           cmd[3].words.w0 == matrix && cmd[3].words.w1 && !(cmd[3].words.w1 & 15u) &&
           cmd[4].words.w0 == call && cmd[4].words.w1 == (uintptr_t)aOrbDL) {
        count++;
        cmd += PSP_RADAR_ORB_COMMANDS;
    }
    return count;
}

static void psp_gfx_dl_submit_radar(PspGfxDlContext* ctx, const Gfx* cmd, unsigned count) {
    Gfx texture[PSP_RADAR_ORB_TEXTURE_COMMANDS + 1];
    unsigned i;
    u32 projectionSerial = 0;

    psp_gfx_dl_run_internal(ctx, gRcpSetupDLs[SETUPDL_62], 1);
    psp_gfx_dl_handle_set_primitive_color(ctx, cmd + 2);
    __builtin_memcpy(texture, aOrbDL, PSP_RADAR_ORB_TEXTURE_COMMANDS * sizeof(Gfx));
    gSPEndDisplayList(texture + PSP_RADAR_ORB_TEXTURE_COMMANDS);
    psp_gfx_dl_run_internal(ctx, texture, 1);

    for (i = 0; i < count; i++, cmd += PSP_RADAR_ORB_COMMANDS) {
        psp_gfx_dl_handle_mtx(ctx, cmd + 3, 1);
        psp_gfx_dl_handle_vtx(ctx, aOrbDL + PSP_RADAR_ORB_TEXTURE_COMMANDS);
        if (!psp_gfx_dl_try_emit_tri2_direct_pair(ctx, 1, 2, 3, 1, 3, 0, &projectionSerial)) {
            projectionSerial = 0;
            psp_gfx_dl_emit_tri(ctx, 1, 2, 3);
            psp_gfx_dl_emit_tri(ctx, 1, 3, 0);
        }
    }
    ctx->stats.commandCount += count * PSP_RADAR_ORB_COMMANDS;
}
