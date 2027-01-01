#ifndef NATIVE_HUD_CONTACTS_H
#define NATIVE_HUD_CONTACTS_H

#define HUD_CONTACT_TAG 0x004a0000u
#define HUD_CONTACT_MATCH(word) ((u32)((word) - HUD_CONTACT_TAG) < 10u)

enum { HUD_CONTACT_TRIAL = 1u << 18, HUD_CONTACT_WORD_PAIRS = 3, HUD_CONTACT_LIMIT = 64 };

typedef union {
    f32 value;
    u32 bits;
} HudContactFloat;

#endif
