"""Measure the manifest's persistent actors on the standard renderer."""

HEADER = '#include "experiments/actor-geometry/persistent.h"'
HOOKS = {
    'src/engine/fox_game.c': [
        ('        Rand_SetSeed(1234, 5678, 9012);',
         '        Rand_SetSeed(1234, 5678, 9012);\n'
         '        if (Pace_ActorOptions() & 32768) {\n'
         '            extern s32 sRandSeed1, sRandSeed2, sRandSeed3;\n\n'
         '            sRandSeed1 = 1234;\n'
         '            sRandSeed2 = 5678;\n'
         '            sRandSeed3 = 9012;\n'
         '        }'),
    ],
    'src/psp/gfx/gfx_psp_dl.c': [
        ('#include "experiments/actor-geometry/audit.inc.c"', '#include "experiments/actor-geometry/audit.inc.c"\n'
         '#include "experiments/actor-geometry/persistent.inc.c"'),
        ('            if (actorAudit) ActorAudit_Open(&actorCall, ctx, child, cmd->words.w1);',
         '            int trackedActor = ActorTrial_Track(child);\n'
         '            if (actorAudit) ActorAudit_Open(&actorCall, ctx, child, cmd->words.w1);'),
        ('            if (actorAudit) ActorAudit_Close(&actorCall, ctx);',
         '            if (actorAudit) ActorAudit_Close(&actorCall, ctx);\n'
         '            if (trackedActor) ActorTrial_Close();'),
        ('    ActorAudit_Frame();', '    __builtin_memset(sActorTrialStats, 0, sizeof(sActorTrialStats));\n    ActorAudit_Frame();'),
        ('    sActorAuditActive = 0;', '    ActorTrial_Record();\n    sActorAuditActive = 0;'),
        ('    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_TEXTURE_PREPARE);',
         '    if (sActorTrialCurrent) sActorTrialCurrent->textures++;\n'
         '    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_TEXTURE_PREPARE);'),
    ],
    'src/psp/gfx/gfx_psp_retained_mesh.inc.c': [
        ('    persistentActor = sRetainedPersistentActors[slot];',
         '    persistentActor = sRetainedPersistentActors[slot];\n'
         '    if (persistentActor && !ActorTrial_Enabled(child)) return RETAINED_REJECT("actor-control");\n'
         '    unsigned instanceStart = ActorTrial_Clock();'),
        ('        sRetainedStats.rejects[MESH_REJECT_BOUNDS]++;',
         '        if (sActorTrialCurrent) sActorTrialCurrent->bounds++;\n'
         '        sRetainedStats.rejects[MESH_REJECT_BOUNDS]++;'),
        ('    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_OTHER);',
         '    unsigned phaseStart = ActorTrial_Clock();\n'
         '    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_OTHER);\n'
         '    ActorTrial_Time(ACTOR_DRAIN, phaseStart);'),
        ('        if (!texturePrefix) psp_gfx_dl_retained_material(ctx, &span->material);',
         '        if (!texturePrefix && span->material.flags) {\n'
         '            phaseStart = ActorTrial_Clock();\n'
         '            psp_gfx_dl_retained_material(ctx, &span->material);\n'
         '            if (sActorTrialCurrent) sActorTrialCurrent->materials++;\n'
         '            ActorTrial_Time(ACTOR_MATERIAL, phaseStart);\n        }'),
        ('            psp_gfx_dl_resolve_effective_material_state(ctx);',
         '            phaseStart = ActorTrial_Clock();\n'
         '            if (sActorTrialCurrent) sActorTrialCurrent->spans++;\n'
         '            psp_gfx_dl_resolve_effective_material_state(ctx);'),
        ('            psp_gfx_dl_update_texture_uv_coefficients(ctx);',
         '            psp_gfx_dl_update_texture_uv_coefficients(ctx);\n'
         '            ActorTrial_Time(ACTOR_TEXTURE, phaseStart);'),
        ('    if (discard) psp_gfx_dl_retained_discard_slots(ctx);',
         '    phaseStart = ActorTrial_Clock();\n    if (discard) psp_gfx_dl_retained_discard_slots(ctx);'),
        ('    else psp_gfx_dl_retained_final_slots(ctx);',
         '    else psp_gfx_dl_retained_final_slots(ctx);\n    ActorTrial_Time(ACTOR_RESTORE, phaseStart);'),
        ('    psp_gfx_dl_retained_draw(ctx, stream, discard, program, lighting, staticVertices, texturePrefix);',
         '    ActorTrial_Time(ACTOR_INSTANCE, instanceStart);\n'
         '    if (sActorTrialCurrent) {\n'
         '        sActorTrialCurrent->native++;\n'
         '        if (!discard) sActorTrialCurrent->restored += sRetainedWrites[slot].count;\n    }\n'
         '    psp_gfx_dl_retained_draw(ctx, stream, discard, program, lighting, staticVertices, texturePrefix);'),
    ],
    'src/psp/gfx/gfx_psp_backend_gu.c': [
        ('#include "experiments/actor-geometry/audit.h"', '#include "experiments/actor-geometry/audit.h"\n' + HEADER),
        ('    if (!psp_gfx_gu_prepare_colored_draw_with_model(state, modelview, lighting != NULL)) return;\n    if (lighting) {',
         '    unsigned phaseStart = ActorTrial_Clock();\n'
         '    if (!psp_gfx_gu_prepare_colored_draw_with_model(state, modelview, lighting != NULL)) return;\n    if (lighting) {'),
        ('    sceGuDrawArray(GU_TRIANGLES, flags, count, indices, vertices);',
         '    ActorTrial_Time(ACTOR_GU_STATE, phaseStart);\n    phaseStart = ActorTrial_Clock();\n'
         '    sceGuDrawArray(GU_TRIANGLES, flags, count, indices, vertices);\n'
         '    ActorTrial_Time(ACTOR_GU_DRAW, phaseStart);'),
    ],
}
