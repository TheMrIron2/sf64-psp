static NativePackageStore sWorldPackageStore;
static NativePackageMemory sWorldPackageMemory[ARRAY_COUNT(sWorldPackages) + 1];
static unsigned sWorldMissionPackage;
static unsigned sWorldRequestedPackage;
static unsigned sWorldPresentationPackage;

static inline const void* World_Resource(u32 ref) {
    const u8* base = sWorldPackageMemory[ref >> 24].data;
    return base ? base + (ref & 0x00ffffffU) : NULL;
}

void World_ResidencyInit(const char* executable) {
    NativePackage_Init(&sWorldPackageStore, executable);
}

void World_ResidencyBegin(const Gfx* dl) {
    unsigned desired = dl && dl->words.w0 == WORLD_MISSION_COMMAND && PspSettings_UseFastGraphics() ?
        World_PackageForLevel((int)dl->words.w1) : 0;
    sWorldPresentationPackage = desired;
    if (sWorldRequestedPackage == desired) return;
    if (sWorldMissionPackage) {
        // Wait before releasing addresses that may still be in a GE list
        if (sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE) < 0) return;
        for (const WorldTextureBank* bank = sWorldBanks; bank->image; bank++) {
            if (bank->ref >> 24 == sWorldMissionPackage)
                PspGfxGuTexture_InvalidateRgba16(World_Resource(bank->ref));
        }
        NativePackage_Release(&sWorldPackageStore, &sWorldPackageMemory[sWorldMissionPackage],
                              &sWorldPackages[sWorldMissionPackage - 1]);
        sWorldMissionPackage = 0;
    }
    sWorldRequestedPackage = desired;
    if (!desired) return;
    if (!sWorldPackageMemory[1].data)
        NativePackage_Load(&sWorldPackageStore, &sWorldPackageMemory[1], &sWorldPackages[0], sWorldPackageSignature);
    if (!sWorldPackageMemory[1].data) return;
    NativePackage_Load(&sWorldPackageStore, &sWorldPackageMemory[desired],
                       &sWorldPackages[desired - 1], sWorldPackageSignature);
    if (sWorldPackageMemory[desired].data) sWorldMissionPackage = desired;
}

int World_UsesModel(unsigned model, int level) {
    unsigned package = sWorldModelPackages[model];
    return package == 1 || package == World_PackageForLevel(level);
}

static inline int World_ModelAvailable(unsigned model) {
    unsigned package = sWorldModelPackages[model];
    return package == 1 ? sWorldPackageMemory[1].data != NULL :
                         package == sWorldMissionPackage && sWorldPresentationPackage == sWorldMissionPackage;
}

static inline const WorldTexture* World_Texture(unsigned material) {
    return World_Resource(sWorldTextureRefs[material]);
}

static inline const WorldSpan* World_Span(unsigned span) {
    return World_Resource(sWorldSpanRefs[span]);
}

static inline const WorldMeshInfo* World_MeshInfo(unsigned model) {
    return World_Resource(sWorldMeshRefs[model]);
}

static int World_CanRenderBolse(unsigned pool) {
    return pool < GFX_TASK_POOL_COUNT && sWorldMissionPackage == World_PackageForLevel(LEVEL_BOLSE) &&
           sWorldPresentationPackage == sWorldMissionPackage;
}
