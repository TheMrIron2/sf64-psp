"""Generate isolated low-overhead Corneria builds on either ME transport."""

import argparse
import shlex
import shutil
import subprocess
from pathlib import Path


WORKSPACE = Path(__file__).resolve().parents[2]
BASELINE = "3f10af7a"


def replace(source, old, new):
    if source.count(old) != 1:
        raise ValueError(f"expected exactly one hook for {old!r}")
    return source.replace(old, new, 1)


def snapshot(root, revision, working):
    root.mkdir(parents=True)
    archive = root / "snapshot.tar"
    paths = ["Makefile", "src", "include", "lib", "assets/yaml/us", "tools/psp_validate_assets.py"]
    with archive.open("wb") as stream:
        subprocess.run(["git", "archive", revision, *paths], cwd=WORKSPACE, stdout=stream, check=True)
    subprocess.run(["tar", "-xf", str(archive), "-C", str(root)], check=True)
    archive.unlink()

    if working:
        changed = subprocess.check_output(
            ["git", "-c", "core.safecrlf=false", "diff", "--name-only", "-z", "HEAD", "--", "Makefile", "src", "include"],
            cwd=WORKSPACE,
        ).decode().split("\0")
        for name in filter(None, changed):
            src = WORKSPACE / name
            dst = root / name
            if src.is_file():
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(src, dst)
            elif dst.is_file():
                dst.unlink()
    shutil.copyfile(WORKSPACE / "include/mods.h", root / "include/mods.h")
    for name in ("src/assets", "baserom", "lib/n64psp", "lib/pspgl"):
        dst = root / name
        if dst.is_dir():
            dst.rmdir()
        dst.symlink_to(WORKSPACE / name, target_is_directory=True)
    for entry in (WORKSPACE / "include/assets").iterdir():
        dst = root / "include/assets" / entry.name
        if not dst.exists():
            dst.symlink_to(entry, target_is_directory=entry.is_dir())


def prepare(root, working):
    generated = root / "fixture"
    generated.mkdir(exist_ok=True)
    fixture = generated / "corneria-me.inc.c"
    shutil.copyfile(Path(__file__).with_name(fixture.name), fixture)
    sources = {}

    name = "src/engine/fox_game.c"
    text = (root / name).read_text()
    text = replace(text, '#include "mods.h"', '''#include "mods.h"
#include "src/psp/audio_mode.h"
#include "src/psp/frame_scheduler.h"
void PspSettings_SetDisplayMode(int);
extern s32 sRandSeed1, sRandSeed2, sRandSeed3;
int scePowerSetClockFrequency(int, int, int);
s32 CMe_Tick(void) {
    return gGameState == GSTATE_PLAY && gCurrentLevel == LEVEL_CORNERIA &&
           gPlayState == PLAY_UPDATE ? gGameFrameCount : -1;
}
u32 CMe_LevelMode(void) { return gLevelMode; }''')
    text = replace(text, "    Game_SetGameState();", '''    if (gSysFrameCount == 180 && gGameState != GSTATE_PLAY) {
        extern void Map_LevelStart_AudioSpecSetup(LevelId level);

        scePowerSetClockFrequency(222, 222, 111);
        PspSettings_SetDisplayMode(2);
        PspFrameScheduler_SetPresentationHz(60);
        PspAudioMode_Request(PSP_AUDIO_ASYNC);
        Map_LevelStart_AudioSpecSetup(LEVEL_CORNERIA);
        gNextGameState = GSTATE_PLAY;
        gNextLevel = LEVEL_CORNERIA;
        Rand_SetSeed(1234, 5678, 9012);
        sRandSeed1 = 1234;
        sRandSeed2 = 5678;
        sRandSeed3 = 9012;
    }
    Game_SetGameState();
    if (CMe_Tick() >= 0 && gPlayer && gPlayer[0].state == PLAYERSTATE_ACTIVE) {
        gPlayer[0].shields = 255;
    }''')
    sources[name] = text

    name = "src/psp/platform.c"
    text = (root / name).read_text()
    text = replace(text, "void PspPlatform_RunGfxTask(SPTask* task) {", f'''u32 sceKernelGetSystemTimeLow(void);
#include "{fixture}"

void PspPlatform_RunGfxTask(SPTask* task) {{''')
    text = replace(text, "    presented = PspRenderer_RenderGfxTask(task, sGfxTaskCount);", '''    {
        s32 tick = CMe_Tick();
        u32 mode = CMe_LevelMode();
        u32 start = CMe_BeginFrame(tick, mode);
        presented = PspRenderer_RenderGfxTask(task, sGfxTaskCount);
        CMe_EndFrame(tick, mode, start, presented);
    }''')
    sources[name] = text

    name = "src/psp/audio_output.c"
    sources[name] = (root / name).read_text() + '''
void CMe_OutputCounts(u32* counts) {
    counts[0] = sSubmittedBlocks;
    counts[1] = sStarvations;
    counts[2] = sOutputErrors;
}
'''
    name = "src/psp/audio_envelope.h"
    text = (root / name).read_text()
    if working:
        publish = "            meCoreMemcpy(channels + lane*192, env->output[lane]+32, Length*2);"
        text = replace(text, publish, publish + "\n        sCMeVmeGroups++;")
    else:
        end = "    env->count = 0;\n    return 0;"
        text = replace(text, end, "    sCMeVmeGroups++;\n" + end)
    envelope = generated / "audio_envelope.h"
    envelope.write_text(text)

    name = "src/psp/audio_me.c"
    text = (root / name).read_text()
    text = replace(text, f'#include "{name[:-2]}.h"', f'''#include "{name[:-2]}.h"
void CMe_RecordJob(u32 commands, u32 cycles, u32 groups, u32 latency, s32 result);

static volatile u32 sCMeMailbox[16] __attribute__((aligned(64), section(".uncached")));
#define sCMeCycles (((volatile u32*) ((uintptr_t) sCMeMailbox | 0x40000000u))[0])
#define sCMeVmeGroups (((volatile u32*) ((uintptr_t) sCMeMailbox | 0x40000000u))[1])

u32 sCMeProbe[8];
static u32 cme_count(void) {{
    u32 value;
    __asm__ volatile("mfc0 %0, $9" : "=r"(value) :: "memory");
    return value;
}}''')
    text = replace(text, '#include "src/psp/audio_envelope.h"', f'#include "{envelope}"')
    if working:
        start = "        PspAudioEnvelope* envelope = NULL;\n"
        text = replace(text, start, start + "        u32 cmeStart = cme_count();\n        sCMeVmeGroups = 0;\n")
        end = '    }\n    __asm__ volatile("sync" ::: "memory");\n    sMistCompleted = 1;'
        text = replace(text, end, "        sCMeCycles = cme_count() - cmeStart;\n" + end)
    else:
        start = "            s32 commandCount = (s32) sMeCommandCount;\n"
        text = replace(text, start, start + "            u32 cmeStart = cme_count();\n            sCMeVmeGroups = 0;\n")
        end = "            meLibSync();\n            sMeState = PSP_AUDIO_ME_IDLE;\n            meLibSync();\n            if (sMeCompletionEnabled)"
        text = replace(text, end, "            sCMeCycles = cme_count() - cmeStart;\n" + end)
    end = "    sPending = 0;\n" + ("#if PSP_AUDIO_ME_MIST" if working else "#if PSP_AUDIO_PROFILE")
    text = replace(text, end, '''    CMe_RecordJob(sPendingCommandCount, sCMeCycles, sCMeVmeGroups,
                 sceKernelGetSystemTimeLow() - sPendingStart, sLastError);
''' + end)
    sources[name] = text

    name = "src/psp/audio_pcm.c"
    sources[name] = replace((root / name).read_text(), "    count = i;", """    count = i;
    {
        extern unsigned sCMeProbe[8];
        sCMeProbe[0] = (unsigned)pool;
        sCMeProbe[1] = used;
        sCMeProbe[2] = tier;
    }""")
    name = "src/psp/main.c"
    sources[name] = replace((root / name).read_text(), "    PspAudioPcm_Init();", """    PspAudioPcm_Init();
    {
        extern void CMe_Prepare(void);
        CMe_Prepare();
    }""")

    make = []
    for name, text in sources.items():
        overlay = generated / Path(name).name
        overlay.write_text(text)
        make.append(f'''$(BUILD_DIR)/{name[:-2]}.o: {overlay} Makefile src/psp/sources.mk $(COMPILE_FLAGS_STAMP) {fixture} {envelope}
\t@mkdir -p $(@D)
\t$(CC) -c $(CFLAGS) $(source_warning_flags) -I{Path(name).parent} -o $@ $<
''')
    (generated / "fixture.mk").write_text("\n".join(make))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--refresh-hooks", action="store_true")
    args = parser.parse_args()
    base = args.directory.resolve()
    head = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=WORKSPACE, text=True).strip()
    if not args.refresh_hooks:
        base.mkdir()
    for arm, revision in (("pre-mist", BASELINE), ("current", head)):
        working = arm == "current"
        root = base / arm
        if not args.refresh_hooks:
            snapshot(root, revision, working)
        prepare(root, working)
        command = ["make", "-f", "Makefile", "-f", "fixture/fixture.mk", "--jobserver-style=pipe", "-j8",
                   "BUILD_DIR=build", "PSP_FPS_OVERLAY=0", "PSP_LOG=0",
                   "PSP_AUDIO_PROFILE=0", f"SF64_GIT_SHA={revision}", "psp"]
        print(f"cd {shlex.quote(str(root))} && {shlex.join(command)}")


if __name__ == "__main__":
    main()
