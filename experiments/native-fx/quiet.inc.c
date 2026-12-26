static Gfx* quietStart;
static Mtx* quietBase;
static int quietRadio;

static __attribute__((noinline)) u32 quiet_revision(void) {
    static Gfx commands[384];
    static Mtx matrices[16];
    static int previousCount, previousSlots;
    static u32 revision;
    int count = gMasterDisp - quietStart - 1;
    int slots = gGfxMtx - quietBase;
    int changed = count != previousCount || slots != previousSlots;

    if (!quietRadio || gRadioState || gCurrentLevel != LEVEL_MACBETH || gPlayState == PLAY_PAUSE ||
        gLevelMode != LEVELMODE_ON_RAILS || !gShowHud || count <= 0 || count > 384 || slots < 0 || slots > 16) {
        previousCount = 0;
        return 0;
    }
    for (int i = 0; i < count; i++) {
        Gfx g = quietStart[i + 1];

        if ((g.words.w0 >> 24) == PSP_RENDERER_DL_OP_MTXF &&
            g.words.w1 >= (u32)quietBase && g.words.w1 < (u32)gGfxMtx) {
            g.words.w1 -= (u32)quietBase;
        }
        changed |= g.words.w0 != commands[i].words.w0 || g.words.w1 != commands[i].words.w1;
        commands[i] = g;
    }
    if (changed || __builtin_memcmp(quietBase, matrices, slots * sizeof(Mtx))) {
        __builtin_memcpy(matrices, quietBase, slots * sizeof(Mtx));
        previousCount = count;
        previousSlots = slots;
        if (++revision == 0) revision++;
    }
    return revision;
}
