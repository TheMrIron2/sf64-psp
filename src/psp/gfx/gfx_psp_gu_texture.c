#include "src/psp/gfx/gfx_psp_gu_texture.h"

#include "src/psp/gfx/gfx_psp_color.h"
#include "src/psp/gfx/gfx_psp_gu_device.h"
#include "src/psp/hw_counter_profile.h"
#include "src/psp/texture_attribution.h"
#include "src/psp/profiler.h"

#include <malloc.h>
#include <pspkernel.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <pspgu.h>

#define PSP_GFX_GU_TEXTURE_CACHE_SLOTS 128
#define PSP_GFX_GU_TEXTURE_CACHE_BYTES (1261568U)
#define PSP_GFX_GU_TEXTURE_RAM_CACHE_BYTES (2U * 1024U * 1024U)
#define PSP_GFX_GU_TEXTURE_MIN_DIMENSION 8
#define PSP_GFX_GU_TEXTURE_MAX_DIMENSION 512
#define PSP_GFX_GU_TEXTURE_BYTES_PER_PIXEL 4
#define PSP_GFX_GU_TEXTURE_ARENA_ALIGNMENT 64U
#define PSP_GFX_GU_TEXTURE_UNCACHED_ALIAS 0x40000000U
#define PSP_GFX_GU_TEXTURE_ARENA_BLOCKS ((PSP_GFX_GU_TEXTURE_CACHE_SLOTS * 2) + 1)
#define PSP_GFX_GU_TEXTURE_LOOKUP_SET_COUNT 128
#define PSP_GFX_GU_TEXTURE_LOOKUP_CANDIDATES 2

typedef char PspGfxGuTextureLookupIndexCheck[
    (PSP_GFX_GU_TEXTURE_CACHE_SLOTS < 256) ? 1 : -1
];
typedef char PspGfxGuTextureLookupSetCheck[
    ((PSP_GFX_GU_TEXTURE_LOOKUP_SET_COUNT & (PSP_GFX_GU_TEXTURE_LOOKUP_SET_COUNT - 1)) == 0) ? 1 : -1
];

typedef enum {
    PSP_GFX_GU_TEXTURE_STORAGE_RAM,
    PSP_GFX_GU_TEXTURE_STORAGE_EDRAM,
} PspGfxGuTextureStorage;

typedef struct {
    int valid;
    int retired;
    const void* pixels;
    const u16* palette;
    PspGfxTextureFormat format;
    u32 width;
    u32 height;
    u32 uploadWidth;
    u32 uploadHeight;
    u8 premultiply;
    u8 softCoverage;
    u8 envBlend;
    u8 mirrorS;
    u8 mirrorT;
    u32 primitiveColor;
    u32 environmentColor;
    void* data;
    u32 dataBytes;
    u32 generation;
    u32 lastFrame;
    u32 age;
    u8 psm;
    u8 storage;
    u8 arenaAllocated;
    u32 arenaOffset;
    u8 mutableRetired;
} PspGfxGuTextureEntry;

typedef struct {
    u32 offset;
    u32 bytes;
    u8 active;
    u8 allocated;
} PspGfxGuTextureArenaBlock;

static PspGfxGuTextureEntry sPspGfxGuTextureEntries[PSP_GFX_GU_TEXTURE_CACHE_SLOTS];
static u32 sPspGfxGuTextureFrame;
static u32 sPspGfxGuTextureAge;
static u32 sPspGfxGuTextureGeneration;
static u32 sPspGfxGuTextureEvictEpoch;
static u32 sPspGfxGuTextureUsedBytes;
static u32 sPspGfxGuTextureEdramUsedBytes;
static u32 sPspGfxGuTextureRamUsedBytes;
static u32 sPspGfxGuTextureCacheBytes = PSP_GFX_GU_TEXTURE_CACHE_BYTES;
static u32 sPspGfxGuTextureValidEntries;
static int sPspGfxGuTextureInitialized;
static void* sPspGfxGuTextureArenaBase;
static u32 sPspGfxGuTextureArenaBytes;
static PspGfxGuTextureArenaBlock sPspGfxGuTextureArenaBlocks[PSP_GFX_GU_TEXTURE_ARENA_BLOCKS];
static u8 sPspGfxGuTextureLookup[PSP_GFX_GU_TEXTURE_LOOKUP_SET_COUNT][PSP_GFX_GU_TEXTURE_LOOKUP_CANDIDATES];
static u8 sPspGfxGuTextureRgba16Lookup[PSP_GFX_GU_TEXTURE_LOOKUP_SET_COUNT]
                                      [PSP_GFX_GU_TEXTURE_LOOKUP_CANDIDATES];

static u32 psp_gfx_gu_texture_next_power_of_two(u32 value) {
    u32 result = PSP_GFX_GU_TEXTURE_MIN_DIMENSION;

    if (value > PSP_GFX_GU_TEXTURE_MAX_DIMENSION) {
        return 0;
    }
    while (result < value) {
        result <<= 1;
    }
    return result;
}

static u32 psp_gfx_gu_texture_ram_cache_bytes(void) {
    return PSP_GFX_GU_TEXTURE_RAM_CACHE_BYTES;
}

static u32 psp_gfx_gu_texture_supported_cache_bytes(void) {
    u32 cacheBytes = sPspGfxGuTextureCacheBytes;
    u32 ramBytes = psp_gfx_gu_texture_ram_cache_bytes();

    return (ramBytes > cacheBytes) ? ramBytes : cacheBytes;
}

static u32 psp_gfx_gu_texture_align_arena_bytes(u32 bytes) {
    if (bytes > (0xFFFFFFFFU - (PSP_GFX_GU_TEXTURE_ARENA_ALIGNMENT - 1U))) {
        return 0;
    }
    return (bytes + (PSP_GFX_GU_TEXTURE_ARENA_ALIGNMENT - 1U)) &
           ~(PSP_GFX_GU_TEXTURE_ARENA_ALIGNMENT - 1U);
}

static u32 psp_gfx_gu_texture_arena_reserved_bytes(u32 dataBytes) {
    return psp_gfx_gu_texture_align_arena_bytes(dataBytes);
}

static void psp_gfx_gu_texture_arena_init(void* base, u32 bytes) {
    memset(sPspGfxGuTextureArenaBlocks, 0, sizeof(sPspGfxGuTextureArenaBlocks));
    sPspGfxGuTextureArenaBase = base;
    sPspGfxGuTextureArenaBytes = bytes;
    sPspGfxGuTextureArenaBlocks[0].bytes = bytes;
    sPspGfxGuTextureArenaBlocks[0].active = 1;
}

static int psp_gfx_gu_texture_arena_find_free_block(void) {
    u32 i;

    for (i = 0; i < PSP_GFX_GU_TEXTURE_ARENA_BLOCKS; i++) {
        if (!sPspGfxGuTextureArenaBlocks[i].active) {
            return (int) i;
        }
    }
    return -1;
}

static void* psp_gfx_gu_texture_arena_alloc(u32 bytes, u32* offset) {
    u32 i;
    u32 alignedBytes = psp_gfx_gu_texture_align_arena_bytes(bytes);

    if ((alignedBytes == 0) || (alignedBytes > sPspGfxGuTextureArenaBytes)) {
        return NULL;
    }
    for (i = 0; i < PSP_GFX_GU_TEXTURE_ARENA_BLOCKS; i++) {
        PspGfxGuTextureArenaBlock* block = &sPspGfxGuTextureArenaBlocks[i];
        int splitIndex;

        if (!block->active || block->allocated || (block->bytes < alignedBytes)) {
            continue;
        }
        if (block->bytes != alignedBytes) {
            splitIndex = psp_gfx_gu_texture_arena_find_free_block();
            if (splitIndex < 0) {
                return NULL;
            }
            sPspGfxGuTextureArenaBlocks[splitIndex].offset = block->offset + alignedBytes;
            sPspGfxGuTextureArenaBlocks[splitIndex].bytes = block->bytes - alignedBytes;
            sPspGfxGuTextureArenaBlocks[splitIndex].active = 1;
            sPspGfxGuTextureArenaBlocks[splitIndex].allocated = 0;
            block->bytes = alignedBytes;
        }
        block->allocated = 1;
        *offset = block->offset;
        return (void*) ((uintptr_t) sPspGfxGuTextureArenaBase + block->offset);
    }
    return NULL;
}

static int psp_gfx_gu_texture_arena_free(u32 offset) {
    PspGfxGuTextureArenaBlock* released = NULL;
    PspGfxGuTextureArenaBlock* left = NULL;
    PspGfxGuTextureArenaBlock* right = NULL;
    u32 i;

    // Free spans are already merged so only the two neighbours can join
    for (i = 0; i < PSP_GFX_GU_TEXTURE_ARENA_BLOCKS; i++) {
        PspGfxGuTextureArenaBlock* block = &sPspGfxGuTextureArenaBlocks[i];

        if (!block->active) continue;
        if (block->allocated) {
            if (block->offset == offset) released = block;
        } else if (block->offset + block->bytes == offset) {
            left = block;
        } else if (block->offset > offset && (!right || block->offset < right->offset)) {
            right = block;
        }
    }
    if (!released) return 0;
    released->allocated = 0;
    if (left) {
        left->bytes += released->bytes;
        released->active = 0;
        released = left;
    }
    if (right && released->offset + released->bytes == right->offset) {
        released->bytes += right->bytes;
        right->active = 0;
    }
    return 1;
}

static int psp_gfx_gu_texture_dimensions(const PspGfxTextureRequest* request, u32* uploadWidth,
                                         u32* uploadHeight, u32* dataBytes) {
    u32 width;
    u32 height;
    u32 pixels;

    if ((request == NULL) || (request->width == 0) || (request->height == 0) || (uploadWidth == NULL) ||
        (uploadHeight == NULL) || (dataBytes == NULL)) {
        return 0;
    }
    width = psp_gfx_gu_texture_next_power_of_two(request->width);
    height = psp_gfx_gu_texture_next_power_of_two(request->height);
    if ((width == 0) || (height == 0)) {
        return 0;
    }
    if (request->mirrorS) {
        if (width > (PSP_GFX_GU_TEXTURE_MAX_DIMENSION / 2U)) {
            return 0;
        }
        width <<= 1;
    }
    if (request->mirrorT) {
        if (height > (PSP_GFX_GU_TEXTURE_MAX_DIMENSION / 2U)) {
            return 0;
        }
        height <<= 1;
    }
    if ((width > PSP_GFX_GU_TEXTURE_MAX_DIMENSION) || (height > PSP_GFX_GU_TEXTURE_MAX_DIMENSION) ||
        (height > (0xFFFFFFFFU / width))) {
        return 0;
    }
    pixels = width * height;
    if (pixels > (psp_gfx_gu_texture_supported_cache_bytes() / PSP_GFX_GU_TEXTURE_BYTES_PER_PIXEL)) {
        return 0;
    }
    *uploadWidth = width;
    *uploadHeight = height;
    *dataBytes = pixels * PSP_GFX_GU_TEXTURE_BYTES_PER_PIXEL;
    return 1;
}

static int psp_gfx_gu_texture_request_supported(const PspGfxTextureRequest* request) {
    u32 uploadWidth;
    u32 uploadHeight;
    u32 dataBytes;

    if ((request == NULL) || (request->pixels == NULL)) {
        return 0;
    }
    if ((request->format != PSP_GFX_TEXTURE_CI4) && (request->format != PSP_GFX_TEXTURE_CI8) &&
        (request->format != PSP_GFX_TEXTURE_RGBA16) && (request->format != PSP_GFX_TEXTURE_RGBA32) &&
        (request->format != PSP_GFX_TEXTURE_IA8) && (request->format != PSP_GFX_TEXTURE_IA16)) {
        return 0;
    }
    if (((request->format == PSP_GFX_TEXTURE_CI4) || (request->format == PSP_GFX_TEXTURE_CI8)) &&
        (request->palette == NULL)) {
        return 0;
    }
    return psp_gfx_gu_texture_dimensions(request, &uploadWidth, &uploadHeight, &dataBytes);
}

static u32 psp_gfx_gu_texture_lookup_hash_word(u32 hash, u32 value) {
    hash ^= value;
    hash *= 16777619U;
    return hash;
}

static u32 psp_gfx_gu_texture_lookup_set(const PspGfxTextureRequest* request) {
    u32 hash = 2166136261U;
    u32 pixels = (u32) (uintptr_t) request->pixels;
    u32 palette = (u32) (uintptr_t) request->palette;

    hash = psp_gfx_gu_texture_lookup_hash_word(hash, pixels >> 3);
    hash = psp_gfx_gu_texture_lookup_hash_word(hash, palette >> 3);
    hash = psp_gfx_gu_texture_lookup_hash_word(hash, (u32) request->format);
    hash = psp_gfx_gu_texture_lookup_hash_word(hash, request->width);
    hash = psp_gfx_gu_texture_lookup_hash_word(hash, request->height);
    hash = psp_gfx_gu_texture_lookup_hash_word(hash, request->premultiply);
    hash = psp_gfx_gu_texture_lookup_hash_word(hash, request->softCoverage);
    hash = psp_gfx_gu_texture_lookup_hash_word(hash, request->envBlend);
    hash = psp_gfx_gu_texture_lookup_hash_word(hash, request->mirrorS);
    hash = psp_gfx_gu_texture_lookup_hash_word(hash, request->mirrorT);
    hash = psp_gfx_gu_texture_lookup_hash_word(hash, request->primitiveColor);
    hash = psp_gfx_gu_texture_lookup_hash_word(hash, request->environmentColor);
    return hash & (PSP_GFX_GU_TEXTURE_LOOKUP_SET_COUNT - 1);
}

static u32 psp_gfx_gu_texture_rgba16_lookup_set(const PspGfxTextureRequest* request) {
    u32 hash = (u32) (uintptr_t) request->pixels >> 3;

    hash ^= request->width << 3;
    hash ^= request->height << 11;
    hash ^= (u32) request->premultiply << 19;
    hash ^= hash >> 7;
    return hash & (PSP_GFX_GU_TEXTURE_LOOKUP_SET_COUNT - 1);
}

static void psp_gfx_gu_texture_remember_lookup(
    u8 lookup[][PSP_GFX_GU_TEXTURE_LOOKUP_CANDIDATES], u32 set, u32 index) {
    u8 encodedIndex = (u8) (index + 1);

    if (lookup[set][0] != encodedIndex) {
        lookup[set][1] = lookup[set][0];
        lookup[set][0] = encodedIndex;
    }
}

static PspHwTextureCacheClass psp_gfx_gu_texture_hw_class(PspGfxTextureFormat format) {
    if (format == PSP_GFX_TEXTURE_CI8) {
        return PSP_HW_TEXTURE_CACHE_CI8;
    }
    if (format == PSP_GFX_TEXTURE_RGBA16) {
        return PSP_HW_TEXTURE_CACHE_RGBA16;
    }
    if (format == PSP_GFX_TEXTURE_RGBA32) {
        return PSP_HW_TEXTURE_CACHE_RGBA32;
    }
    return PSP_HW_TEXTURE_CACHE_CONVERTED;
}


#if PROFILE_PHASES
static PspProfileTextureCacheClass psp_gfx_gu_texture_profile_class(PspGfxTextureFormat format) {
    if (format == PSP_GFX_TEXTURE_CI8) {
        return PSP_PROFILE_TEXTURE_CACHE_CI8;
    }
    if (format == PSP_GFX_TEXTURE_RGBA16) {
        return PSP_PROFILE_TEXTURE_CACHE_RGBA16;
    }
    if (format == PSP_GFX_TEXTURE_RGBA32) {
        return PSP_PROFILE_TEXTURE_CACHE_RGBA32;
    }
    return PSP_PROFILE_TEXTURE_CACHE_CONVERTED;
}

static u64 psp_gfx_gu_texture_hash_word(u64 hash, u32 value) {
    u32 i;

    for (i = 0; i < 4; i++) {
        hash ^= (u8) (value >> (i * 8));
        hash *= 1099511628211ULL;
    }
    return hash;
}

static u64 psp_gfx_gu_texture_base_hash(const PspGfxTextureRequest* request) {
    u64 hash = 1469598103934665603ULL;
    u64 pixels = (u64) (uintptr_t) request->pixels;

    hash = psp_gfx_gu_texture_hash_word(hash, (u32) pixels);
    hash = psp_gfx_gu_texture_hash_word(hash, (u32) (pixels >> 32));
    hash = psp_gfx_gu_texture_hash_word(hash, (u32) request->format);
    return hash;
}

static u64 psp_gfx_gu_texture_key_hash(const PspGfxTextureRequest* request) {
    u64 hash = psp_gfx_gu_texture_base_hash(request);
    u64 palette = (u64) (uintptr_t) request->palette;

    hash = psp_gfx_gu_texture_hash_word(hash, (u32) palette);
    hash = psp_gfx_gu_texture_hash_word(hash, (u32) (palette >> 32));
    hash = psp_gfx_gu_texture_hash_word(hash, request->width);
    hash = psp_gfx_gu_texture_hash_word(hash, request->height);
    hash = psp_gfx_gu_texture_hash_word(hash, request->premultiply);
    hash = psp_gfx_gu_texture_hash_word(hash, request->softCoverage);
    hash = psp_gfx_gu_texture_hash_word(hash, request->envBlend);
    hash = psp_gfx_gu_texture_hash_word(hash, request->mirrorS);
    hash = psp_gfx_gu_texture_hash_word(hash, request->mirrorT);
    hash = psp_gfx_gu_texture_hash_word(hash, request->primitiveColor);
    hash = psp_gfx_gu_texture_hash_word(hash, request->environmentColor);
    return hash;
}

static u64 psp_gfx_gu_texture_entry_key_hash(const PspGfxGuTextureEntry* entry) {
    PspGfxTextureRequest request = { 0 };

    request.pixels = entry->pixels;
    request.palette = entry->palette;
    request.format = entry->format;
    request.width = entry->width;
    request.height = entry->height;
    request.premultiply = entry->premultiply;
    request.softCoverage = entry->softCoverage;
    request.envBlend = entry->envBlend;
    request.mirrorS = entry->mirrorS;
    request.mirrorT = entry->mirrorT;
    request.primitiveColor = entry->primitiveColor;
    request.environmentColor = entry->environmentColor;
    return psp_gfx_gu_texture_key_hash(&request);
}
#endif

static int psp_gfx_gu_texture_entry_matches(const PspGfxGuTextureEntry* entry,
                                            const PspGfxTextureRequest* request) {
    return entry->valid && (entry->pixels == request->pixels) && (entry->palette == request->palette) &&
           (entry->format == request->format) && (entry->width == request->width) &&
           (entry->height == request->height) && (entry->premultiply == request->premultiply) &&
           (entry->softCoverage == request->softCoverage) && (entry->envBlend == request->envBlend) &&
           (entry->mirrorS == request->mirrorS) && (entry->mirrorT == request->mirrorT) &&
           (entry->primitiveColor == request->primitiveColor) &&
           (entry->environmentColor == request->environmentColor);
}

static int psp_gfx_gu_texture_mutable_refresh_candidate(
    const PspGfxGuTextureEntry* entry, const PspGfxTextureRequest* request,
    u32 dataBytes, u32 uploadWidth, u32 uploadHeight, int psm) {
    if (!entry->mutableRetired || entry->valid || !entry->retired || (entry->data == NULL) ||
        !entry->arenaAllocated || (entry->storage != PSP_GFX_GU_TEXTURE_STORAGE_EDRAM) ||
        (entry->lastFrame + 1U >= sPspGfxGuTextureFrame)) {
        return 0;
    }
    return (entry->pixels == request->pixels) && (entry->palette == request->palette) &&
           (entry->format == request->format) && (entry->width == request->width) &&
           (entry->height == request->height) && (entry->uploadWidth == uploadWidth) &&
           (entry->uploadHeight == uploadHeight) && (entry->dataBytes == dataBytes) &&
           (entry->psm == psm) && (entry->premultiply == request->premultiply) &&
           (entry->softCoverage == request->softCoverage) &&
           (entry->envBlend == request->envBlend) && (entry->mirrorS == request->mirrorS) &&
           (entry->mirrorT == request->mirrorT) &&
           (entry->primitiveColor == request->primitiveColor) &&
           (entry->environmentColor == request->environmentColor);
}

static int psp_gfx_gu_texture_find_mutable_refresh_entry(
    const PspGfxTextureRequest* request, u32 dataBytes, u32 uploadWidth, u32 uploadHeight, int psm) {
    u32 i;

    for (i = 0; i < PSP_GFX_GU_TEXTURE_CACHE_SLOTS; i++) {
        if (psp_gfx_gu_texture_mutable_refresh_candidate(
                &sPspGfxGuTextureEntries[i], request, dataBytes, uploadWidth, uploadHeight, psm)) {
            return (int) i;
        }
    }
    return -1;
}

static void psp_gfx_gu_texture_release_entry(PspGfxGuTextureEntry* entry) {
    if (entry->data != NULL) {
        if (entry->arenaAllocated) {
            psp_gfx_gu_texture_arena_free(entry->arenaOffset);
        } else {
            free(entry->data);
        }
        sPspGfxGuTextureUsedBytes -= entry->dataBytes;
        if (entry->storage == PSP_GFX_GU_TEXTURE_STORAGE_EDRAM) {
            sPspGfxGuTextureEdramUsedBytes -= entry->dataBytes;
        } else {
            sPspGfxGuTextureRamUsedBytes -= entry->dataBytes;
        }
    }
    if (entry->valid) {
        sPspGfxGuTextureValidEntries--;
    }
    if (entry->data != NULL || entry->valid) {
        sPspGfxGuTextureEvictEpoch++;
    }
    memset(entry, 0, sizeof(*entry));
}

#if PROFILE_HW_COUNTERS
static void psp_gfx_gu_texture_note_retirement(const PspGfxGuTextureEntry* entry, PspHwTextureRetireReason reason) {
    PspGfxTextureRequest request;

    if (entry->data == NULL) {
        return;
    }
    request.pixels = entry->pixels;
    request.palette = entry->palette;
    request.format = entry->format;
    request.width = entry->width;
    request.height = entry->height;
    request.premultiply = entry->premultiply;
    request.softCoverage = entry->softCoverage;
    request.envBlend = entry->envBlend;
    request.mirrorS = entry->mirrorS;
    request.mirrorT = entry->mirrorT;
    request.primitiveColor = entry->primitiveColor;
    request.environmentColor = entry->environmentColor;
    PspHwCounterProfile_TextureRetire(&request, reason, entry->dataBytes, entry->retired,
                                     entry->storage == PSP_GFX_GU_TEXTURE_STORAGE_EDRAM);
}
#else
#define psp_gfx_gu_texture_note_retirement(entry, reason) ((void) 0)
#endif

static void psp_gfx_gu_texture_evict_entry(PspGfxGuTextureEntry* entry) {
    if (entry->data != NULL) {
        PspHwTextureCacheClass hwClass = psp_gfx_gu_texture_hw_class(entry->format);

        PspHwCounterProfile_CountTextureCacheEviction(hwClass);
        (void) hwClass;
#if PROFILE_PHASES
        PspProfiler_RecordTextureCacheEviction(psp_gfx_gu_texture_profile_class(entry->format),
                                               psp_gfx_gu_texture_entry_key_hash(entry));
#endif
    }
    psp_gfx_gu_texture_release_entry(entry);
}

static int psp_gfx_gu_texture_find_free_entry(void) {
    u32 i;

    for (i = 0; i < PSP_GFX_GU_TEXTURE_CACHE_SLOTS; i++) {
        if (!sPspGfxGuTextureEntries[i].valid && !sPspGfxGuTextureEntries[i].retired &&
            (sPspGfxGuTextureEntries[i].data == NULL)) {
            return (int) i;
        }
    }
    return -1;
}

static int psp_gfx_gu_texture_entry_has_storage(const PspGfxGuTextureEntry* entry,
                                                PspGfxGuTextureStorage storage) {
    return entry->storage == storage;
}

static int psp_gfx_gu_texture_find_victim_for_storage(PspGfxGuTextureStorage storage, int restrictStorage) {
    u32 i;
    int victim = -1;
    u32 oldestAge = 0xFFFFFFFFU;

    for (i = 0; i < PSP_GFX_GU_TEXTURE_CACHE_SLOTS; i++) {
        PspGfxGuTextureEntry* entry = &sPspGfxGuTextureEntries[i];

        if ((entry->data == NULL) || (entry->lastFrame == sPspGfxGuTextureFrame) ||
            (restrictStorage && !psp_gfx_gu_texture_entry_has_storage(entry, storage))) {
            continue;
        }
        if (entry->mutableRetired) {
            continue;
        }
        if ((victim < 0) || (entry->age < oldestAge)) {
            victim = (int) i;
            oldestAge = entry->age;
        }
    }
    return victim;
}

static int psp_gfx_gu_texture_find_victim(void) {
    return psp_gfx_gu_texture_find_victim_for_storage(PSP_GFX_GU_TEXTURE_STORAGE_RAM, 0);
}


static u32 psp_gfx_gu_texture_storage_used_bytes(PspGfxGuTextureStorage storage) {
    return (storage == PSP_GFX_GU_TEXTURE_STORAGE_EDRAM) ? sPspGfxGuTextureEdramUsedBytes
                                                          : sPspGfxGuTextureRamUsedBytes;
}

static void* psp_gfx_gu_texture_edram_cached_alias(void* data) {
    return (void*) ((uintptr_t) data & ~(uintptr_t) PSP_GFX_GU_TEXTURE_UNCACHED_ALIAS);
}

static int psp_gfx_gu_texture_reserve_arena_entry(u32 dataBytes, PspGfxGuTextureStorage storage,
                                                  void** data, u32* arenaOffset) {
    int index;
    int victim;
    u32 arenaBytes = psp_gfx_gu_texture_arena_reserved_bytes(dataBytes);
    u32 cacheBytes = sPspGfxGuTextureCacheBytes;

    if ((data == NULL) || (arenaOffset == NULL) || (dataBytes > cacheBytes) || (arenaBytes == 0) ||
        (arenaBytes > cacheBytes)) {
        return -1;
    }
    for (;;) {
        while (psp_gfx_gu_texture_storage_used_bytes(storage) > (cacheBytes - dataBytes)) {
            victim = psp_gfx_gu_texture_find_victim_for_storage(storage, 1);
            if (victim < 0) {
                return -1;
            }
            psp_gfx_gu_texture_note_retirement(&sPspGfxGuTextureEntries[victim], PSP_HW_TEXTURE_EDRAM_BUDGET);
            psp_gfx_gu_texture_evict_entry(&sPspGfxGuTextureEntries[victim]);
        }
        index = psp_gfx_gu_texture_find_free_entry();
        if (index < 0) {
            victim = psp_gfx_gu_texture_find_victim();
            if (victim < 0) {
                return -1;
            }
            psp_gfx_gu_texture_note_retirement(&sPspGfxGuTextureEntries[victim], PSP_HW_TEXTURE_SLOT_PRESSURE);
            psp_gfx_gu_texture_evict_entry(&sPspGfxGuTextureEntries[victim]);
            continue;
        }
        *data = psp_gfx_gu_texture_arena_alloc(arenaBytes, arenaOffset);
        if (*data != NULL) {
            return index;
        }
        victim = psp_gfx_gu_texture_find_victim_for_storage(storage, 1);
        if (victim < 0) {
            return -1;
        }
        psp_gfx_gu_texture_note_retirement(&sPspGfxGuTextureEntries[victim], PSP_HW_TEXTURE_EDRAM_ALLOC);
        psp_gfx_gu_texture_evict_entry(&sPspGfxGuTextureEntries[victim]);
    }
}

static int psp_gfx_gu_texture_reserve_ram_entry(u32 dataBytes, void** data, u32* arenaOffset) {
    int index;
    int victim;
    u32 cacheBytes = psp_gfx_gu_texture_ram_cache_bytes();

    if ((data == NULL) || (arenaOffset == NULL) || (dataBytes > cacheBytes)) {
        return -1;
    }
    for (;;) {
        while (sPspGfxGuTextureRamUsedBytes > (cacheBytes - dataBytes)) {
            victim = psp_gfx_gu_texture_find_victim_for_storage(PSP_GFX_GU_TEXTURE_STORAGE_RAM, 1);
            if (victim < 0) {
                return -1;
            }
            psp_gfx_gu_texture_note_retirement(&sPspGfxGuTextureEntries[victim], PSP_HW_TEXTURE_RAM_BUDGET);
            psp_gfx_gu_texture_evict_entry(&sPspGfxGuTextureEntries[victim]);
        }
        index = psp_gfx_gu_texture_find_free_entry();
        if (index < 0) {
            victim = psp_gfx_gu_texture_find_victim();
            if (victim < 0) {
                return -1;
            }
            psp_gfx_gu_texture_note_retirement(&sPspGfxGuTextureEntries[victim], PSP_HW_TEXTURE_SLOT_PRESSURE);
            psp_gfx_gu_texture_evict_entry(&sPspGfxGuTextureEntries[victim]);
            continue;
        }
        *data = memalign(16, dataBytes);
        *arenaOffset = 0;
        if (*data != NULL) {
            return index;
        }
        return -1;
    }
}

static int psp_gfx_gu_texture_reserve_entry(u32 dataBytes, void** data, u32* arenaOffset,
                                            PspGfxGuTextureStorage* storage, int* arenaAllocated) {
    int index;

    *storage = PSP_GFX_GU_TEXTURE_STORAGE_RAM;
    *arenaAllocated = 0;
    index = psp_gfx_gu_texture_reserve_arena_entry(dataBytes, PSP_GFX_GU_TEXTURE_STORAGE_EDRAM,
                                                    data, arenaOffset);
    if (index >= 0) {
        *storage = PSP_GFX_GU_TEXTURE_STORAGE_EDRAM;
        *arenaAllocated = 1;
        return index;
    }
    index = psp_gfx_gu_texture_reserve_ram_entry(dataBytes, data, arenaOffset);
    return index;
}

static inline u16 psp_gfx_gu_texture_read_u16(const void* pixels, u32 index) {
    if (((uintptr_t) pixels & 1U) == 0) {
        return ((const u16*) pixels)[index];
    }
    {
        const u8* bytes = (const u8*) pixels + (index * 2);

        return (u16) (bytes[0] | ((u16) bytes[1] << 8));
    }
}

static u32 psp_gfx_gu_texture_read_rgba32(const void* pixels, u32 index) {
    const u8* bytes = (const u8*) pixels + (index * 4);

    return ((u32) bytes[3] << 24) | ((u32) bytes[2] << 16) | ((u32) bytes[1] << 8) | bytes[0];
}

static void psp_gfx_gu_texture_decode_rgba16(u16 color, u8* output) {
    output[0] = psp_gfx_color_transfer_u8((u8) ((((color >> 11) & 31U) * 255U) / 31U));
    output[1] = psp_gfx_color_transfer_u8((u8) ((((color >> 6) & 31U) * 255U) / 31U));
    output[2] = psp_gfx_color_transfer_u8((u8) ((((color >> 1) & 31U) * 255U) / 31U));
    output[3] = (color & 1U) ? 255 : 0;
}

static void psp_gfx_gu_texture_decode_rgba32(u32 color, u8* output) {
    output[0] = psp_gfx_color_transfer_u8((u8) (color >> 24));
    output[1] = psp_gfx_color_transfer_u8((u8) (color >> 16));
    output[2] = psp_gfx_color_transfer_u8((u8) (color >> 8));
    output[3] = (u8) color;
}

static int psp_gfx_gu_texture_is_dark_rgba16_mask(const u16* pixels, u32 width, u32 height) {
    u32 pixelCount = width * height;
    u32 opaqueCount = 0;
    u32 i;

    for (i = 0; i < pixelCount; i++) {
        u16 color = psp_gfx_gu_texture_read_u16(pixels, i);

        if ((color & 1U) == 0) {
            continue;
        }
        opaqueCount++;
        if (((color >> 11) & 31U) > 2U || ((color >> 6) & 31U) > 2U || ((color >> 1) & 31U) > 2U) {
            return 0;
        }
    }
    return (opaqueCount != 0) && (opaqueCount != pixelCount);
}

static u8 psp_gfx_gu_texture_filtered_rgba16_alpha(const u16* pixels, u32 width, u32 height, u32 x, u32 y) {
    static const u32 weights[3] = { 1, 2, 1 };
    u32 alpha = 0;
    s32 ky;
    s32 kx;

    for (ky = -1; ky <= 1; ky++) {
        s32 sampleY = (s32) y + ky;

        if (sampleY < 0) {
            sampleY = 0;
        } else if (sampleY >= (s32) height) {
            sampleY = (s32) height - 1;
        }
        for (kx = -1; kx <= 1; kx++) {
            s32 sampleX = (s32) x + kx;
            u32 weight = weights[kx + 1] * weights[ky + 1];

            if (sampleX < 0) {
                sampleX = 0;
            } else if (sampleX >= (s32) width) {
                sampleX = (s32) width - 1;
            }
            if ((psp_gfx_gu_texture_read_u16(pixels, ((u32) sampleY * width) + (u32) sampleX) & 1U) != 0) {
                alpha += 255U * weight;
            }
        }
    }
    return (u8) ((alpha + 8U) / 16U);
}

static u8 psp_gfx_gu_texture_soft_coverage_alpha(u8 alpha) {
    if (alpha <= 32U) {
        return 0;
    }
    return (u8) ((((u32) (alpha - 32U) * 255U) + 111U) / 223U);
}

static u32 psp_gfx_gu_texture_mirror_source_coord(u32 coord, u32 logicalSize, int mirror) {
    u32 period = psp_gfx_gu_texture_next_power_of_two(logicalSize);

    if (mirror && (coord >= period)) {
        coord = (period * 2U) - 1U - coord;
    }
    return (coord < logicalSize) ? coord : (logicalSize - 1U);
}

static void psp_gfx_gu_texture_premultiply(u8* output) {
    output[0] = (u8) (((u32) output[0] * output[3] + 127U) / 255U);
    output[1] = (u8) (((u32) output[1] * output[3] + 127U) / 255U);
    output[2] = (u8) (((u32) output[2] * output[3] + 127U) / 255U);
}

static void psp_gfx_gu_texture_apply_env_blend(const PspGfxTextureRequest* request, u8 intensity, u8* output) {
    u8 primitiveR = (u8) (request->primitiveColor & 0xFFU);
    u8 primitiveG = (u8) ((request->primitiveColor >> 8) & 0xFFU);
    u8 primitiveB = (u8) ((request->primitiveColor >> 16) & 0xFFU);
    u8 environmentR = (u8) (request->environmentColor & 0xFFU);
    u8 environmentG = (u8) ((request->environmentColor >> 8) & 0xFFU);
    u8 environmentB = (u8) ((request->environmentColor >> 16) & 0xFFU);

    output[0] = (u8) (((u32) environmentR * (255U - intensity) + ((u32) primitiveR * intensity) + 127U) / 255U);
    output[1] = (u8) (((u32) environmentG * (255U - intensity) + ((u32) primitiveG * intensity) + 127U) / 255U);
    output[2] = (u8) (((u32) environmentB * (255U - intensity) + ((u32) primitiveB * intensity) + 127U) / 255U);
}

static u32 psp_gfx_gu_texture_swizzle_offset(u32 offset, u32 log2Width) {
    u32 widthMask;
    u32 blockX;
    u32 blockY;

    if (log2Width <= 4) {
        return offset;
    }
    widthMask = (1U << log2Width) - 1U;
    blockX = offset & widthMask & ~0xFU;
    blockY = offset & (7U << log2Width);
    return (offset & ((~7U << log2Width) | 0xFU)) | (blockX << 3) |
           (blockY >> (log2Width - 4));
}

static int psp_gfx_gu_texture_should_soften_alpha(const PspGfxTextureRequest* request) {
    return (request->format == PSP_GFX_TEXTURE_RGBA16) && request->premultiply &&
           psp_gfx_gu_texture_is_dark_rgba16_mask((const u16*) request->pixels, request->width,
                                                   request->height);
}

static int psp_gfx_gu_texture_candidate_psm(const PspGfxTextureRequest* request, int softenAlpha,
                                            u32 uploadWidth, u32 uploadHeight) {
    if ((request->format == PSP_GFX_TEXTURE_CI4) || (request->format == PSP_GFX_TEXTURE_CI8) ||
        ((request->format == PSP_GFX_TEXTURE_RGBA16) && !softenAlpha)) {
        return GU_PSM_5551;
    }
    if ((request->format == PSP_GFX_TEXTURE_IA8) && !request->envBlend &&
        (uploadWidth >= 16U) && (uploadHeight >= 8U)) {
        return GU_PSM_T8;
    }
    return GU_PSM_8888;
}

static u8 sPspGfxGuTextureTransformed5[32];
static u16 sPspGfxGuTextureRedGreen[1024];
static u16 sPspGfxGuTextureBlueAlpha[64];
static u32 sPspGfxGuIa8Clut[256] __attribute__((aligned(64)));
static u32 sPspGfxGuIa8SoftClut[256] __attribute__((aligned(64)));

static void psp_gfx_gu_texture_init_transformed5(void) {
    u32 value;

    for (value = 0; value < 32U; value++) {
        u8 transformed = psp_gfx_color_transfer_u8((u8) ((value * 255U) / 31U));

        sPspGfxGuTextureTransformed5[value] = (u8) ((((u32) transformed * 31U) + 127U) / 255U);
    }
    for (value = 0; value < 1024; value++) {
        sPspGfxGuTextureRedGreen[value] = sPspGfxGuTextureTransformed5[value >> 5] |
                                         (sPspGfxGuTextureTransformed5[value & 31] << 5);
    }
    for (value = 0; value < 64; value++) {
        sPspGfxGuTextureBlueAlpha[value] = (sPspGfxGuTextureTransformed5[value >> 1] << 10) |
                                          ((value & 1) << 15);
    }
    // every ia8 byte maps to one fixed palette entry for normal or soft alpha
    for (value = 0; value < 256U; value++) {
        u8 intensity = psp_gfx_color_transfer_u8((u8) ((value >> 4) * 17U));
        u8 opacity = (u8) ((value & 15U) * 17U);
        u32 rgb = (u32) intensity | ((u32) intensity << 8) | ((u32) intensity << 16);

        sPspGfxGuIa8Clut[value] = rgb | ((u32) opacity << 24);
        sPspGfxGuIa8SoftClut[value] = rgb | ((u32) psp_gfx_gu_texture_soft_coverage_alpha(opacity) << 24);
    }
    sceKernelDcacheWritebackRange(sPspGfxGuIa8Clut, sizeof(sPspGfxGuIa8Clut));
    sceKernelDcacheWritebackRange(sPspGfxGuIa8SoftClut, sizeof(sPspGfxGuIa8SoftClut));
}

// Convert whole GE tiles in write order without per texel address calculations
static __attribute__((noinline)) void psp_gfx_gu_texture_decode_rgba16_tiles(
    const void* pixels, u32 width, u32 height, u16* output) {
    const u16* rg = sPspGfxGuTextureRedGreen;
    const u16* ba = sPspGfxGuTextureBlueAlpha;
    u32 x, y, row;

    if (((uintptr_t) pixels & 3U) == 0) {
        const u32* src32Base = (const u32*) pixels;
        u32 stride32 = width >> 1;
        u32* out32 = (u32*) output;

        for (y = 0; y < height; y += 8) {
            for (x = 0; x < stride32; x += 4) {
                const u32* src = src32Base + y * stride32 + x;

                for (row = 0; row < 8; row++, src += stride32) {
                    u32 p0 = src[0], p1 = src[1], p2 = src[2], p3 = src[3];
                    u32 c0 = p0 & 0xFFFFU, c1 = p0 >> 16;
                    u32 c2 = p1 & 0xFFFFU, c3 = p1 >> 16;
                    u32 c4 = p2 & 0xFFFFU, c5 = p2 >> 16;
                    u32 c6 = p3 & 0xFFFFU, c7 = p3 >> 16;

                    out32[0] = (u32) (rg[c0 >> 6] | ba[c0 & 63U]) |
                               ((u32) (rg[c1 >> 6] | ba[c1 & 63U]) << 16);
                    out32[1] = (u32) (rg[c2 >> 6] | ba[c2 & 63U]) |
                               ((u32) (rg[c3 >> 6] | ba[c3 & 63U]) << 16);
                    out32[2] = (u32) (rg[c4 >> 6] | ba[c4 & 63U]) |
                               ((u32) (rg[c5 >> 6] | ba[c5 & 63U]) << 16);
                    out32[3] = (u32) (rg[c6 >> 6] | ba[c6 & 63U]) |
                               ((u32) (rg[c7 >> 6] | ba[c7 & 63U]) << 16);
                    out32 += 4;
                }
            }
        }
        return;
    }
    for (y = 0; y < height; y += 8) {
        for (x = 0; x < width; x += 8) {
            for (row = 0; row < 8; row++) {
                u32 start = (y + row) * width + x;
                u32 col;

                for (col = 0; col < 8; col++) {
                    u16 color = psp_gfx_gu_texture_read_u16(pixels, start + col);
                    *output++ = rg[color >> 6] | ba[color & 63];
                }
            }
        }
    }
}

static u16 psp_gfx_gu_texture_pack_rgba16_5551(u16 color, int premultiply) {
    u16 red = sPspGfxGuTextureTransformed5[(color >> 11) & 31U];
    u16 green = sPspGfxGuTextureTransformed5[(color >> 6) & 31U];
    u16 blue = sPspGfxGuTextureTransformed5[(color >> 1) & 31U];
    u16 alpha = (color & 1U) ? 0x8000U : 0;

    if (premultiply && (alpha == 0)) {
        return 0;
    }
    return (u16) (alpha | (blue << 10) | (green << 5) | red);
}

static void psp_gfx_gu_texture_decode_ia8(const PspGfxTextureRequest* request, u32 uploadWidth,
                                          u32 uploadHeight, u8* output) {
    u32 rgb[16];
    u32 alpha[16];
    u32 log2UploadByteWidth = 0;
    u32 value;
    u32 x;
    u32 y;

    // IA8 intensity and alpha each have sixteen values per upload
    for (value = 0; value < 16; value++) {
        u8 intensity = psp_gfx_color_transfer_u8((u8) (value * 17U));
        u8 color[3] = { intensity, intensity, intensity };
        u8 opacity = (u8) (value * 17U);

        if (request->envBlend) {
            psp_gfx_gu_texture_apply_env_blend(request, intensity, color);
        }
        if (request->softCoverage) {
            opacity = psp_gfx_gu_texture_soft_coverage_alpha(opacity);
        }
        rgb[value] = (u32) color[0] | ((u32) color[1] << 8) | ((u32) color[2] << 16);
        alpha[value] = (u32) opacity << 24;
    }
    // whole textures fill each tile of four by eight texels in order
    if (request->width == uploadWidth && request->height == uploadHeight && !(uploadWidth & 3U) &&
        !(uploadHeight & 7U)) {
        const u8* row = (const u8*) request->pixels;

        for (y = 0; y < uploadHeight; y++, row += uploadWidth) {
            u32* out = (u32*) output + (y >> 3) * uploadWidth * 8U + (y & 7U) * 4U;

            for (x = 0; x < uploadWidth; x += 4, out += 32) {
                out[0] = rgb[row[x] >> 4] | alpha[row[x] & 15U];
                out[1] = rgb[row[x + 1] >> 4] | alpha[row[x + 1] & 15U];
                out[2] = rgb[row[x + 2] >> 4] | alpha[row[x + 2] & 15U];
                out[3] = rgb[row[x + 3] >> 4] | alpha[row[x + 3] & 15U];
            }
        }
        return;
    }
    if (!(uploadWidth & 3U) && !(uploadHeight & 7U)) {
        u16 sourceX[PSP_GFX_GU_TEXTURE_MAX_DIMENSION];
        const u8* pixels = (const u8*) request->pixels;

        for (x = 0; x < uploadWidth; x++) {
            sourceX[x] = (u16) psp_gfx_gu_texture_mirror_source_coord(x, request->width, request->mirrorS);
        }
        for (y = 0; y < uploadHeight; y++) {
            const u8* row = pixels + psp_gfx_gu_texture_mirror_source_coord(y, request->height, request->mirrorT) *
                                         request->width;
            u32* out = (u32*) output + (y >> 3) * uploadWidth * 8U + (y & 7U) * 4U;

            for (x = 0; x < uploadWidth; x += 4, out += 32) {
                u8 p0 = row[sourceX[x]];
                u8 p1 = row[sourceX[x + 1]];
                u8 p2 = row[sourceX[x + 2]];
                u8 p3 = row[sourceX[x + 3]];

                out[0] = rgb[p0 >> 4] | alpha[p0 & 15U];
                out[1] = rgb[p1 >> 4] | alpha[p1 & 15U];
                out[2] = rgb[p2 >> 4] | alpha[p2 & 15U];
                out[3] = rgb[p3 >> 4] | alpha[p3 & 15U];
            }
        }
        return;
    }
    while ((1U << log2UploadByteWidth) < (uploadWidth * 4U)) {
        log2UploadByteWidth++;
    }
    for (y = 0; y < uploadHeight; y++) {
        u32 sourceY = psp_gfx_gu_texture_mirror_source_coord(y, request->height, request->mirrorT);

        for (x = 0; x < uploadWidth; x++) {
            u32 sourceX = psp_gfx_gu_texture_mirror_source_coord(x, request->width, request->mirrorS);
            u8 packed = ((const u8*) request->pixels)[sourceY * request->width + sourceX];
            u32 outputOffset = psp_gfx_gu_texture_swizzle_offset((y * uploadWidth + x) * 4U,
                                                                  log2UploadByteWidth);

            ((u32*) output)[outputOffset >> 2] = rgb[packed >> 4] | alpha[packed & 0xFU];
        }
    }
}

static __attribute__((noinline)) void psp_gfx_gu_texture_decode_ci8_5551(
    const PspGfxTextureRequest* request, u32 uploadWidth, u32 uploadHeight, u16* output) {
    u16 lut[256];
    u16 srcXMap[PSP_GFX_GU_TEXTURE_MAX_DIMENSION];
    const u8* pixels = (const u8*) request->pixels;
    u32 reqW = request->width;
    u32 reqH = request->height;
    u32 i, x, y;

    // Preconvert palette once to avoid per pixel lookup and pack work
    for (i = 0; i < 256U; i++) {
        lut[i] = psp_gfx_gu_texture_pack_rgba16_5551(
            psp_gfx_gu_texture_read_u16(request->palette, i), 0);
    }
    for (x = 0; x < uploadWidth; x++) {
        srcXMap[x] = (u16) psp_gfx_gu_texture_mirror_source_coord(x, reqW, request->mirrorS);
    }
    if (uploadWidth <= 8U) {
        for (y = 0; y < uploadHeight; y++) {
            const u8* row = pixels + psp_gfx_gu_texture_mirror_source_coord(y, reqH, request->mirrorT) * reqW;
            u16* dst = output + y * uploadWidth;

            for (x = 0; x < uploadWidth; x++) {
                dst[x] = lut[row[srcXMap[x]]];
            }
        }
        return;
    }
    {
        u32 tilesX = uploadWidth >> 3;
        u32 ty, ry, tx;

        for (ty = 0; ty < (uploadHeight >> 3); ty++) {
            u32 tileRowBase = (ty * tilesX) << 6;

            for (ry = 0; ry < 8U; ry++) {
                u32 sy = psp_gfx_gu_texture_mirror_source_coord((ty << 3) | ry, reqH, request->mirrorT);
                const u8* row = pixels + sy * reqW;
                u32 rowOff = tileRowBase | (ry << 3);

                for (tx = 0; tx < tilesX; tx++) {
                    u16* dst = output + rowOff + (tx << 6);
                    const u16* sx = srcXMap + (tx << 3);

                    dst[0] = lut[row[sx[0]]];
                    dst[1] = lut[row[sx[1]]];
                    dst[2] = lut[row[sx[2]]];
                    dst[3] = lut[row[sx[3]]];
                    dst[4] = lut[row[sx[4]]];
                    dst[5] = lut[row[sx[5]]];
                    dst[6] = lut[row[sx[6]]];
                    dst[7] = lut[row[sx[7]]];
                }
            }
        }
        for (y = uploadHeight & ~7U; y < uploadHeight; y++) {
            u32 sy = psp_gfx_gu_texture_mirror_source_coord(y, reqH, request->mirrorT);
            const u8* row = pixels + sy * reqW;
            u32 rowOff = (((y >> 3) * tilesX) << 6) | ((y & 7U) << 3);

            for (tx = 0; tx < tilesX; tx++) {
                u16* dst = output + rowOff + (tx << 6);
                const u16* sx = srcXMap + (tx << 3);

                dst[0] = lut[row[sx[0]]];
                dst[1] = lut[row[sx[1]]];
                dst[2] = lut[row[sx[2]]];
                dst[3] = lut[row[sx[3]]];
                dst[4] = lut[row[sx[4]]];
                dst[5] = lut[row[sx[5]]];
                dst[6] = lut[row[sx[6]]];
                dst[7] = lut[row[sx[7]]];
            }
        }
    }
}

// four bit palettes and any direct colour that is not a whole power of two
static __attribute__((noinline)) void psp_gfx_gu_texture_decode_5551(
    const PspGfxTextureRequest* request, u32 uploadWidth, u32 uploadHeight, u16* output) {
    const u16* rg = sPspGfxGuTextureRedGreen;
    const u16* ba = sPspGfxGuTextureBlueAlpha;
    u16 palette[16];
    u16 sourceX[PSP_GFX_GU_TEXTURE_MAX_DIMENSION];
    u16 sourceY[PSP_GFX_GU_TEXTURE_MAX_DIMENSION];
    const int indexed = request->format == PSP_GFX_TEXTURE_CI4;
    const int premultiply = !indexed && request->premultiply;
    // small widths are stored in rows and the rest in tiles of eight by eight
    const u32 tileStep = uploadWidth <= 8U ? 8U : 64U;
    u32 i, x, y;

    if (indexed) {
        for (i = 0; i < 16; i++) {
            palette[i] = psp_gfx_gu_texture_pack_rgba16_5551(psp_gfx_gu_texture_read_u16(request->palette, i), 0);
        }
    }
    for (x = 0; x < uploadWidth; x++) {
        sourceX[x] = (u16) psp_gfx_gu_texture_mirror_source_coord(x, request->width, request->mirrorS);
    }
    for (y = 0; y < uploadHeight; y++) {
        sourceY[y] = (u16) psp_gfx_gu_texture_mirror_source_coord(y, request->height, request->mirrorT);
    }
    // write eight by eight swizzle tiles sequentially to avoid cache line thrashing
    if (uploadWidth > 8U && !((uploadWidth | uploadHeight) & 7U)) {
        u32* out32 = (u32*) output;
        u32 row;

        if (indexed) {
            const u8* pixels = (const u8*) request->pixels;

            if (request->width == uploadWidth && !request->mirrorS) {
                for (y = 0; y < uploadHeight; y += 8) {
                    for (x = 0; x < uploadWidth; x += 8) {
                        for (row = 0; row < 8; row++) {
                            const u8* src = pixels + (((u32) sourceY[y + row] * request->width + x) >> 1);
                            u8 b0 = src[0], b1 = src[1], b2 = src[2], b3 = src[3];

                            out32[0] = (u32) palette[b0 >> 4] | ((u32) palette[b0 & 15U] << 16);
                            out32[1] = (u32) palette[b1 >> 4] | ((u32) palette[b1 & 15U] << 16);
                            out32[2] = (u32) palette[b2 >> 4] | ((u32) palette[b2 & 15U] << 16);
                            out32[3] = (u32) palette[b3 >> 4] | ((u32) palette[b3 & 15U] << 16);
                            out32 += 4;
                        }
                    }
                }
            } else {
                for (y = 0; y < uploadHeight; y += 8) {
                    for (x = 0; x < uploadWidth; x += 8) {
                        const u16* sx = &sourceX[x];

                        for (row = 0; row < 8; row++) {
                            u32 first = (u32) sourceY[y + row] * request->width;
                            u16* out = (u16*) out32;

                            for (i = 0; i < 8U; i++) {
                                u32 at = first + sx[i];
                                u8 pair = pixels[at >> 1];

                                out[i] = palette[(at & 1U) ? (pair & 15U) : (pair >> 4)];
                            }
                            out32 += 4;
                        }
                    }
                }
            }
            return;
        }
        if (((uintptr_t) request->pixels & 1U) == 0) {
            const u16* pixels = (const u16*) request->pixels;

            if (!premultiply) {
                for (y = 0; y < uploadHeight; y += 8) {
                    for (x = 0; x < uploadWidth; x += 8) {
                        const u16* sx = &sourceX[x];

                        for (row = 0; row < 8; row++) {
                            const u16* srcRow = pixels + (u32) sourceY[y + row] * request->width;
                            u16 c0 = srcRow[sx[0]], c1 = srcRow[sx[1]];
                            u16 c2 = srcRow[sx[2]], c3 = srcRow[sx[3]];
                            u16 c4 = srcRow[sx[4]], c5 = srcRow[sx[5]];
                            u16 c6 = srcRow[sx[6]], c7 = srcRow[sx[7]];

                            out32[0] = (u32) (rg[c0 >> 6] | ba[c0 & 63U]) |
                                       ((u32) (rg[c1 >> 6] | ba[c1 & 63U]) << 16);
                            out32[1] = (u32) (rg[c2 >> 6] | ba[c2 & 63U]) |
                                       ((u32) (rg[c3 >> 6] | ba[c3 & 63U]) << 16);
                            out32[2] = (u32) (rg[c4 >> 6] | ba[c4 & 63U]) |
                                       ((u32) (rg[c5 >> 6] | ba[c5 & 63U]) << 16);
                            out32[3] = (u32) (rg[c6 >> 6] | ba[c6 & 63U]) |
                                       ((u32) (rg[c7 >> 6] | ba[c7 & 63U]) << 16);
                            out32 += 4;
                        }
                    }
                }
            } else {
                for (y = 0; y < uploadHeight; y += 8) {
                    for (x = 0; x < uploadWidth; x += 8) {
                        const u16* sx = &sourceX[x];

                        for (row = 0; row < 8; row++) {
                            const u16* srcRow = pixels + (u32) sourceY[y + row] * request->width;
                            u16* out = (u16*) out32;

                            for (i = 0; i < 8U; i++) {
                                u16 color = srcRow[sx[i]];

                                out[i] = !(color & 1U) ? 0 : (u16) (rg[color >> 6] | ba[color & 63U]);
                            }
                            out32 += 4;
                        }
                    }
                }
            }
            return;
        }
    }
    for (y = 0; y < uploadHeight; y++) {
        const u32 first = (u32) sourceY[y] * request->width;
        u16* row = uploadWidth <= 8U ? output + y * uploadWidth : output + (y >> 3) * uploadWidth * 8U + (y & 7U) * 8U;

        for (x = 0; x < uploadWidth; x += 8, row += tileStep) {
            for (i = 0; i < 8U && x + i < uploadWidth; i++) {
                const u32 at = first + sourceX[x + i];

                if (indexed) {
                    const u8 pair = ((const u8*) request->pixels)[at >> 1];

                    row[i] = palette[(at & 1U) ? (pair & 15U) : (pair >> 4)];
                } else {
                    const u16 color = psp_gfx_gu_texture_read_u16(request->pixels, at);

                    row[i] = premultiply && !(color & 1U) ? 0 : (u16) (rg[color >> 6] | ba[color & 63U]);
                }
            }
        }
    }
}

// swizzle raw ia8 bytes into sixteen by eight tiles for the shared palette
static void psp_gfx_gu_texture_decode_ia8_t8(const PspGfxTextureRequest* request, u32 uploadWidth,
                                             u32 uploadHeight, u8* output) {
    const u8* pixels = (const u8*) request->pixels;
    u32 x, y;

    if (request->width == uploadWidth && request->height == uploadHeight) {
        const u8* row = pixels;

        for (y = 0; y < uploadHeight; y++, row += uploadWidth) {
            u8* out = output + (y >> 3) * uploadWidth * 8U + (y & 7U) * 16U;

            for (x = 0; x < uploadWidth; x += 16, out += 128) {
                __builtin_memcpy(out, row + x, 16);
            }
        }
        return;
    }
    {
        u16 sourceX[PSP_GFX_GU_TEXTURE_MAX_DIMENSION];

        for (x = 0; x < uploadWidth; x++) {
            sourceX[x] = (u16) psp_gfx_gu_texture_mirror_source_coord(x, request->width, request->mirrorS);
        }
        for (y = 0; y < uploadHeight; y++) {
            const u8* row = pixels + psp_gfx_gu_texture_mirror_source_coord(y, request->height, request->mirrorT) *
                                         request->width;
            u8* out = output + (y >> 3) * uploadWidth * 8U + (y & 7U) * 16U;

            for (x = 0; x < uploadWidth; x += 16, out += 128) {
                const u16* sx = &sourceX[x];
                u32 i;

                for (i = 0; i < 16U; i++) {
                    out[i] = row[sx[i]];
                }
            }
        }
    }
}

static void psp_gfx_gu_texture_decode(const PspGfxTextureRequest* request, u32 uploadWidth, u32 uploadHeight,
                                      int psm,
                                      int softenAlpha, u8* output) {
    u32 x;
    u32 y;
    u32 outputBytesPerPixel = PSP_GFX_GU_TEXTURE_BYTES_PER_PIXEL;

    if (psm == GU_PSM_T8) {
        psp_gfx_gu_texture_decode_ia8_t8(request, uploadWidth, uploadHeight, output);
        return;
    }
    if (request->format == PSP_GFX_TEXTURE_IA8) {
        psp_gfx_gu_texture_decode_ia8(request, uploadWidth, uploadHeight, output);
        return;
    }
    if ((psm == GU_PSM_5551) && (request->format == PSP_GFX_TEXTURE_CI8)) {
        psp_gfx_gu_texture_decode_ci8_5551(request, uploadWidth, uploadHeight, (u16*) output);
        return;
    }
    if (psm == GU_PSM_5551 && request->format == PSP_GFX_TEXTURE_RGBA16 && !request->premultiply &&
        request->width == uploadWidth && request->height == uploadHeight && !((uploadWidth | uploadHeight) & 7U)) {
        psp_gfx_gu_texture_decode_rgba16_tiles(request->pixels, uploadWidth, uploadHeight, (u16*) output);
        return;
    }
    if (psm == GU_PSM_5551) {
        psp_gfx_gu_texture_decode_5551(request, uploadWidth, uploadHeight, (u16*) output);
        return;
    }
    u32 uploadByteWidth = uploadWidth * outputBytesPerPixel;
    u32 log2UploadByteWidth = 0;

    while ((1U << log2UploadByteWidth) < uploadByteWidth) {
        log2UploadByteWidth++;
    }

    for (y = 0; y < uploadHeight; y++) {
        u32 sourceY = psp_gfx_gu_texture_mirror_source_coord(y, request->height, request->mirrorT);

        for (x = 0; x < uploadWidth; x++) {
            u32 sourceX = psp_gfx_gu_texture_mirror_source_coord(x, request->width, request->mirrorS);
            u32 sourceIndex = sourceY * request->width + sourceX;
            u32 outputIndex = y * uploadWidth + x;
            u32 outputOffset = psp_gfx_gu_texture_swizzle_offset(outputIndex * outputBytesPerPixel,
                                                                  log2UploadByteWidth);
            u8* outputPixel = &output[outputOffset];

            if (request->format == PSP_GFX_TEXTURE_CI4) {
                u8 packed = ((const u8*) request->pixels)[sourceIndex >> 1];
                u8 paletteIndex = (sourceIndex & 1U) ? (packed & 0xFU) : (packed >> 4);

                psp_gfx_gu_texture_decode_rgba16(psp_gfx_gu_texture_read_u16(request->palette, paletteIndex),
                                                 outputPixel);
            } else if (request->format == PSP_GFX_TEXTURE_CI8) {
                u8 paletteIndex = ((const u8*) request->pixels)[sourceIndex];

                psp_gfx_gu_texture_decode_rgba16(psp_gfx_gu_texture_read_u16(request->palette, paletteIndex),
                                                 outputPixel);
            } else if (request->format == PSP_GFX_TEXTURE_RGBA16) {
                psp_gfx_gu_texture_decode_rgba16(psp_gfx_gu_texture_read_u16(request->pixels, sourceIndex),
                                                 outputPixel);
                if (softenAlpha) {
                    outputPixel[0] = 0;
                    outputPixel[1] = 0;
                    outputPixel[2] = 0;
                    outputPixel[3] = psp_gfx_gu_texture_filtered_rgba16_alpha(
                        (const u16*) request->pixels, request->width, request->height, sourceX, sourceY);
                }
                if (request->premultiply) {
                    psp_gfx_gu_texture_premultiply(outputPixel);
                }
            } else if (request->format == PSP_GFX_TEXTURE_RGBA32) {
                psp_gfx_gu_texture_decode_rgba32(psp_gfx_gu_texture_read_rgba32(request->pixels, sourceIndex),
                                                 outputPixel);
                if (request->envBlend) {
                    psp_gfx_gu_texture_apply_env_blend(request, outputPixel[0], outputPixel);
                } else if (request->premultiply) {
                    psp_gfx_gu_texture_premultiply(outputPixel);
                }
            } else {
                u16 packed = psp_gfx_gu_texture_read_u16(request->pixels, sourceIndex);
                u8 intensity = psp_gfx_color_transfer_u8((u8) (packed >> 8));

                outputPixel[3] = (u8) packed;
                if (request->softCoverage) {
                    outputPixel[3] = psp_gfx_gu_texture_soft_coverage_alpha(outputPixel[3]);
                }
                outputPixel[0] = intensity;
                outputPixel[1] = intensity;
                outputPixel[2] = intensity;
            }
        }
    }
}

static void psp_gfx_gu_texture_fill_result(const PspGfxGuTextureEntry* entry, PspGfxTextureResult* result,
                                           PspGfxTextureCacheResult cacheResult, u32 index) {
    result->handle.opaque[0] = index + 1;
    result->handle.opaque[1] = entry->generation;
    result->handle.opaque[2] = (u32) entry->format + 1;
    result->handle.opaque[3] = entry->generation;
    result->uploadWidth = entry->uploadWidth;
    result->uploadHeight = entry->uploadHeight;
    result->uploadX = 0;
    result->uploadY = 0;
    result->cacheResult = cacheResult;
}

static u32 psp_gfx_gu_texture_next_generation(void) {
    sPspGfxGuTextureGeneration++;
    if (sPspGfxGuTextureGeneration == 0) {
        sPspGfxGuTextureGeneration = 1;
    }
    return sPspGfxGuTextureGeneration;
}

static void psp_gfx_gu_texture_touch(PspGfxGuTextureEntry* entry) {
    sPspGfxGuTextureAge++;
    if (sPspGfxGuTextureAge == 0) {
        sPspGfxGuTextureAge = 1;
    }
    entry->lastFrame = sPspGfxGuTextureFrame;
    entry->age = sPspGfxGuTextureAge;
}

int PspGfxGuTexture_Init(void) {
    if (sPspGfxGuTextureInitialized) {
        return 1;
    }
    memset(sPspGfxGuTextureEntries, 0, sizeof(sPspGfxGuTextureEntries));
    memset(sPspGfxGuTextureLookup, 0, sizeof(sPspGfxGuTextureLookup));
    memset(sPspGfxGuTextureRgba16Lookup, 0, sizeof(sPspGfxGuTextureRgba16Lookup));
    sPspGfxGuTextureFrame = 1;
    sPspGfxGuTextureAge = 0;
    sPspGfxGuTextureGeneration = 0;
    sPspGfxGuTextureEvictEpoch++;
    sPspGfxGuTextureUsedBytes = 0;
    sPspGfxGuTextureEdramUsedBytes = 0;
    sPspGfxGuTextureRamUsedBytes = 0;
    sPspGfxGuTextureCacheBytes = PSP_GFX_GU_TEXTURE_CACHE_BYTES;
    sPspGfxGuTextureValidEntries = 0;
    {
        void* arenaBase;
        u32 arenaBytes;

        if (!PspGfxGuDevice_GetTextureEdramArena(&arenaBase, &arenaBytes)) {
            return 0;
        }
        if (arenaBytes == 0) {
            return 0;
        }
        if (arenaBytes > PSP_GFX_GU_TEXTURE_CACHE_BYTES) arenaBytes = PSP_GFX_GU_TEXTURE_CACHE_BYTES;
        sPspGfxGuTextureCacheBytes = arenaBytes;
        psp_gfx_gu_texture_arena_init(arenaBase, arenaBytes);
    }
    PspGfxColor_Init();
    psp_gfx_gu_texture_init_transformed5();
    sPspGfxGuTextureInitialized = 1;
    return 1;
}

void PspGfxGuTexture_BeginFrame(void) {
    u32 i;

    if (!sPspGfxGuTextureInitialized) {
        return;
    }
    sPspGfxGuTextureFrame++;
    if (sPspGfxGuTextureFrame == 0) {
        sPspGfxGuTextureFrame = 1;
    }
    for (i = 0; i < PSP_GFX_GU_TEXTURE_CACHE_SLOTS; i++) {
        PspGfxGuTextureEntry* entry = &sPspGfxGuTextureEntries[i];

        if (entry->retired && (entry->lastFrame != sPspGfxGuTextureFrame)) {
            if (entry->mutableRetired) {
                continue;
            }
            psp_gfx_gu_texture_release_entry(entry);
        }
    }
}

void PspGfxGuTexture_Shutdown(void) {
    u32 i;

    if (!sPspGfxGuTextureInitialized) {
        return;
    }
    for (i = 0; i < PSP_GFX_GU_TEXTURE_CACHE_SLOTS; i++) {
        psp_gfx_gu_texture_release_entry(&sPspGfxGuTextureEntries[i]);
    }
    sPspGfxGuTextureFrame = 0;
    sPspGfxGuTextureAge = 0;
    sPspGfxGuTextureGeneration = 0;
    sPspGfxGuTextureEvictEpoch++;
    sPspGfxGuTextureUsedBytes = 0;
    sPspGfxGuTextureEdramUsedBytes = 0;
    sPspGfxGuTextureRamUsedBytes = 0;
    sPspGfxGuTextureCacheBytes = PSP_GFX_GU_TEXTURE_CACHE_BYTES;
    sPspGfxGuTextureValidEntries = 0;
    sPspGfxGuTextureArenaBase = NULL;
    sPspGfxGuTextureArenaBytes = 0;
    memset(sPspGfxGuTextureArenaBlocks, 0, sizeof(sPspGfxGuTextureArenaBlocks));
    memset(sPspGfxGuTextureLookup, 0, sizeof(sPspGfxGuTextureLookup));
    memset(sPspGfxGuTextureRgba16Lookup, 0, sizeof(sPspGfxGuTextureRgba16Lookup));
    sPspGfxGuTextureInitialized = 0;
}

int PspGfxGuTexture_Supported(const PspGfxTextureRequest* request) {
    return psp_gfx_gu_texture_request_supported(request);
}

int PspGfxGuTexture_Find(const PspGfxTextureRequest* request, PspGfxTextureResult* result) {
#if PROFILE_PHASES
    u64 keyHash;
    u64 baseHash;
    PspProfileTextureCacheClass cacheClass;
#endif
    u32 lookupSet;
    u32 encodedIndex;
    u32 i;
    u8 (*lookup)[PSP_GFX_GU_TEXTURE_LOOKUP_CANDIDATES];
    PspGfxGuTextureEntry* entry;

    if ((request == NULL) || (result == NULL)) {
        return 0;
    }
    *result = (PspGfxTextureResult) { 0 };
    result->cacheResult = PSP_GFX_TEXTURE_CACHE_MISS;
#if PROFILE_PHASES
    keyHash = psp_gfx_gu_texture_key_hash(request);
    baseHash = psp_gfx_gu_texture_base_hash(request);
    cacheClass = psp_gfx_gu_texture_profile_class(request->format);
#endif
    if (request->format == PSP_GFX_TEXTURE_RGBA16) {
        lookup = sPspGfxGuTextureRgba16Lookup;
        lookupSet = psp_gfx_gu_texture_rgba16_lookup_set(request);
    } else {
        lookup = sPspGfxGuTextureLookup;
        lookupSet = psp_gfx_gu_texture_lookup_set(request);
    }
    for (i = 0; i < PSP_GFX_GU_TEXTURE_LOOKUP_CANDIDATES; i++) {
        encodedIndex = lookup[lookupSet][i];
        if (encodedIndex == 0) {
            continue;
        }
        entry = &sPspGfxGuTextureEntries[encodedIndex - 1];
        if (psp_gfx_gu_texture_entry_matches(entry, request)) {
            goto hit;
        }
    }
    if (!psp_gfx_gu_texture_request_supported(request)) {
        return 0;
    }
    for (i = 0; i < PSP_GFX_GU_TEXTURE_CACHE_SLOTS; i++) {
        entry = &sPspGfxGuTextureEntries[i];

        if (psp_gfx_gu_texture_entry_matches(entry, request)) {
            goto hit;
        }
    }
#if PROFILE_PHASES
    PspProfiler_RecordTextureCacheLookup(cacheClass, PSP_GFX_GU_TEXTURE_CACHE_SLOTS,
                                         sPspGfxGuTextureValidEntries, keyHash, baseHash, 0);
#endif
    return 0;

hit:
    i = (u32) (entry - sPspGfxGuTextureEntries);
    psp_gfx_gu_texture_remember_lookup(lookup, lookupSet, i);
    psp_gfx_gu_texture_touch(entry);
    psp_gfx_gu_texture_fill_result(entry, result, PSP_GFX_TEXTURE_CACHE_HIT, i);
#if PROFILE_PHASES
    PspProfiler_RecordTextureCacheLookup(cacheClass, PSP_GFX_GU_TEXTURE_CACHE_SLOTS,
                                         sPspGfxGuTextureValidEntries, keyHash, baseHash, 1);
#endif
    PspProfiler_CountTextureEvent(1, 0, 0, 0, 0);
    return 1;
}

int PspGfxGuTexture_Create(const PspGfxTextureRequest* request, PspGfxTextureResult* result) {
    PspGfxGuTextureEntry* entry;
#if PROFILE_PHASES
    PspProfileTextureCacheClass cacheClass;
#endif
    u32 uploadWidth;
    u32 uploadHeight;
    u32 dataBytes;
    u32 lookupSet;
    int psm;
    int softenAlpha;
    void* data;
    u32 arenaOffset;
#if PROFILE_PHASES
    u64 keyHash;
    u64 baseHash;
#endif
    int index;
    u8 (*lookup)[PSP_GFX_GU_TEXTURE_LOOKUP_CANDIDATES];
    PspGfxGuTextureStorage storage;
    int arenaAllocated;
    void* decodeData;
    int mutableRefresh;
#if PROFILE_HW_COUNTERS
    PspHwTextureCreateSample attribution;
#endif

    if (result == NULL) {
        return 0;
    }
    *result = (PspGfxTextureResult) { 0 };
    result->cacheResult = PSP_GFX_TEXTURE_CACHE_FAILED;
    if (!psp_gfx_gu_texture_request_supported(request) ||
        !psp_gfx_gu_texture_dimensions(request, &uploadWidth, &uploadHeight, &dataBytes)) {
        return 0;
    }

#if PROFILE_HW_COUNTERS
    PspHwCounterProfile_TextureCreateBegin(request, &attribution);
#endif
    softenAlpha = psp_gfx_gu_texture_should_soften_alpha(request);
    psm = psp_gfx_gu_texture_candidate_psm(request, softenAlpha, uploadWidth, uploadHeight);
    if (psm == GU_PSM_5551) {
        dataBytes = uploadWidth * uploadHeight * 2U;
    } else if (psm == GU_PSM_T8) {
        dataBytes = uploadWidth * uploadHeight;
    }

#if PROFILE_PHASES
    cacheClass = psp_gfx_gu_texture_profile_class(request->format);
    keyHash = psp_gfx_gu_texture_key_hash(request);
    baseHash = psp_gfx_gu_texture_base_hash(request);
#endif
    PspProfiler_CountTextureEvent(0, 1, 0, 0, 0);
#if PROFILE_HW_COUNTERS
    PspHwCounterProfile_TextureCreateStage(&attribution, PSP_HW_TEXTURE_PREPARE);
#endif
    mutableRefresh = 0;
    index = psp_gfx_gu_texture_find_mutable_refresh_entry(
        request, dataBytes, uploadWidth, uploadHeight, psm);
    if (index >= 0) {
        entry = &sPspGfxGuTextureEntries[index];
        data = entry->data;
        arenaOffset = entry->arenaOffset;
        storage = (PspGfxGuTextureStorage) entry->storage;
        arenaAllocated = entry->arenaAllocated;
        mutableRefresh = 1;
    } else {
        index = psp_gfx_gu_texture_reserve_entry(dataBytes, &data, &arenaOffset, &storage,
                                                 &arenaAllocated);
        if (index < 0) {
#if PROFILE_HW_COUNTERS
            PspHwCounterProfile_TextureCreateStage(&attribution, PSP_HW_TEXTURE_RESERVE);
            PspHwCounterProfile_TextureCreateEnd(request, &attribution, 0, 0, 0, 0);
#endif
            return 0;
        }
    }
    entry = &sPspGfxGuTextureEntries[index];
    entry->data = data;
    entry->storage = (u8) storage;
    entry->arenaAllocated = (u8) arenaAllocated;
    entry->arenaOffset = arenaOffset;
    if (mutableRefresh) {
        entry->mutableRetired = 0;
    }
#if PROFILE_HW_COUNTERS
    PspHwCounterProfile_TextureCreateStage(&attribution, PSP_HW_TEXTURE_RESERVE);
#endif
    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_TEXTURE_DECODE);
    decodeData = entry->data;
    if (entry->storage == PSP_GFX_GU_TEXTURE_STORAGE_EDRAM) {
        decodeData = psp_gfx_gu_texture_edram_cached_alias(entry->data);
    }
    psp_gfx_gu_texture_decode(request, uploadWidth, uploadHeight, psm, softenAlpha, (u8*) decodeData);
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_TEXTURE_DECODE);
#if PROFILE_HW_COUNTERS
    PspHwCounterProfile_TextureCreateStage(&attribution, PSP_HW_TEXTURE_DECODE);
#endif
    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_TEXTURE_UPLOAD);
    if (entry->storage == PSP_GFX_GU_TEXTURE_STORAGE_RAM) {
        sceKernelDcacheWritebackRange(entry->data, dataBytes);
    }
    if (entry->storage == PSP_GFX_GU_TEXTURE_STORAGE_EDRAM) {
        sceKernelDcacheWritebackRange(decodeData, dataBytes);
    }
    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_TEXTURE_UPLOAD);
#if PROFILE_HW_COUNTERS
    PspHwCounterProfile_TextureCreateStage(&attribution, PSP_HW_TEXTURE_WRITEBACK);
#endif

    entry->pixels = request->pixels;
    entry->palette = request->palette;
    entry->format = request->format;
    entry->width = request->width;
    entry->height = request->height;
    entry->uploadWidth = uploadWidth;
    entry->uploadHeight = uploadHeight;
    entry->premultiply = request->premultiply;
    entry->softCoverage = request->softCoverage;
    entry->envBlend = request->envBlend;
    entry->mirrorS = request->mirrorS;
    entry->mirrorT = request->mirrorT;
    entry->primitiveColor = request->primitiveColor;
    entry->environmentColor = request->environmentColor;
    entry->dataBytes = dataBytes;
    entry->psm = (u8) psm;
    if (!mutableRefresh) {
        entry->generation = psp_gfx_gu_texture_next_generation();
    }
    entry->valid = 1;
    entry->retired = 0;
    if (!mutableRefresh) {
        sPspGfxGuTextureUsedBytes += dataBytes;
        if (entry->storage == PSP_GFX_GU_TEXTURE_STORAGE_EDRAM) {
            sPspGfxGuTextureEdramUsedBytes += dataBytes;
        } else {
            sPspGfxGuTextureRamUsedBytes += dataBytes;
        }
    }
    sPspGfxGuTextureValidEntries++;
    psp_gfx_gu_texture_touch(entry);
    if (request->format == PSP_GFX_TEXTURE_RGBA16) {
        lookup = sPspGfxGuTextureRgba16Lookup;
        lookupSet = psp_gfx_gu_texture_rgba16_lookup_set(request);
    } else {
        lookup = sPspGfxGuTextureLookup;
        lookupSet = psp_gfx_gu_texture_lookup_set(request);
    }
    psp_gfx_gu_texture_remember_lookup(lookup, lookupSet, (u32) (entry - sPspGfxGuTextureEntries));
    psp_gfx_gu_texture_fill_result(entry, result, PSP_GFX_TEXTURE_CACHE_CREATED, (u32) index);
#if PROFILE_PHASES
    PspProfiler_RecordTextureCacheInsertion(cacheClass, PSP_GFX_GU_TEXTURE_CACHE_SLOTS,
                                            sPspGfxGuTextureValidEntries, keyHash, baseHash);
#endif
    PspProfiler_CountTextureEvent(0, 0, 1, 1, dataBytes);
#if PROFILE_PHASES
    if (request->mirrorS || request->mirrorT) {
        u32 sourceWidth = psp_gfx_gu_texture_next_power_of_two(request->width);
        u32 sourceHeight = psp_gfx_gu_texture_next_power_of_two(request->height);

        PspProfiler_CountMirrorEncodedTexture(request->mirrorS, request->mirrorT,
                                              sourceWidth * sourceHeight * PSP_GFX_GU_TEXTURE_BYTES_PER_PIXEL,
                                              dataBytes, 1, 1, 0, 0, uploadWidth, uploadHeight);
    }
#endif
#if PROFILE_HW_COUNTERS
    PspHwCounterProfile_TextureCreateEnd(request, &attribution, dataBytes, uploadWidth * uploadHeight,
                                        storage == PSP_GFX_GU_TEXTURE_STORAGE_EDRAM, mutableRefresh);
#endif
    return 1;
}

PspGfxTextureHandle PspGfxGuTexture_PlacePsm(PspGfxTextureHandle current, const void* pixels, u32 width, u32 height,
                                             int psm) {
    u32 bpp = (psm == GU_PSM_8888) ? 4U : (psm == GU_PSM_T8 ? 1U : 2U);
    u32 dataBytes = width * height * bpp;
    PspGfxGuTextureEntry* entry;
    PspGfxTextureHandle handle;
    void* data;
    void* cached;
    u32 arenaOffset;
    int index;

    // the pixels are checked because generations restart with the device
    if (PspGfxGuTexture_IsHandleValid(current) &&
        (current.opaque[0] == ~0U || sPspGfxGuTextureEntries[current.opaque[0] - 1].pixels == pixels)) {
        return current;
    }
    index = psp_gfx_gu_texture_reserve_arena_entry(dataBytes, PSP_GFX_GU_TEXTURE_STORAGE_EDRAM, &data, &arenaOffset);
    if (index < 0) return PspGfxGuTexture_Resident(pixels, width, height, (u32) psm);
    cached = psp_gfx_gu_texture_edram_cached_alias(data);
    memcpy(cached, pixels, dataBytes);
    sceKernelDcacheWritebackRange(cached, dataBytes);

    entry = &sPspGfxGuTextureEntries[index];
    entry->pixels = pixels;
    entry->format = PSP_GFX_TEXTURE_RGBA16;
    entry->width = entry->uploadWidth = width;
    entry->height = entry->uploadHeight = height;
    entry->data = data;
    entry->dataBytes = dataBytes;
    entry->psm = (u8) psm;
    entry->storage = PSP_GFX_GU_TEXTURE_STORAGE_EDRAM;
    entry->arenaAllocated = 1;
    entry->arenaOffset = arenaOffset;
    entry->generation = psp_gfx_gu_texture_next_generation();
    entry->valid = 1;
    sPspGfxGuTextureUsedBytes += dataBytes;
    sPspGfxGuTextureEdramUsedBytes += dataBytes;
    sPspGfxGuTextureValidEntries++;
    psp_gfx_gu_texture_touch(entry);
    handle.opaque[0] = (u32) index + 1;
    handle.opaque[1] = entry->generation;
    handle.opaque[2] = (u32) entry->format + 1;
    handle.opaque[3] = entry->generation;
    return handle;
}

PspGfxTextureHandle PspGfxGuTexture_Place(PspGfxTextureHandle current, const void* pixels, u32 width, u32 height) {
    return PspGfxGuTexture_PlacePsm(current, pixels, width, height, GU_PSM_5551);
}

void PspGfxGuTexture_InvalidateRgba16(const u16* pixels) {
    u32 i;

    if (pixels == NULL) {
        return;
    }
    for (i = 0; i < PSP_GFX_GU_TEXTURE_CACHE_SLOTS; i++) {
        PspGfxGuTextureEntry* entry = &sPspGfxGuTextureEntries[i];

        if (entry->valid && (entry->pixels == (const void*) pixels)) {
            psp_gfx_gu_texture_note_retirement(entry, PSP_HW_TEXTURE_INVALIDATE);
            entry->mutableRetired = ((entry->format == PSP_GFX_TEXTURE_RGBA16) ||
                                     (entry->format == PSP_GFX_TEXTURE_CI8)) &&
                                    (entry->uploadWidth == 32U) &&
                                    (entry->uploadHeight == 32U) && (entry->dataBytes == 2048U);
            entry->valid = 0;
            entry->retired = 1;
            sPspGfxGuTextureValidEntries--;
        }
    }
}

int PspGfxGuTexture_Resolve(PspGfxTextureHandle handle, const void** pixels, u32* width, u32* height,
                            int* psm, const void** clut) {
    u32 index;
    PspGfxGuTextureEntry* entry;

    if (!PspGfxTextureHandle_IsValid(handle) || (pixels == NULL) || (width == NULL) || (height == NULL) ||
        (psm == NULL)) {
        return 0;
    }
    if (handle.opaque[0] == ~0U) {
        *pixels = (const void*)(uintptr_t)handle.opaque[1];
        *width = handle.opaque[2] >> 16;
        *height = handle.opaque[2] & 0xffffU;
        *psm = handle.opaque[3];
        if (clut != NULL) *clut = NULL;
        return *pixels != NULL;
    }
    index = handle.opaque[0] - 1;
    if (index >= PSP_GFX_GU_TEXTURE_CACHE_SLOTS) {
        return 0;
    }
    entry = &sPspGfxGuTextureEntries[index];
    if (!entry->valid || (entry->generation == 0) || (handle.opaque[1] != entry->generation) ||
        (handle.opaque[2] != ((u32) entry->format + 1)) || (handle.opaque[3] != entry->generation)) {
        return 0;
    }
    psp_gfx_gu_texture_touch(entry);
    *pixels = entry->data;
    *width = entry->uploadWidth;
    *height = entry->uploadHeight;
    *psm = entry->psm;
    if (clut != NULL) {
        *clut = entry->psm == GU_PSM_T8 ? (entry->softCoverage ? sPspGfxGuIa8SoftClut : sPspGfxGuIa8Clut) : NULL;
    }
    return 1;
}

int PspGfxGuTexture_IsHandleValid(PspGfxTextureHandle handle) {
    u32 index;
    const PspGfxGuTextureEntry* entry;

    if (!PspGfxTextureHandle_IsValid(handle)) {
        return 0;
    }
    if (handle.opaque[0] == ~0U) {
        return handle.opaque[1] != 0;
    }
    index = handle.opaque[0] - 1;
    if (index >= PSP_GFX_GU_TEXTURE_CACHE_SLOTS) {
        return 0;
    }
    entry = &sPspGfxGuTextureEntries[index];
    return entry->valid && (entry->generation != 0) && (handle.opaque[1] == entry->generation) &&
           (handle.opaque[2] == ((u32) entry->format + 1)) && (handle.opaque[3] == entry->generation);
}

u32 PspGfxGuTexture_GetEvictEpoch(void) {
    return sPspGfxGuTextureEvictEpoch;
}
