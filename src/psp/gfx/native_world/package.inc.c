#include <malloc.h>
#include <pspiofilemgr.h>
#include <stdio.h>
#include "src/psp/settings_path.h"

typedef struct {
    const char* name;
    u32 offset, size, checksum;
} NativePackageInfo;

typedef struct {
    u8* data;
    unsigned usable;
} NativePackageMemory;

typedef struct {
    char executable[256];
    char log[256];
    unsigned resident;
    unsigned peak;
} NativePackageStore;

static int NativePackage_Read(SceUID fd, void* data, unsigned size) {
    u8* cursor = data;
    while (size) {
        int got = sceIoRead(fd, cursor, size);
        if (got <= 0) return 0;
        cursor += got;
        size -= got;
    }
    return 1;
}

static void NativePackage_Init(NativePackageStore* store, const char* executable) {
    size_t length = __builtin_strlen(executable);
    if (length >= sizeof(store->executable)) return;
    if (length >= 4 && !__builtin_memcmp(executable + length - 4, ".prx", 4))
        PspSettingsPath_FromExecutable(store->executable, sizeof(store->executable), executable, "EBOOT.PBP");
    else
        __builtin_memcpy(store->executable, executable, length + 1);
#ifndef NATIVE_WORLD_QUIET
    PspSettingsPath_FromExecutable(store->log, sizeof(store->log), executable, "native-residency.log");
#endif
}

static void NativePackage_Log(const NativePackageStore* store, const NativePackageInfo* info,
                              const char* event, unsigned elapsed, unsigned usable) {
#ifndef NATIVE_WORLD_QUIET
    char line[224];
    int length = snprintf(line, sizeof(line),
                          "%s %s payload=%u usable=%u resident=%u peak=%u staging=56 us=%u\n",
                          info->name, event, info->size, usable, store->resident, store->peak, elapsed);
    SceUID fd = sceIoOpen(store->log, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_APPEND, 0666);
    if (fd >= 0) {
        if (length > 0 && length < sizeof(line)) sceIoWrite(fd, line, length);
        sceIoClose(fd);
    }
#endif
}

static void NativePackage_Load(NativePackageStore* store, NativePackageMemory* memory,
                               const NativePackageInfo* info, const u8* expected) {
    unsigned start = sceKernelGetSystemTimeLow();
    u32 pbp[10], base = 0;
    u8 signature[16];
    u8* data = NULL;
    unsigned usable = 0;
    const char* failure = "open";
    SceUID fd = sceIoOpen(store->executable, PSP_O_RDONLY, 0);
    if (fd < 0) goto done;
    failure = "header";
    if (!NativePackage_Read(fd, pbp, sizeof(pbp)) || pbp[0] != 0x50425000 ||
        pbp[9] < sizeof(pbp) || pbp[9] < pbp[8]) goto done;
    base = pbp[9];
    if (sceIoLseek(fd, base, PSP_SEEK_SET) != base ||
        !NativePackage_Read(fd, signature, sizeof(signature)) ||
        __builtin_memcmp(signature, expected, sizeof(signature))) goto done;
    failure = "seek";
    if (sceIoLseek(fd, (SceOff)base + info->offset, PSP_SEEK_SET) != (SceOff)base + info->offset) goto done;
    failure = "memory";
    data = memalign(64, info->size);
    if (!data) goto done;
    usable = malloc_usable_size(data);
    if (store->resident + usable > store->peak) store->peak = store->resident + usable;
    failure = "read";
    if (!NativePackage_Read(fd, data, info->size)) goto done;
    failure = "checksum";
    u32 checksum = 2166136261U;
    for (unsigned i = 0; i < info->size; i++) checksum = (checksum ^ data[i]) * 16777619U;
    if (checksum != info->checksum) goto done;
    sceKernelDcacheWritebackRange(data, info->size);
    memory->data = data;
    memory->usable = usable;
    store->resident += usable;
    data = NULL;
    failure = "loaded";

done:
    if (fd >= 0) sceIoClose(fd);
    free(data);
    NativePackage_Log(store, info, failure, sceKernelGetSystemTimeLow() - start, usable);
}

static void NativePackage_Release(NativePackageStore* store, NativePackageMemory* memory,
                                  const NativePackageInfo* info) {
    unsigned start = sceKernelGetSystemTimeLow();
    unsigned usable = memory->usable;
    free(memory->data);
    *memory = (NativePackageMemory){0};
    store->resident -= usable;
    NativePackage_Log(store, info, "released", sceKernelGetSystemTimeLow() - start, usable);
}
