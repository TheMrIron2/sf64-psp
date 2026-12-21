"""Add producer, actor ID, retained leaf and GU counts to the first census."""
from pathlib import Path
import runpy

base = runpy.run_path("experiments/native-fx/prepare.py")
edit = base["edit"]
out = base["out"]

edit("fox_edisplay",
     ("void Object_DrawAll(s32 cullDirection) {", """extern void FxRecorded(unsigned, unsigned, unsigned);
void Object_DrawAll(s32 cullDirection) {
    unsigned recordStart;
    Gfx* recordFirst;"""),
     ("            ACTOR_AUDIT_MARK(actor->obj.id);", """            gDPNoOpTag(gMasterDisp++, ACTOR_AUDIT_OBJECT | actor->obj.id);
            recordFirst = gMasterDisp;
            recordStart = sceKernelGetSystemTimeLow();"""),
     ("""                    break;
            }
        }
    }

    gDPSetFogColor(gMasterDisp++, gFogRed, gFogGreen, gFogBlue, gFogAlpha);
    gSPFogPosition(gMasterDisp++, gFogNear, gFogFar);

    Lights_SetOneLight(&gMasterDisp, -60, -60, 60, 150, 150, 150, 20, 20, 20);""",
      """                    break;
            }
            if (gPaceActive) FxRecorded(256 + actor->obj.id, gMasterDisp - recordFirst,
                                         sceKernelGetSystemTimeLow() - recordStart);
        }
    }

    PSP_COMMAND_SOURCE_MARK(gMasterDisp++, PSP_COMMAND_SOURCE_ACTOR);
    gDPSetFogColor(gMasterDisp++, gFogRed, gFogGreen, gFogBlue, gFogAlpha);
    gSPFogPosition(gMasterDisp++, gFogNear, gFogFar);

    Lights_SetOneLight(&gMasterDisp, -60, -60, 60, 150, 150, 150, 20, 20, 20);"""),
     ("        s32 pass, slot;", """        s32 pass, slot;
        unsigned previous = 0, key, start;
        Gfx* first;"""),
     ("                PSP_EFFECT_TYPE_MARK(gMasterDisp++, effect->obj.id);", """                key = effect->obj.id - 200;
                if (pass == 2) key = 135;
                if (previous != key) PSP_COMMAND_SOURCE_MARK(gMasterDisp++, key);
                previous = key;
                first = gMasterDisp;
                start = sceKernelGetSystemTimeLow();"""),
     ("                PSP_EFFECT_TYPE_MARK(gMasterDisp++, PSP_EFFECT_TYPE_END);", """                if (gPaceActive) FxRecorded(key, gMasterDisp - first, sceKernelGetSystemTimeLow() - start);"""))

signature = "void sceGuDrawArray(int prim, int vtype, int count, const void* indices, const void* vertices) {"
edit("gfx_psp_gu_device", (signature, """unsigned fxDraws, fxTriangles, fxSprites;
unsigned FxListPos(void) { return (unsigned)gu_list->current; }
""" + signature + """
    fxDraws++;
    if (prim == GU_TRIANGLES) fxTriangles += count / 3;
    if (prim == GU_TRIANGLE_STRIP && count >= 3) fxTriangles += count - 2;
    if (prim == GU_SPRITES) fxSprites += count / 2;"""))
edit("gfx_psp_backend_gu",
     ("    return PspGfxGuTexture_Find(request, result);", """    extern unsigned fxFinds, fxHits;
    int hit = PspGfxGuTexture_Find(request, result);
    fxFinds++;
    fxHits += !!hit;
    return hit;"""),
     ("    return PspGfxGuTexture_Create(request, result);", """    extern unsigned fxCreates;
    fxCreates++;
    return PspGfxGuTexture_Create(request, result);"""))
before = Path("experiments/native-fx/census.inc.c").read_text()
detail = Path("experiments/native-fx/detail.inc.c").read_text()
edit("gfx_psp_dl", (before, detail),
     ("            if (sActorAuditActive && object < ACTOR_AUDIT_NO_OBJECT) {",
      """            if (gPaceActive && object < 384) census_mark(ctx, 256 + object);
            if (sActorAuditActive && object < ACTOR_AUDIT_NO_OBJECT) {"""),
     ("    ActorAudit_Write(v0, count);", """    if (ctx->geometryMode & G_LIGHTING) fxLit += count;
    ActorAudit_Write(v0, count);"""))
mesh = out / "gfx_psp_retained_mesh.inc.c"
text = mesh.read_text()
needle = "ctx->stats.commandCount += sRetainedCache->mesh.command_count - texturePrefix;"
assert text.count(needle) == 2
text = text.replace(needle, "fxCulled++;\n    " + needle, 1)
spot = text.rindex(needle)
mesh.write_text(text[:spot] + "fxKept++;\n    " + text[spot:])
