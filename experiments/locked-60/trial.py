"""Add atlas placement bit 16, a sampling profiler bit 20, a level scan bit 8, replay runs bit 26 and the N fixture for any level"""

from pathlib import Path
import subprocess
import sys

root = Path(sys.argv[1])
out = root / "actor-hooks"
subprocess.run([sys.executable, "experiments/ge-skinning/trial.py", str(root)], check=True)


def edit(unit, *pairs):
    path = out / (unit + ".c")
    source = path.read_text()
    for old, new in pairs:
        assert source.count(old) == 1, (unit, old, source.count(old))
        source = source.replace(old, new)
    path.write_text(source)


# bit 28 allows the next tick to start before the last replay leaves the queue
edit("sys_main", ("    sEarly = busyUs >", "    if (!(Pace_ActorOptions() & (1u << 28))) return 0;\n    gEarlyTicks++;\n    sEarly = busyUs >"),
     ("                    pendingTask = Graphics_BuildSimulationTask(\n", "                    PACE_EVENT(PACE_SIM_BEGIN, deadline, gSysFrameCount + 1, gGameFrameCount, 0, 0);\n"
      "                    pendingTask = Graphics_BuildSimulationTask(\n"),
     ("                    simulationTicks = 1;\n", "                    simulationTicks = 1;\n"
      "                    PACE_EVENT(PACE_SIM_END, deadline, gSysFrameCount, gGameFrameCount, 0, 0);\n"),
     ("static s32 Graphics_SimulateEarly(", "unsigned gEarlyTicks;\nstatic s32 Graphics_SimulateEarly("))
# scenes outside a level have no player to sign the tick
edit("sys_main", ("            if (gPaceActive && gPlayer && gGameState == GSTATE_PLAY) {\n",
                  "            if (gPaceActive && gGameState != GSTATE_PLAY) Pace_GeDispatch(gGameFrameCount, renderOnly, 0);\n"
                  "            if (gPaceActive && gPlayer && gGameState == GSTATE_PLAY) {\n"))
edit("gfx_psp_skinned.inc",
     ("    atlas->texture = PspGfxGuTexture_Place(atlas->texture, atlas->pixels, atlas->size, atlas->size);\n",
      """    atlas->texture = (Pace_ActorOptions() & (1u << 16))
        ? PspGfxGuTexture_Place(atlas->texture, atlas->pixels, atlas->size, atlas->size)
        : PspGfxGuTexture_Resident(atlas->pixels, atlas->size, atlas->size, GU_PSM_5551);
    gPlacedDraws += atlas->texture.opaque[0] != ~0U;
"""))
runs = Path("src/psp/gfx/gfx_psp_replay_runs.inc.c").read_text()
for old, new in (("int stamped = PspSettings", "int stamped = (Pace_ActorOptions() & (1u << 26)) && PspSettings"),
                 ("        sRun.mode = RUNS_REPLAY;\n", "        sRun.mode = RUNS_REPLAY;\n        gRunFrames++;\n"),
                 ("    u32 region = sRun.region++;\n", "    u32 region = sRun.region++;\n    gRunRegions++;\n"),
                 ("        sRun.likely = 1;\n", "        sRun.likely = 1;\n        gRunPure++;\n"),
                 ("    PspGfxBackendGu_CallRun(", "    gRunCalls++;\n    gRunPatches += run->patchEnd - run->patch;\n    PspGfxBackendGu_CallRun("),
                 ("// nothing is pending between", "unsigned gRunFrames, gRunRegions, gRunPure, gRunCalls, gRunPatches;\nunsigned gRunState = sizeof(PspGfxDlContext) - offsetof(PspGfxDlContext, hudCanvasScaleX);\n// nothing is pending between")):
    assert runs.count(old) == 1, old
    runs = runs.replace(old, new)
(out / "gfx_psp_replay_runs.inc.c").write_text(runs)
# count which rule sends a retained mesh to the lighting path it takes
edit("gfx_psp_retained_mesh.inc",
     ("    if (!staticVertices && lighting) {\n", """    if (gPaceActive) {
        u32 lights = ctx->groupedLightCount ? ctx->groupedLightCount : ctx->lightCount;
        gLitPath[staticVertices ? 0 : lighting ? 1 : possiblePremul ? 2 : !(ctx->geometryMode & G_LIGHTING) ? 3 :
                 lights > 2 ? 4 : program->hasZeroNormal ? 5 : shadePrim && !primWhiteOpaque ? 6 : 7]++;
    }
    if (!staticVertices && lighting) {
"""))
edit("gfx_psp_dl", ('#include "gfx_psp_retained_mesh.inc.c"', 'unsigned gLitPath[8];\n#include "gfx_psp_retained_mesh.inc.c"'))
edit("gfx_psp_dl", ('#include "src/psp/gfx/gfx_psp_replay_runs.inc.c"', '#include "gfx_psp_replay_runs.inc.c"'))
# bit 27 draws runs of retained meshes in one loop and counts what stops them
chain = Path("src/psp/gfx/gfx_psp_retained_chain.inc.c").read_text()
for old, new in (("// draws pairs", "unsigned gChain[8];\n#define CHAIN_COUNT(i) (gChain[i] += gPaceActive != 0)\n// draws pairs"),
                 
                 ("    if (!ctx->hasProjection ||", """    CHAIN_COUNT(1);
    CHAIN_WHY(8 + (!ctx->textureEnabled ? 0 : (geometry & G_TEXTURE_GEN) ? 1 : !((geometry & G_ZBUFFER) || (ctx->otherModeL & Z_UPD)) ? 2 :
              (ctx->otherModeL & CVG_DST_SAVE) == CVG_DST_SAVE && psp_gfx_dl_blend_enabled(ctx) ? 3 : psp_gfx_dl_depth_bias_enabled(ctx) ? 4 : (geometry & G_CULL_BOTH) == G_CULL_BOTH ? 5 : 6));
    if (!ctx->hasProjection ||"""),
                 ("    keyId = chain_find_key(&key);", "    CHAIN_COUNT(2);\n    keyId = chain_find_key(&key);"),
                 ("            !chain_build(ctx, list, &key, keyId, envRgb, primRgb)) {\n", "            !chain_build(ctx, list, &key, keyId, envRgb, primRgb)) {\n            CHAIN_COUNT(3);\n"),
                 ("if (bounds == RETAINED_FALLBACK) break;", "if (bounds == RETAINED_FALLBACK) { CHAIN_COUNT(4); break; }"),
                 ("        ctx->stats.commandCount += leaf->commands + 1 + load;", "        CHAIN_COUNT(5);\n        if (bounds == RETAINED_ADMIT) CHAIN_COUNT(6);\n        ctx->stats.commandCount += leaf->commands + 1 + load;"),
                 ("            lights = cmd;\n", "            lights = cmd;\n            CHAIN_COUNT(0);\n"),
                 ("    if (cmd == start) return NULL;", "    if (cmd == start) return NULL;\n    CHAIN_COUNT(7);")):
    assert chain.count(old) == 1, old
    chain = chain.replace(old, new)
# each refusal in the builder gets a number and each command that ends a chain is counted
chain = chain.replace("unsigned gChain[8];", "unsigned gChain[8], gChainWhy[16], gChainStop[256], gChainRefused[96][3];\n#define CHAIN_WHY(i) (gChainWhy[i] += gPaceActive != 0, 0)")
head, tail = chain.split("static __attribute__((noinline)) int chain_build(", 1)
body, tail = tail.split("\n}\n", 1)
parts = body.split("return 0;")
chain = head + "static __attribute__((noinline)) int chain_build(" + "".join(
    p + (f"return CHAIN_WHY({i});" if i < len(parts) - 1 else "") for i, p in enumerate(parts)) + "\n}\n" + tail
chain = chain.replace("    CHAIN_COUNT(7);", "    CHAIN_COUNT(7);\n    if (gPaceActive) gChainStop[cmd->words.w0 >> 24]++;")
# the lists and materials that the loop hands back to the normal path
chain = chain.replace("static __attribute__((noinline)) const Gfx* psp_gfx_dl_retained_chain(",
                      "static __attribute__((noinline)) const Gfx* chain_run(") + """
static __attribute__((noinline)) const Gfx* psp_gfx_dl_retained_chain(PspGfxDlContext* ctx, const Gfx* cmd) {
    const Gfx* next = chain_run(ctx, cmd);

    if (gPaceActive && !next && (chain_is_call(cmd) || chain_is_pair(cmd))) {
        u32 list = cmd[!chain_is_call(cmd)].words.w1, i;
        const PspChainLeaf* leaf = &sChainLeaves[CHAIN_SLOT(list)];
        u32 mode = (u32) ctx->combineMode | (ctx->geometryMode & G_LIGHTING ? 256 : 0) |
                   ((ctx->otherModeL & CVG_DST_SAVE) == CVG_DST_SAVE && psp_gfx_dl_blend_enabled(ctx) ? 512 : 0) |
                   (ctx->geometryMode & G_ZBUFFER ? 1024 : 0) | (chain_is_call(cmd) ? 2048 : 0);

        if (leaf->list == (const Gfx*) list && !leaf->spans) mode = 4096;
        for (i = 0; i < 96; i++) {
            if (!gChainRefused[i][2] || (gChainRefused[i][0] == list && gChainRefused[i][1] == mode)) {
                gChainRefused[i][0] = list;
                gChainRefused[i][1] = mode;
                gChainRefused[i][2]++;
                break;
            }
        }
    }
    return next;
}
"""
(out / "gfx_psp_retained_chain.inc.c").write_text(chain)
edit("gfx_psp_dl", ("                if (depth == 0) {\n                    const Gfx* next = psp_gfx_dl_retained_chain",
                    "                if (depth == 0 && (Pace_ActorOptions() & (1u << 27))) {\n                    const Gfx* next = psp_gfx_dl_retained_chain"),
     ('#include "src/psp/gfx/gfx_psp_retained_chain.inc.c"', '#include "gfx_psp_retained_chain.inc.c"'),
     ("            if (depth == 0 && PspGfxBackend_IsGu()) {\n                const Gfx* next = psp_gfx_dl_retained_chain",
      "            if (depth == 0 && (Pace_ActorOptions() & (1u << 27)) && PspGfxBackend_IsGu()) {\n                const Gfx* next = psp_gfx_dl_retained_chain"))
edit("gfx_psp_dl", ("unsigned gSkinnedCalls,", "unsigned gPlacedDraws;\nunsigned gSkinnedCalls,"))
(out / "gfx_psp_gu_texture.c").write_text(
    Path("src/psp/gfx/gfx_psp_gu_texture.c").read_text() + """
unsigned PspTrial_EdramUsed(void) {
    return sPspGfxGuTextureEdramUsedBytes;
}
""")

# samples carry the part of the game that sent the commands
edit("gfx_psp_dl", ("(PSP_COMMAND_SOURCE_TAG_ID(cmd->words.w1));", "(PSP_COMMAND_SOURCE_TAG_ID(cmd->words.w1));\n"
     "            sSixtyTag = (sSixtyTag & 0xFFFFFFu) | PSP_COMMAND_SOURCE_TAG_ID(cmd->words.w1) << 24;"),
     ("unsigned gPlacedDraws;", "extern volatile u32 sSixtyTag;\nunsigned gPlacedDraws;"))
device = (out / "gfx_psp_gu_device.c")
source = device.read_text()
old = "    if (!sKeepsList) {\n        int used = sceGuCheckList();\n"
assert source.count(old) == 1
source = source.replace(old, "    {\n        int bytes = sceGuCheckList();\n        if (bytes > (int) gListPeak[sKeepsList]) gListPeak[sKeepsList] = bytes;\n    }\n" + old)
device.write_text(source.replace("static int sKeepsList;", "static int sKeepsList;\nunsigned gListPeak[2];"))
edit("gfx_psp_backend_gu",
     ("            return NULL;\n        }\n    }\n\n    // GU returns uncached", "            gListRefused++;\n            return NULL;\n        }\n    }\n\n    // GU returns uncached"),
     ("static u32 sPspGfxGuListLimitBytes;", "static u32 sPspGfxGuListLimitBytes;\nunsigned gListRefused, gMeshRefused;"),
     ("static int psp_gfx_gu_begin_mesh(", "static int psp_gfx_gu_begin_mesh_test("),
     ("void* PspGfxBackendGu_AllocateMeshVertices(", """static int psp_gfx_gu_begin_mesh(u32 count, u32 draws, u32 vertexSize) {
    int ok = psp_gfx_gu_begin_mesh_test(count, draws, vertexSize);
    gMeshRefused += !ok;
    return ok;
}

void* PspGfxBackendGu_AllocateMeshVertices("""))

# a fifth value starts the level at that distance and the titania boss is pushed out of the ground
edit("fox_game", ("    Game_SetGameState();\n    if (gGameState == GSTATE_PLAY && gPlayState == PLAY_UPDATE",
                  "    Sixty_Begin();\n    Game_SetGameState();\n    if (gGameState == GSTATE_PLAY && gPlayState == PLAY_UPDATE"),
     ("        gNextGameState = GSTATE_PLAY;\n        gNextLevel = fixtureLevel;\n",
      "        gNextGameState = Sixty_State(fixtureLevel);\n        if (fixtureLevel < SIXTY_TITLE) gNextLevel = fixtureLevel;\n"
      "        if (fixtureLevel == SIXTY_TITLE) gGoToTitle = true;\n        if (fixtureLevel >= SIXTY_TITLE) gTitleState = 0;\n"),
     ("        Map_LevelStart_AudioSpecSetup(fixtureLevel);\n",
      "        if (fixtureLevel < SIXTY_TITLE) Map_LevelStart_AudioSpecSetup(fixtureLevel);\n"),
     ('#include "global.h"', '#include "global.h"\n#include "experiments/locked-60/begin.inc.c"'))
bridge = out / "renderer_bridge.c"
source = bridge.read_text()
assert source.count("gGameState == GSTATE_PLAY && gCurrentLevel == sPaceLevel") == 2
source = source.replace("gGameState == GSTATE_PLAY && gCurrentLevel == sPaceLevel", "Sixty_InScene(sPaceLevel)")
assert source.count("gGameState != GSTATE_PLAY || gCurrentLevel != sPaceLevel") == 1
source = source.replace("gGameState != GSTATE_PLAY || gCurrentLevel != sPaceLevel", "!Sixty_InScene(sPaceLevel)")
bridge.write_text(source)
edit("renderer_bridge",
     ("void Pace_Record(unsigned at,", Path("experiments/locked-60/scan.inc.c").read_text() + "\nvoid Pace_Record(unsigned at,"),
     ("    int intr = sceKernelCpuSuspendIntr();\n    if (gPaceActive) {",
      "    if (Sixty_Note(at, event, a, c, d)) return;\n    int intr = sceKernelCpuSuspendIntr();\n    if (gPaceActive) {"),
     ("sPaceMode == 'D' || sPaceMode == 'J' || sPaceMode == 'K';",
      "sPaceMode == 'D' || sPaceMode == 'J' || sPaceMode == 'K' || sPaceMode == 'N';"),
     ("(!(options & 2048) && last - first > 560)", "(!(options & (2048 | 256)) && last - first > 560)"),
     ("        sPaceRolling = (options & 2048) != 0;",
      "        sPaceRolling = (options & 2048) != 0;\n        if (mode == 'N' && fscanf(file, \"%d%d\", &sSixtyLevel, &sSixtyStart) < 1) return -1;"),
     ("        case 'K':\n", "        case 'K':\n        case 'N':\n"),
     ("sPaceLevel = mode == 'J' ?", "sPaceLevel = mode == 'N' ? sSixtyLevel : mode == 'J' ?"),
     ("        gPaceActive = 1;\n    }\n}", "        Sixty_Start();\n        gPaceActive = 1;\n    }\n}"),
     ("        sPaceSaved = 1;\n        Pace_Save();", "        sPaceSaved = 1;\n        Sixty_Stop();\n        Pace_Save();"),
     ('        fprintf(file, "hidden_tests=', """        extern unsigned gPlacedDraws;
        extern unsigned PspTrial_EdramUsed(void);
        extern u32 sRetainedAllocatedBytes;
        fprintf(file, "retained_bytes=%u\\n", (unsigned) sRetainedAllocatedBytes);
        fprintf(file, "placed_draws=%u\\nedram_used=%u\\nsamples=%d\\nsampler=%08x\\n",
                gPlacedDraws, PspTrial_EdramUsed(), sSixtySamples, sSixtyResult);
        extern unsigned gRunFrames, gRunRegions, gRunPure, gRunCalls, gRunPatches, gRunState;
        extern unsigned gListPeak[2], gListRefused, gMeshRefused;
        fprintf(file, "list_fresh=%u\\nlist_replay=%u\\nlist_refused=%u\\nmesh_refused=%u\\n",
                gListPeak[0], gListPeak[1], gListRefused, gMeshRefused);
        extern unsigned gLitPath[8];
        for (int i = 0; i < 8; i++) fprintf(file, "lit_%d=%u\\n", i, gLitPath[i]);
        extern unsigned gChain[8];
        for (int i = 0; i < 8; i++) fprintf(file, "chain_%d=%u\\n", i, gChain[i]);
        extern unsigned gChainWhy[16], gChainStop[256], gChainRefused[96][3];
        extern Gfx aLaserShotRedDL[];
        for (int i = 0; i < 96 && gChainRefused[i][2]; i++) {
            fprintf(file, "refused_%d=%08x %x %u\\n", i, gChainRefused[i][0] - (unsigned) (uintptr_t) aLaserShotRedDL,
                    gChainRefused[i][1], gChainRefused[i][2]);
        }
        for (int i = 0; i < 16; i++) if (gChainWhy[i]) fprintf(file, "why_%d=%u\\n", i, gChainWhy[i]);
        for (int i = 0; i < 256; i++) if (gChainStop[i]) fprintf(file, "stop_%02x=%u\\n", i, gChainStop[i]);
        fprintf(file, "run_frames=%u\\nrun_regions=%u\\nrun_pure=%u\\nrun_calls=%u\\nrun_patches=%u\\nrun_state=%u\\n",
                gRunFrames, gRunRegions, gRunPure, gRunCalls, gRunPatches, gRunState);
        fprintf(file, "hidden_tests="""))

# the map leaves out one part of its scene at a time so the cost of each part can be read from one run
source = Path("src/overlays/ovl_menu/fox_map.c").read_text()
parts = ["static void Map_PlanetSharedLayers_Draw(void) {\n", "static void Map_PlanetBase_Draw(PlanetId planetId) {\n",
         "void Map_MeteoMeteors_Draw(void) {\n", "void Map_Area6Ships_Draw(void) {\n",
         "static void Map_VenomCloudPair_Draw(void) {\n", "void Map_SolarRays_Draw(PlanetId planetId) {\n",
         "void Map_PathLines_Draw(s32 index) {\n", "void Map_Cursor_draw(void) {\n", "void Map_801A9DE8(void) {\n",
         "static void Map_PlanetCloudLayer_Draw(PlanetId planetId) {\n"]
for bit, head in enumerate(parts):
    assert source.count(head) == 1, head
    source = source.replace(head, head + f"    if (gMapSkip & {1 << bit}) return;\n")
old = "    Map_LevelSelect_Draw();\n"
assert source.count(old) == 1
source = source.replace(old, "    if (!(gMapSkip & 1024))\n" + old)
source = source.replace("    Map_LevelSelect();\n", "    if (!(gMapSkip & 4096)) Map_LevelSelect();\n")
(out / "fox_map.c").write_text(source.replace('#include "global.h"', '#include "global.h"\nextern unsigned gMapSkip;', 1))
edit("fox_game", ("            Background_DrawStarfield();\n            OvlMenu_CallFunction(OVLCALL_MAP_DRAW, NULL);",
                  "            if (!(gMapSkip & 2048)) Background_DrawStarfield();\n            OvlMenu_CallFunction(OVLCALL_MAP_DRAW, NULL);"),
     ("        if (fixtureLevel == SIXTY_TITLE) gGoToTitle = true;\n",
      "        if (fixtureLevel == SIXTY_TITLE) gGoToTitle = true;\n        if (fixtureLevel >= SIXTY_TITLE) gGameFrameCount = 0;\n"))

# bit 14 shows the inside of both bacoon shells and an odd start gives them coordinates from the cpu
edit("fox_aq", ("    Animation_DrawSkeleton(3, aAqBacoonSkel, this->vwork, Aquas_AqBacoon_OverrideLimbDraw, Aquas_AqBacoon_PostLimbDraw,\n",
                """    extern unsigned Pace_ActorOptions(void);

    if (Pace_ActorOptions() & (1u << 14)) {
        static Lights1 shellLights = gdSPDefLights1(90, 90, 90, 160, 160, 160, 40, 60, 90);
        s32 i;

        for (i = 0; i < 2; i++) {
            Matrix_Push(&gGfxMatrix);
            Matrix_Copy(gGfxMatrix, &gIdentityMatrix);
            Matrix_Translate(gGfxMatrix, i ? 1300.0f : -1300.0f, -900.0f, -4500.0f, MTXF_APPLY);
            Matrix_RotateX(gGfxMatrix, (i ? -1.0f : 1.0f) * (M_PI / 2) + (gGameFrameCount % 40 - 20) * 0.03f, MTXF_APPLY);
            Matrix_RotateZ(gGfxMatrix, (gGameFrameCount % 30 - 15) * 0.03f, MTXF_APPLY);
            Matrix_SetGfxMtx(&gMasterDisp);
            RCP_SetupDL(&gMasterDisp, SETUPDL_57);
            gSPSetLights1(gMasterDisp++, shellLights);
            gSPDisplayList(gMasterDisp++, i ? ast_aquas_seg6_gfx_171A0 : ast_aquas_seg6_gfx_17D60);
            Matrix_Pop(&gGfxMatrix);
        }
        return;
    }
    Animation_DrawSkeleton(3, aAqBacoonSkel, this->vwork, Aquas_AqBacoon_OverrideLimbDraw, Aquas_AqBacoon_PostLimbDraw,
"""))
edit("gfx_psp_retained_mesh.inc", ("    if (program->texgen && (!lighting ||", "    int Sixty_Level(int* start);\n    int texgenStart = 0;\n    Sixty_Level(&texgenStart);\n    if (program->texgen && ((texgenStart & 1) || !lighting ||"))

# a level scan with an odd last tick writes the commands of its first fresh image to stream.bin
edit("gfx_psp_dl", ("    psp_gfx_dl_reset_context(ctx);\n    ctx->taskIndex = taskIndex;\n",
                    "    psp_gfx_dl_reset_context(ctx);\n    ctx->taskIndex = taskIndex;\n    Sixty_Stream(dl);\n"),
     ("unsigned gPlacedDraws;", "void Sixty_Stream(const Gfx* dl);\nunsigned gPlacedDraws;"))

# bit 12 builds each mesh when it is first drawn
source = Path("src/engine/fox_load.c").read_text()
old = "    PspRenderer_SceneFiles(scene);"
assert source.count(old) == 1
source = source.replace(old, "    if (!(Pace_ActorOptions() & (1u << 12))) PspRenderer_SceneFiles(scene);")
source = source.replace('#include "fox_load_inits.c"', '#include "src/engine/fox_load_inits.c"\nunsigned Pace_ActorOptions(void);')
(out / "fox_load.c").write_text(source)
source = Path("src/psp/gfx/gfx_psp_retained_sources.c").read_text()
old = "static u32 sRetainedAllocatedBytes;"
assert source.count(old) == 1
(out / "gfx_psp_retained_sources.c").write_text(source.replace(old, old[len("static "):]))
