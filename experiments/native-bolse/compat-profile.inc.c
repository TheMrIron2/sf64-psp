typedef struct {
    u32 start, geometry, renderMode;
    unsigned combine, textured;
} WorldProfileCall;

typedef struct {
    const Gfx* child;
    u32 geometry, renderMode;
    unsigned combine, textured, visits[2], us[2], commands[2];
} WorldProfileEntry;

static WorldProfileEntry sWorldProfile[512];
static unsigned sWorldProfileSamples[2], sWorldProfileChildren[PSP_GFX_DL_MAX_DEPTH];
static int sWorldProfileActive;

static void World_ProfileSample(unsigned tick) {
    static unsigned lastTick;
    sWorldProfileActive = tick >= 2840 && tick < 3000 && (tick & 3) == 0 && tick != lastTick;
    lastTick = tick;
    if (!sWorldProfileActive) return;
    sWorldProfileSamples[0]++;
    if (tick >= 2920 && tick < 2960) sWorldProfileSamples[1]++;
}

static WorldProfileCall World_ProfileBegin(const PspGfxDlContext* ctx, unsigned depth) {
    if (!sWorldProfileActive || !ctx->worldRegion || depth >= ARRAY_COUNT(sWorldProfileChildren))
        return (WorldProfileCall) {0};
    sWorldProfileChildren[depth] = 0;
    return (WorldProfileCall) {sceKernelGetSystemTimeLow(), ctx->geometryMode, ctx->otherModeL,
                              ctx->combineMode, ctx->textureEnabled};
}

static void World_ProfileEnd(const WorldProfileCall* call, const Gfx* child, unsigned depth, unsigned commands) {
    if (!call->start) return;
    unsigned total = sceKernelGetSystemTimeLow() - call->start;
    unsigned children = sWorldProfileChildren[depth];
    unsigned us = total > children ? total - children : 0;
    if (depth) sWorldProfileChildren[depth - 1] += total;
    unsigned slot = (((uintptr_t)child >> 3) ^ ((uintptr_t)child >> 12) ^ call->geometry ^
                     call->renderMode ^ call->combine) & (ARRAY_COUNT(sWorldProfile) - 1);
    for (unsigned i = 0; i < ARRAY_COUNT(sWorldProfile); i++) {
        WorldProfileEntry* e = &sWorldProfile[slot];
        if (!e->child)
            *e = (WorldProfileEntry) {child, call->geometry, call->renderMode, call->combine, call->textured};
        if (e->child == child && e->geometry == call->geometry && e->renderMode == call->renderMode &&
            e->combine == call->combine && e->textured == call->textured) {
            e->visits[0]++;
            e->us[0] += us;
            e->commands[0] += commands;
            if (gWorldStats.tick >= 2920 && gWorldStats.tick < 2960) {
                e->visits[1]++;
                e->us[1] += us;
                e->commands[1] += commands;
            }
            return;
        }
        slot = (slot + 1) & (ARRAY_COUNT(sWorldProfile) - 1);
    }
}

void World_SaveCompatibilityProfile(void) {
    FILE* file = fopen("host0:/corneria-compat.csv", "w");
    if (!file) return;
    fprintf(file, "setup_anchor,%08lx,%u,%u\n", (unsigned long)gRcpSetupDLs,
            sWorldProfileSamples[0], sWorldProfileSamples[1]);
    fputs("address,geometry,render_mode,combine,textured,visits,us,commands,heavy_visits,heavy_us,heavy_commands\n", file);
    for (unsigned i = 0; i < ARRAY_COUNT(sWorldProfile); i++) {
        const WorldProfileEntry* e = &sWorldProfile[i];
        if (!e->child) continue;
        fprintf(file, "%08lx,%08lx,%08lx,%u,%u,%u,%u,%u,%u,%u,%u\n",
                (unsigned long)e->child, (unsigned long)e->geometry, (unsigned long)e->renderMode,
                e->combine, e->textured, e->visits[0], e->us[0], e->commands[0],
                e->visits[1], e->us[1], e->commands[1]);
    }
    fclose(file);
}
