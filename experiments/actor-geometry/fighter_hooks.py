"""Exercise the shared retained path with one high-frequency immutable actor leaf."""

HOOKS = {
    "src/psp/gfx/gfx_psp_dl.c": [
        ('#include "experiments/actor-geometry/audit.inc.c"', '''#include "experiments/actor-geometry/audit.inc.c"
extern Gfx aGrangaFighter2DL[];
static struct { unsigned calls, native, restored, bounds, us; } sActorFighter;'''),
        ("            if (actorAudit) ActorAudit_Open(&actorCall, ctx, child, cmd->words.w1);",
         """            unsigned fighterStart = gPaceActive && child == aGrangaFighter2DL ? sceKernelGetSystemTimeLow() : 0;

            if (actorAudit) ActorAudit_Open(&actorCall, ctx, child, cmd->words.w1);"""),
        ("            if (actorAudit) ActorAudit_Close(&actorCall, ctx);",
         """            if (actorAudit) ActorAudit_Close(&actorCall, ctx);
            if (fighterStart) {
                sActorFighter.calls++;
                sActorFighter.us += sceKernelGetSystemTimeLow() - fighterStart;
            }"""),
        ("    ActorAudit_Frame();", "    __builtin_memset(&sActorFighter, 0, sizeof(sActorFighter));\n    ActorAudit_Frame();"),
        ("    if (gPaceActive) Pace_TitaniaSourcesEnd();",
         """    if (gPaceActive) {
        Pace_TitaniaSourcesEnd();
        PACE_EVENT(PACE_TITANIA_FIGHTER, sActorFighter.calls, sActorFighter.native, sActorFighter.restored,
                   sActorFighter.bounds, sActorFighter.us);
    }"""),
    ],
    "src/psp/gfx/gfx_psp_retained_mesh.inc.c": [
        ("    slot = PspGfxRetainedSource_Find(child, &commandsCount);", '''    int fighter = child == aGrangaFighter2DL;

    if (fighter && !Pace_TitaniaFighterEnabled()) {
        ActorAudit_Outcome("fighter-control");
        return 0;
    }
    slot = PspGfxRetainedSource_Find(child, &commandsCount);'''),
        ("    sRetainedStats.fallbacks++;", '''    sRetainedStats.fallbacks++;
    if (fighter && (!PspSettings_UseFastGraphics() ||
                    (ctx->geometryMode & (G_SHADE | G_LIGHTING)) != (G_SHADE | G_LIGHTING) ||
                    ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA)) {
        return RETAINED_REJECT("fighter-shade-alpha");
    }'''),
        ("    guardBand = !admitted && (PspSettings_UseGeSideClip()",
         "    guardBand = !admitted && (PspSettings_UseGeSideClip() || fighter"),
        ("        sRetainedStats.rejects[MESH_REJECT_BOUNDS]++;",
         "        if (fighter && gPaceActive) sActorFighter.bounds++;\n        sRetainedStats.rejects[MESH_REJECT_BOUNDS]++;"),
        ("        staticVertices = opaqueAlpha ? NULL : program->geVertices;",
         "        staticVertices = opaqueAlpha && !fighter ? NULL : program->geVertices;"),
        ("    if (!staticVertices && lighting) {", """    if (fighter && !staticVertices) return RETAINED_REJECT("fighter-persistent-stream");
    if (!staticVertices && lighting) {"""),
        ("    if (discard) sRetainedStats.skipped += sRetainedWrites[slot].count;", """    if (fighter && gPaceActive) {
        sActorFighter.native++;
        if (!discard) sActorFighter.restored += sRetainedWrites[slot].count;
    }
    if (discard) sRetainedStats.skipped += sRetainedWrites[slot].count;"""),
    ],
    "src/psp/gfx/gfx_psp_retained_sources.c": [
        ('#include "gfx_psp_retained_sources.h"', '#include "gfx_psp_retained_sources.h"\nextern Gfx aGrangaFighter2DL[];'),
        ("                vertex->uv[0], vertex->uv[1], ((u32) vertex->color[3] << 24) | 0xFFFFFFU,",
         """                vertex->uv[0], vertex->uv[1],
                sRetainedSources[slot].commands == aGrangaFighter2DL ? 0xFFFFFFFFU :
                    ((u32)vertex->color[3] << 24) | 0xFFFFFFU,"""),
    ],
}
