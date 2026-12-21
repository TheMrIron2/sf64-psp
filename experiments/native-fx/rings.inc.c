// One immutable triangle group for each field of view
static void HUD_EmptyRingRow(void) {
    static Vtx vertices[2][9];
    static Gfx lists[2][11];
    static bool ready;
    s32 mode = gFovYMode == 2;

    if (!ready) {
        for (s32 m = 0; m < 2; m++) {
            s32 size = m ? 17 : 14;
            Gfx* list = lists[m];
            for (s32 i = 0; i < 9; i++) {
                Vtx v = ast_common_seg1_vtx_12160[i % 3];
                v.v.ob[0] = v.v.ob[0] * size + (i / 3) * 200;
                v.v.ob[1] *= size;
                vertices[m][i] = v;
            }
            for (s32 i = 0; i < 7; i++) list[i] = aGoldRingEmptySlotDL[i];
            gSPVertex(&list[7], vertices[m], 9, 0);
            gSP2Triangles(&list[8], 0, 1, 2, 0, 3, 4, 5, 0);
            gSP1Triangle(&list[9], 6, 7, 8, 0);
            gSPEndDisplayList(&list[10]);
        }
        ready = true;
    }

    RCP_SetupDL(&gMasterDisp, SETUPDL_62);
    Matrix_Push(&gGfxMatrix);
    Matrix_Translate(gGfxMatrix, mode ? -37.0f : -30.0f, mode ? 35.0f : 28.0f, -100.0f, MTXF_NEW);
    Matrix_Scale(gGfxMatrix, 0.02f, 0.02f, 0.02f, MTXF_APPLY);
    Matrix_SetGfxMtx(&gMasterDisp);
    gDPSetPrimColor(gMasterDisp++, 0, 0, 180, 180, 0, 50);
    gSPDisplayList(gMasterDisp++, lists[mode]);
    Matrix_Pop(&gGfxMatrix);
}

