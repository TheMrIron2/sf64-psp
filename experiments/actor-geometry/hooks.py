"""Instrument sampled calls in the isolated Titania frame-pacing build."""

EXP = "experiments/actor-geometry"
HEADER = f'#include "{EXP}/audit.h"'

HOOKS = {
    "src/sys/sys_main.c": [
        ("PspFrameInterpolation_PreparePresentation(task, currentVi, scheduler.presentationVIs);",
         "PspFrameInterpolation_PreparePresentation(task,\n"
         "                    currentVi - (gPaceActive && (Pace_ActorOptions() & PACE_RETAINED_REPLAY_MIDPOINT) ? 1u : 0u),\n"
         "                    scheduler.presentationVIs);"),
    ],
    "src/engine/fox_edisplay.c": [
        ('#include "global.h"', '#include "global.h"\n' + HEADER + '''
#define ACTOR_AUDIT_MARK(id) do { \\
    if (gGameFrameCount % ACTOR_AUDIT_STRIDE == 0 && Pace_TitaniaAudit()) { \\
        Gfx* packet = gMasterDisp++; \\
        gDPNoOpTag(packet, ACTOR_AUDIT_OBJECT | (unsigned)(id)); \\
    } \\
} while (0)'''),
        *[(condition, condition + f"\n            ACTOR_AUDIT_MARK({name}->obj.id);") for name, condition in (
            ("scenery", "            if (scenery->obj.status >= OBJ_ACTIVE) {"),
            ("boss", "        if ((boss->obj.status >= OBJ_ACTIVE) && (boss->obj.id != OBJ_BOSS_BO_BASE_SHIELD)) {"),
            ("sprite", "        if ((sprite->obj.status >= OBJ_ACTIVE) && func_enmy_80060FE4(&sprite->obj.pos, -12000.0f)) {"),
            ("actor", "        if (actor->obj.status >= OBJ_ACTIVE) {\n#ifdef TARGET_PSP\n            PspFrameInterpolation_SetMatrixIdentity(&actor->obj);\n#endif"),
            ("item", "        if (item->obj.status >= OBJ_ACTIVE) {\n#ifdef TARGET_PSP\n            PspFrameInterpolation_SetMatrixIdentity(&item->obj);\n#endif"),
        )],
    ],
    "src/psp/gfx/gfx_psp_dl.c": [
        ("} PspGfxDlContext;", f'}} PspGfxDlContext;\n\n#include "{EXP}/audit.inc.c"'),
        ('#include "src/psp/gfx/gfx_psp_retained_mesh.inc.c"',
         '#include "gfx_psp_retained_mesh.inc.c"'),
        ("    PspProfiler_CountGvtx(count, (ctx->geometryMode & G_LIGHTING) != 0);",
         "    ActorAudit_Write(v0, count);"),
        ("    PspProfiler_CountTransformWork(count,",
         "    if (sActorAuditCall) {\n"
         "        sActorAuditCall->work.loaded += count;\n"
         "        if (ctx->geometryMode & G_LIGHTING) {\n"
         "            sActorAuditCall->work.lit += count;\n"
         "            sActorAuditCall->work.lightMask |= 1u << lightingLightCount;\n"
         "        }\n"
         "    }\n"
         "    PspProfiler_CountTransformWork(count,"),
        ("        // Consume adjacent triangles without repeating state command dispatch",
         "        int actorTriangles = sActorAuditCall && (opcode == PSP_GFX_OP_F3D_TRI1 || opcode == PSP_GFX_OP_F3D_TRI2);\n\n"
         "        if (actorTriangles) ActorAudit_PhaseBegin(AUDIT_TRIANGLE);\n"
         "        // Consume adjacent triangles without repeating state command dispatch"),
        ("            if (ctx->stats.commandCount >= PSP_GFX_DL_MAX_COMMANDS) {\n                goto command_limit;",
         "            if (ctx->stats.commandCount >= PSP_GFX_DL_MAX_COMMANDS) {\n"
         "                if (actorTriangles) ActorAudit_PhaseEnd();\n                goto command_limit;"),
        ("            opcode = psp_gfx_dl_opcode(cmd);\n        }",
         "            opcode = psp_gfx_dl_opcode(cmd);\n        }\n        if (actorTriangles) ActorAudit_PhaseEnd();"),
        ("    va0 = &ctx->vertices[a0];", "    if (sActorAuditActive) {\n"
         "        ActorAudit_ReadTri(a0, b0, c0);\n        ActorAudit_ReadTri(a1, b1, c1);\n    }\n"
         "    va0 = &ctx->vertices[a0];"),
        ("\n\n\n    va = &ctx->vertices[a];\n    vb = &ctx->vertices[b];\n    vc = &ctx->vertices[c];\n    sharedClipCode",
         "\n\n    if (sActorAuditActive) ActorAudit_ReadTri(a, b, c);\n"
         "    va = &ctx->vertices[a];\n    vb = &ctx->vertices[b];\n    vc = &ctx->vertices[c];\n    sharedClipCode"),
        ("    if (!classification->valid || classification->dirty) {",
         "    if (sActorAuditCall) ActorAudit_PhaseBegin(AUDIT_MATERIAL);\n"
         "    if (!classification->valid || classification->dirty) {"),
        ("    psp_gfx_dl_material_class_note(materialClassKey, psp_gfx_dl_material_class_signature(ctx));\n#endif\n    return 1;",
         "    psp_gfx_dl_material_class_note(materialClassKey, psp_gfx_dl_material_class_signature(ctx));\n#endif\n"
         "    if (sActorAuditCall) ActorAudit_PhaseEnd();\n    return 1;"),
        ("            if (gPaceActive) Pace_TitaniaSource(PSP_COMMAND_SOURCE_TAG_ID(cmd->words.w1));\n            continue;\n        }",
         """            if (gPaceActive) Pace_TitaniaSource(PSP_COMMAND_SOURCE_TAG_ID(cmd->words.w1));
            if (sActorAuditActive) {
                sActorAuditSource = PSP_COMMAND_SOURCE_TAG_ID(cmd->words.w1);
                sActorAuditObject = ACTOR_AUDIT_NO_OBJECT;
            }
            continue;
        }
        if ((opcode == G_NOOP) && (cmd->words.w1 & ACTOR_AUDIT_MASK) == ACTOR_AUDIT_OBJECT) {
            unsigned object = cmd->words.w1 & 0xFFFFu;

            if (sActorAuditActive && object < ACTOR_AUDIT_NO_OBJECT) {
                sActorAuditObject = object;
                sActorAuditObjectVisits[sActorAuditReplay][object]++;
            }
            continue;
        }"""),
        ("            ctx->stats.nestedDlFollowed++;",
         """            ActorAuditCall actorCall;
            int actorAudit = sActorAuditActive && (sActorAuditCall || ActorAudit_TracksSource());

            if (actorAudit) ActorAudit_Open(&actorCall, ctx, child, cmd->words.w1);
            ctx->stats.nestedDlFollowed++;"""),
        ("            if (noPush) {\n                return 1;",
         "            if (actorAudit) ActorAudit_Close(&actorCall, ctx);\n"
         "            if (noPush) {\n                return 1;"),
        ("#ifdef PSP_NATIVE_WORLD_EXPERIMENT\n                    else if (ctx->worldRegion) {\n"
         "                        World_CompatibilityLeaf(ctx, child, cmd, \"compiled-compatibility\");\n"
         "                    }\n#endif",
         "                    else {\n"
         "                        if (actorAudit) sActorAuditCall->key.combine |= 0x100u;\n"
         "#ifdef PSP_NATIVE_WORLD_EXPERIMENT\n"
         "                        if (ctx->worldRegion) World_CompatibilityLeaf(ctx, child, cmd, \"compiled-compatibility\");\n"
         "#endif\n                    }"),
        ("    psp_gfx_dl_run_internal(ctx, dl, 0);", "    ActorAudit_Frame();\n    psp_gfx_dl_run_internal(ctx, dl, 0);\n"
         "    sActorAuditActive = 0;"),
    ],
    "src/psp/gfx/gfx_psp_retained_mesh.inc.c": [
        ("static PspGfxDlRetainedCache* sRetainedCache;",
         """#undef RETAINED_REJECT
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
#define RETAINED_REJECT(reason) (ActorAudit_Outcome(reason), World_RejectLeaf(ctx, child, experiment, reason))
#else
#define RETAINED_REJECT(reason) (ActorAudit_Outcome(reason), 0)
#endif

static PspGfxDlRetainedCache* sRetainedCache;"""),
        ("        sRetainedStats.unregistered++;", '        ActorAudit_Outcome("unregistered");\n        sRetainedStats.unregistered++;'),
        ("    if (sRetainedExperimentOnly[slot] && !allowExperiment) return 0;",
         '    if (sRetainedExperimentOnly[slot] && !allowExperiment) {\n'
         '        ActorAudit_Outcome("disabled-experiment");\n        return 0;\n    }'),
        ("    if (discard) sRetainedStats.skipped += sRetainedWrites[slot].count;",
         """    if (sActorAuditCall) {
        ActorAudit_Outcome(staticVertices ? "persistent" : possiblePremul ? "streamed-premultiply" :
                           lighting ? "streamed-ge-lighting" : "streamed-cpu-lighting-or-color");
        sActorAuditCall->work.restored += discard ? 0 : sRetainedWrites[slot].count;
        sActorAuditCall->work.skipped += discard ? sRetainedWrites[slot].count : 0;
        sActorAuditCall->work.triangles += sRetainedCache->mesh.index_count / 3;
        sActorAuditCall->work.output += sRetainedCache->mesh.index_count / 3;
    }
    if (discard) sRetainedStats.skipped += sRetainedWrites[slot].count;"""),
    ],
    "src/psp/gfx/gfx_psp_backend_gu.c": [
        ('#include "src/psp/profiler.h"', '#include "src/psp/profiler.h"\n' + HEADER),
        ("        drawFlags |= GU_TEXTURE_32BITF;\n    }\n    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);\n"
         "    guVertices = psp_gfx_gu_alloc_vertices(vertexCount, vertexSize);\n    if (guVertices == NULL) {",
         "        drawFlags |= GU_TEXTURE_32BITF;\n    }\n    ActorAudit_BackendCopyBegin();\n"
         "    PspProfiler_PhaseBegin(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);\n"
         "    guVertices = psp_gfx_gu_alloc_vertices(vertexCount, vertexSize);\n    if (guVertices == NULL) {\n"
         "        ActorAudit_BackendCopyEnd();", 2),
        ("    bytes = vertexCount * vertexSize;\n    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);",
         "    ActorAudit_BackendCopyEnd();\n    bytes = vertexCount * vertexSize;\n"
         "    PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_PSPGL_VERTEX_STREAM_UPLOAD);", 2),
    ],
}
