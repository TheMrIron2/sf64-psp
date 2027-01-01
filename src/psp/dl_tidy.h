#ifndef PSP_DL_TIDY_H
#define PSP_DL_TIDY_H

#include "gfx.h"

// removes state commands that nothing draws with or that repeat the current state and returns the new end
Gfx* PspDisplayList_Tidy(Gfx* first, Gfx* end);

#endif
