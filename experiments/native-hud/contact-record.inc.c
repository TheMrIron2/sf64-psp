#include "experiments/native-hud/contacts.h"

static bool HudContact_Record(const RadarMark* mark, f32 scale) {
    u32 type;
    if (mark->type <= RADARMARK_PEPPY && mark->type >= RADARMARK_FOX) {
        type = 2 + 2 * mark->type + ((mark->type == gPlayerNum) && (gGameFrameCount & 2));
    } else {
        switch (mark->type) {
            case RADARMARK_WOLF:
            case RADARMARK_LEON:
            case RADARMARK_PIGMA:
            case RADARMARK_ANDREW:
            case RADARMARK_KATT:
            case RADARMARK_MISSILE:
            case RADARMARK_KA_SAUCERER:
            case RADARMARK_BOSS:
            case RADARMARK_SUPPIES:
            case RADARMARK_NOTHING:
                return false;
            case RADARMARK_ITEM_1:
            case RADARMARK_ITEM_2:
                type = 1;
                break;
            default:
                type = 0;
                break;
        }
    }

    Gfx* record = gMasterDisp;
    record[0].words.w0 = HUD_CONTACT_TAG + type;
    record[0].words.w1 = ((HudContactFloat){ .value = gGfxMatrix->m[3][0] + mark->pos.x * 0.008f }).bits;
    record[1].words.w0 = ((HudContactFloat){ .value = gGfxMatrix->m[3][1] - mark->pos.z * 0.008f }).bits;
    record[1].words.w1 = ((HudContactFloat){ .value = gGfxMatrix->m[3][2] }).bits;
    record[2].words.w0 = ((HudContactFloat){ .value = M_DTOR * mark->yRot }).bits;
    record[2].words.w1 = ((HudContactFloat){ .value = scale }).bits;
    gMasterDisp += HUD_CONTACT_WORD_PAIRS;
    return true;
}
