#ifndef PSP_GFX_SKINNED_H
#define PSP_GFX_SKINNED_H

// one record draws a small rigid skeleton with ge bone matrices
#define PSP_SKINNED_TAG 0x004E0000u
#define PSP_SKINNED_MATCH(w0) (((w0) & 0xFFFF0000u) == PSP_SKINNED_TAG)

typedef enum {
    PSP_SKINNED_SCULPIN,
    PSP_SKINNED_TRAIN,
    PSP_SKINNED_BOULDER_CAR_FULL,
    PSP_SKINNED_BOULDER_CAR_EMPTY,
    PSP_SKINNED_CANNON_CAR,
    PSP_SKINNED_FISH,
    PSP_SKINNED_FISH_ALT,
    PSP_SKINNED_MODELS
} PspSkinnedModelId;

enum {
    PSP_SKINNED_BONES = 8,
    // train wheels repeat after 18 ticks and their treads after 8
    PSP_SKINNED_PHASES = 72,
};

// the record follows the lit setup and lights and points at consecutive bone matrices
#define PSP_SKINNED_DRAW(pkt, model, phase, matrices)                               \
    do {                                                                            \
        Gfx* skinnedGfx = (pkt);                                                    \
        skinnedGfx->words.w0 = PSP_SKINNED_TAG | ((u32) (phase) << 8) | (u32) (model); \
        skinnedGfx->words.w1 = (uintptr_t) (matrices);                              \
    } while (0)

#if PSP_GFX_BACKEND_GU
int PspSkinned_Available(PspSkinnedModelId model);
#else
#define PspSkinned_Available(model) 0
#endif

#endif
