#include "experiments/native-hud/contacts.h"
#include <n64psp/trig.h>

extern Vtx ast_common_seg1_vtx_24B18[];
extern Vtx ast_common_seg1_vtx_15568[];
extern u8 aRadarMarkArwingTex[];
extern u8 aOrbTex[];

typedef struct {
    float x, y, z;
    float xx, xy, yx, yy;
} HudContactTransform;

static HudContactTransform HudContact_Decode(const Gfx* record) {
    HudContactTransform transform;
    unsigned type = record[0].words.w0 - HUD_CONTACT_TAG;
    float scale = ((HudContactFloat){ .bits = record[2].words.w1 }).value;
    float sinHeading, cosHeading;
    float xScale = type == 0 ? 11.0f : type == 1 ? 18.64f : 54.0f;
    float yScale = type == 1 ? 21.04f : xScale;

    n64psp_sincosf(((HudContactFloat){ .bits = record[2].words.w0 }).value, &sinHeading, &cosHeading);
    transform.x = ((HudContactFloat){ .bits = record[0].words.w1 }).value;
    transform.y = ((HudContactFloat){ .bits = record[1].words.w0 }).value;
    transform.z = ((HudContactFloat){ .bits = record[1].words.w1 }).value;
    transform.xx = (cosHeading * scale) * xScale;
    transform.xy = (sinHeading * scale) * xScale;
    transform.yx = (-sinHeading * scale) * yScale;
    transform.yy = (cosHeading * scale) * yScale;
    return transform;
}

static void HudContact_LoadLast(PspGfxDlContext* ctx, const HudContactTransform* transform,
                                const Vtx* vertices, unsigned count) {
    psp_gfx_dl_identity(ctx->modelview);
    ctx->modelview[0][0] = transform->xx;
    ctx->modelview[0][1] = transform->xy;
    ctx->modelview[1][0] = transform->yx;
    ctx->modelview[1][1] = transform->yy;
    ctx->modelview[3][0] = transform->x;
    ctx->modelview[3][1] = transform->y;
    ctx->modelview[3][2] = transform->z;
    ctx->hasModelview = 1;
    psp_gfx_dl_note_matrix_changed(ctx, 0);
    psp_gfx_dl_load_vertices(ctx, vertices, count, 0);
}

static int HudContact_Inside(const PspGfxDlContext* ctx, const PspGfxVertex* vertex) {
    const float (*p)[4] = ctx->projection;
    float x = vertex->x, y = vertex->y, z = vertex->z;
    float w = x * p[0][3] + y * p[1][3] + z * p[2][3] + p[3][3];
    return ctx->hasProjection && w > 0.01f &&
           !psp_gfx_dl_clip_code(x * p[0][0] + y * p[1][0] + z * p[2][0] + p[3][0],
                                 x * p[0][1] + y * p[1][1] + z * p[2][1] + p[3][1],
                                 x * p[0][2] + y * p[1][2] + z * p[2][2] + p[3][2], w);
}

static unsigned HudContact_Group(u32 tag) {
    return tag < HUD_CONTACT_TAG + 2 ? 0 : tag - HUD_CONTACT_TAG - 1;
}

static __attribute__((noinline)) const Gfx* HudContact_Submit(PspGfxDlContext* ctx, const Gfx* first) {
    static const u32 color[] = {0xffffffff, 0xb1f20cff, 0x59790680, 0x5a5affff, 0x2d2d8080,
                                0x00b343ff, 0x005a2280, 0xff1e00ff, 0x800f0080};
    static const u8 orbOrder[] = {1, 2, 3, 1, 3, 0};
    static const u8 playerOrder[] = {0, 1, 2};
    const Gfx* record = first;
    unsigned group = HudContact_Group(first->words.w0);
    const Vtx* vertices = group ? ast_common_seg1_vtx_15568 : ast_common_seg1_vtx_24B18;
    const u8* order = group ? playerOrder : orbOrder;
    unsigned vertexCount = group ? 3 : 4;
    unsigned indexCount = group ? 3 : 6;
    unsigned size = group ? 16 : 32;
    unsigned mask = group ? 4 : 5;
    Gfx primitive = {{ G_SETPRIMCOLOR << 24, 0 }};
    PspGfxDlVertex projection = {0};
    HudContactTransform last;
    unsigned count = 0;
    unsigned limit = (PSP_GFX_DL_MAX_COMMANDS - ctx->stats.commandCount + 1) / HUD_CONTACT_WORD_PAIRS;
    if (limit == 0) return first + HUD_CONTACT_WORD_PAIRS;
    if (limit > HUD_CONTACT_LIMIT) limit = HUD_CONTACT_LIMIT;

    psp_gfx_dl_run_internal(ctx, gRcpSetupDLs[SETUPDL_62], 1);
    primitive.words.w1 = color[group];
    psp_gfx_dl_handle_set_primitive_color(ctx, &primitive);
    psp_gfx_dl_set_texture_image(ctx, group ? aRadarMarkArwingTex : aOrbTex, G_IM_FMT_IA, G_IM_SIZ_8b);
    psp_gfx_dl_set_render_tile(ctx, G_IM_FMT_IA, G_IM_SIZ_8b, 0, G_TX_CLAMP, mask, G_TX_CLAMP, mask, 0, 0);
    psp_gfx_dl_set_render_tile_size(ctx, 0, 0, (size - 1) << 2, (size - 1) << 2);
    psp_gfx_dl_set_batch_sprites(ctx, 0);
    projection.projection = ctx->projection;
    projection.projectionSerial = ctx->projectionSerial;

    do {
        PspGfxVertex corners[4];
        int inside = 1;

        last = HudContact_Decode(record);
        for (unsigned i = 0; i < vertexCount; i++) {
            float x = vertices[i].v.ob[0], y = vertices[i].v.ob[1];
            corners[i].x = (x * last.xx + y * last.yx) + last.x;
            corners[i].y = (x * last.xy + y * last.yy) + last.y;
            corners[i].z = last.z;
            inside &= HudContact_Inside(ctx, &corners[i]);
        }

        if (inside) {
            psp_gfx_dl_apply_effective_batch_state(ctx, &projection, 0, NULL, 0);
            psp_gfx_dl_update_texture_uv_coefficients(ctx);
            u32 tint = psp_gfx_dl_pack_rgba_u8(ctx->primitiveR, ctx->primitiveG, ctx->primitiveB,
                                               ctx->primitiveA, ctx->batchPremultiplied);
            if (ctx->batchCount + indexCount > PSP_GFX_DL_BATCH_CAP) {
                psp_gfx_dl_flush_reason(ctx, PSP_PROFILE_FLUSH_BUFFER_FULL);
            }
            for (unsigned i = 0; i < vertexCount; i++) {
                corners[i].u = vertices[i].v.tc[0] * ctx->textureUvMulS + ctx->textureUvAddS;
                corners[i].v = vertices[i].v.tc[1] * ctx->textureUvMulT + ctx->textureUvAddT;
                corners[i].color = tint;
            }
            for (unsigned i = 0; i < indexCount; i++) {
                PSP_GFX_DL_BATCH[ctx->batchCount++] = corners[order[i]];
            }
            psp_gfx_dl_mark_batch_component(ctx);
        } else {
            HudContact_LoadLast(ctx, &last, vertices, vertexCount);
            for (unsigned i = 0; i < indexCount; i += 3) {
                psp_gfx_dl_emit_tri(ctx, order[i], order[i + 1], order[i + 2]);
            }
        }
        count++;
        record += HUD_CONTACT_WORD_PAIRS;
    } while (count < limit && HUD_CONTACT_MATCH(record->words.w0) && HudContact_Group(record->words.w0) == group);

    HudContact_LoadLast(ctx, &last, vertices, vertexCount);
    ctx->stats.commandCount += count * HUD_CONTACT_WORD_PAIRS - 1;
    return record;
}
