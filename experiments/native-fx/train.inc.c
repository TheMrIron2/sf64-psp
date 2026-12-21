static void Macbeth_DrawFixedPart(Limb** skeleton, s32 parent, s32 index) {
    Vec3f* pos = &skeleton[parent]->trans;

    Matrix_Push(&gGfxMatrix);
    Matrix_Translate(gGfxMatrix, pos->x, pos->y, pos->z, MTXF_APPLY);
    Matrix_SetGfxMtx(&gMasterDisp);
    gSPDisplayList(gMasterDisp++, skeleton[index]->dList);
    Matrix_Pop(&gGfxMatrix);
}

// The chassis pose is fixed and its wheels are drawn separately
static void Macbeth_DrawChassis(void) {
    gSPSetGeometryMode(gMasterDisp++, G_CULL_BACK);
    Matrix_SetGfxMtx(&gMasterDisp);
    gSPDisplayList(gMasterDisp++, D_MA_602EBB8[12]->dList);
    Macbeth_DrawFixedPart(D_MA_602EBB8, 9, 4);
    gSPClearGeometryMode(gMasterDisp++, G_CULL_BACK);
    Macbeth_DrawFixedPart(D_MA_602EBB8, 8, 5);
    Macbeth_DrawFixedPart(D_MA_602EBB8, 7, 6);
    gSPSetGeometryMode(gMasterDisp++, G_CULL_BACK);
    Matrix_SetGfxMtx(&gMasterDisp);
    gSPDisplayList(gMasterDisp++, D_MA_602EBB8[1]->dList);
}

