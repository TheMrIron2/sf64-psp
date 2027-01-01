#ifndef PSP_BUTTON_PROMPTS_H
#define PSP_BUTTON_PROMPTS_H

#include "PR/ultratypes.h"
#include "PR/gbi.h"

#define PSP_BUTTON_PROMPT_SIZE 16
#define PSP_BUTTON_PROMPT_MSG_BASE 0x100

typedef enum {
    PSP_BUTTON_PROMPT_CROSS,
    PSP_BUTTON_PROMPT_CIRCLE,
    PSP_BUTTON_PROMPT_R,
    PSP_BUTTON_PROMPT_DPAD_RIGHT,
    PSP_BUTTON_PROMPT_SQUARE,
    PSP_BUTTON_PROMPT_TRIANGLE,
    PSP_BUTTON_PROMPT_L,
    PSP_BUTTON_PROMPT_DPAD_UP,
    PSP_BUTTON_PROMPT_DPAD_LEFT,
    PSP_BUTTON_PROMPT_COUNT,
} PspButtonPrompt;

void PspButtonPrompt_Draw(Gfx** gfx, PspButtonPrompt button, f32 x, f32 y);
void PspButtonPrompt_DrawSized(Gfx** gfx, PspButtonPrompt button, f32 x, f32 y, f32 size);

#endif
