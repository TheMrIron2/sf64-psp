#include "experiments/ge-optimisation/trial.h"

_Static_assert(sizeof(GeTerrainVertex) == sizeof(PspGfxGuLitVertex), "Terrain vertex stride");

void GeTerrain_Draw(const GeTerrainVertex* vertices, const u16* indices, unsigned count,
                    const PspGfxDrawState* state, const float* modelview,
                    const PspGfxGuMeshLighting* lighting, const PspGfxGuMeshUv* uv, int guard) {
    int flags = GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_NORMAL_8BIT | GU_VERTEX_32BITF | GU_TRANSFORM_3D;
    int savedScissor = 0;
    const n64psp_display_config* display = NULL;

    if (sPspGfxGuReplayCapturing) psp_gfx_gu_replay_capture_failed();
    sPspGfxGuState.viewModelIdentity = -1;
    if (!psp_gfx_gu_prepare_colored_draw_with_model(state, modelview, 1)) return;
    psp_gfx_gu_set_mesh_lighting(lighting);
    psp_gfx_gu_set_capability(GU_CULL_FACE, 1, &sPspGfxGuState.cullEnabled);
    sceGuFrontFace(indices ? GU_CCW : GU_CW);
    sceGuTexScale(uv->scaleS, uv->scaleT);
    sceGuTexOffset(uv->offsetS, uv->offsetT);
    if (guard && !sPspGfxGuScissorEnabled) {
        display = PspDisplay_GetConfig();
        savedScissor = sceGuGetStatus(GU_SCISSOR_TEST);
        sceGuScissor(display->viewport_x, display->viewport_y, display->viewport_width, display->viewport_height);
        if (!savedScissor) sceGuEnable(GU_SCISSOR_TEST);
    }
    sceGuDrawArray(indices ? GU_TRIANGLES : GU_TRIANGLE_STRIP,
                   flags | (indices ? GU_INDEX_16BIT : 0), count, indices, vertices);
    if (display) {
        sceGuScissor(0, 0, display->framebuffer_width, display->framebuffer_height);
        if (!savedScissor) sceGuDisable(GU_SCISSOR_TEST);
    }
    sceGuTexScale(1.0f, 1.0f);
    sceGuTexOffset(0.0f, 0.0f);
    PspProfiler_CountDrawCall(count);
    psp_gfx_gu_count_reserved_vertex_draw(count);
}
