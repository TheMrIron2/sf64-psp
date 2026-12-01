"""Insert producer census scopes in generated Aquas fixture sources."""

import re

HEADER = '#include "experiments/native-bolse/aquas-draw.h"\n'


def functions(source, entries):
    changes = []
    for name, phase in entries.items():
        match = re.search(r'^\w[^\n]*\b' + name + r'\([^{};]*\) \{', source, re.MULTILINE)
        if match is None:
            raise ValueError(f'Cannot find producer entry {name}')
        declaration = match.group()
        changes.append((declaration, declaration + f'\n    AQ_DRAW_SCOPE({phase});'))
    return changes


def instrument(path, source):
    name = path.rsplit('/', 1)[-1]
    scopes = {
        'sys_matrix.c': {
            'Matrix_Copy': 'AQ_DRAW_COPY', 'Matrix_Push': 'AQ_DRAW_STACK', 'Matrix_Pop': 'AQ_DRAW_STACK',
            'Matrix_Translate': 'AQ_DRAW_TRANSLATE', 'Matrix_Scale': 'AQ_DRAW_SCALE',
            **{f'Matrix_Rotate{axis}': 'AQ_DRAW_ROTATE' for axis in ('X', 'Y', 'Z', 'Axis')},
            'Matrix_MultVec3f': 'AQ_DRAW_VECTOR', 'Matrix_MultVec3fNoTranslate': 'AQ_DRAW_VECTOR',
            'Matrix_ToMtx': 'AQ_DRAW_CONVERT', 'Matrix_FromMtx': 'AQ_DRAW_CONVERT',
        },
        'fox_std_lib.c': {
            'Animation_DrawSkeleton': 'AQ_DRAW_SKELETON', 'Animation_DrawLimb': 'AQ_DRAW_SKELETON',
            'Animation_GetLimbIndex': 'AQ_DRAW_LIMB_INDEX', 'Animation_GetFrameData': 'AQ_DRAW_ANIMATION',
            'Lib_Texture_Scroll': 'AQ_DRAW_TEXTURE', 'Lib_Texture_Mottle': 'AQ_DRAW_TEXTURE',
        },
        'fox_edisplay.c': {
            'Effect_DrawAll': 'AQ_DRAW_EFFECTS', 'Display_SetSecondLight': 'AQ_DRAW_LIGHTING',
            'func_edisplay_8005F9DC': 'AQ_DRAW_VISIBILITY',
        },
        'fox_display.c': {'Display_CheckPlayerVisible': 'AQ_DRAW_VISIBILITY'},
        'fox_enmy.c': {'func_enmy_80060FE4': 'AQ_DRAW_VISIBILITY'},
        'fox_rcp.c': {func: 'AQ_DRAW_COMMAND' for func in (
            'RCP_SetupDL', 'RCP_SetFog', 'RCP_SetupDL_27', 'RCP_SetupDL_29', 'RCP_SetupDL_57', 'RCP_SetupDL_60')},
    }
    additions = {
        'fox_display.c': [
            ('        World_BuildOrdered(orderedStart, gMasterDisp);',
             '        AQ_DRAW_WORK(AQ_DRAW_EXTRACT, World_BuildOrdered(orderedStart, gMasterDisp));'),
        ],
        'fox_game.c': [
            ('        PSP_TRACE("game update: draw");',
             '        Gfx* aqFirstCommand = gMasterDisp;\n        Mtx* aqFirstMatrix = gGfxMtx;\n'
             '        AquasDraw_Begin(gGameFrameCount);\n        PSP_TRACE("game update: draw");'),
            ('        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_DRAW_GENERATION);',
             '        AquasDraw_End(gAquasGameDraw, gMasterDisp - aqFirstCommand, gGfxMtx - aqFirstMatrix);\n'
             '        PspProfiler_PhaseEnd(PSP_PROFILE_PHASE_DRAW_GENERATION);'),
        ],
        'sys_matrix.c': [
            ('void Matrix_Mult(Matrix* mtx, Matrix* tf, u8 mode) {',
             'void Matrix_Mult(Matrix* mtx, Matrix* tf, u8 mode) {\n'
             '    if (gAquasDrawSample && mode == MTXF_APPLY) AquasDraw_Multiply(mtx, tf);\n'
             '    AQ_DRAW_SCOPE(mode == MTXF_APPLY ? AQ_DRAW_MULT : AQ_DRAW_NEW);'),
            ('    PspFrameInterpolation_RecordMatrix(dest, flags, drawSite);',
             '    AQ_DRAW_WORK(AQ_DRAW_RECORD, PspFrameInterpolation_RecordMatrix(dest, flags, drawSite));'),
            ('    *(Matrix*) dest = *src;', '    AQ_DRAW_WORK(AQ_DRAW_CONVERT, *(Matrix*) dest = *src);'),
            ('    PSP_RENDERER_DL_MTXF((*gfx)++, dest, flags);',
             '    AQ_DRAW_WORK(AQ_DRAW_COMMAND, PSP_RENDERER_DL_MTXF((*gfx)++, dest, flags));'),
        ],
        'fox_edisplay.c': [
            ('    for (i = 0, actor = &gActors[0]; i < ARRAY_COUNT(gActors); i++, actor++) {',
             '    {\n    AQ_DRAW_SCOPE(AQ_DRAW_ACTORS);\n'
             '    for (i = 0, actor = &gActors[0]; i < ARRAY_COUNT(gActors); i++, actor++) {'),
            ('    gDPSetFogColor(gMasterDisp++, gFogRed, gFogGreen, gFogBlue, gFogAlpha);\n'
             '    gSPFogPosition(gMasterDisp++, gFogNear, gFogFar);\n\n'
             '    Lights_SetOneLight(&gMasterDisp, -60',
             '    }\n\n    gDPSetFogColor(gMasterDisp++, gFogRed, gFogGreen, gFogBlue, gFogAlpha);\n'
             '    gSPFogPosition(gMasterDisp++, gFogNear, gFogFar);\n\n'
             '    Lights_SetOneLight(&gMasterDisp, -60'),
        ],
        'fox_std_lib.c': [
            (f'        {statement};', f'        AQ_DRAW_WORK({phase}, {statement});')
            for phase, statement in (
                ('AQ_DRAW_OVERRIDE', 'override = overrideLimbDraw(limbIndex - 1, &dList, &trans, &rot, data)'),
                ('AQ_DRAW_OVERRIDE', 'override = overrideLimbDraw(rootIndex - 1, &dList, &baseTrans, &baseRot, data)'),
                ('AQ_DRAW_POST_LIMB', 'postLimbDraw(limbIndex - 1, &rot, data)'),
                ('AQ_DRAW_POST_LIMB', 'postLimbDraw(rootIndex - 1, &baseRot, data)'),
            )
        ] + [
            ('            Matrix_SetGfxMtx(&gMasterDisp);\n            gSPDisplayList(gMasterDisp++, dList);',
             '            Matrix_SetGfxMtx(&gMasterDisp);\n'
             '            AQ_DRAW_WORK(AQ_DRAW_COMMAND, gSPDisplayList(gMasterDisp++, dList));', 2),
        ],
    }
    if name not in scopes and name not in additions:
        return source
    header = '#include "sys.h"' if name == 'sys_matrix.c' else '#include "global.h"'
    changes = [(header, header + '\n' + HEADER.rstrip())]
    changes += functions(source, scopes.get(name, {})) + additions.get(name, [])
    for old, new, *count in changes:
        if source.count(old) != (count[0] if count else 1):
            raise ValueError(f'Unexpected producer source at {path}: {old}')
        source = source.replace(old, new)
    return source
