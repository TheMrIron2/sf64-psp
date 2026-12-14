from pathlib import Path
import re
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
def function(path, name):
    source = (root / path).read_text()
    return re.search(r'^(?:SPTask\*|int) ' + name + r'\([^)]*\) \{.*?^\}', source, re.M | re.S).group()
mode = (root / 'src/psp/audio_mode.c').read_text()
mode = re.sub(r'^#include .*\n', '', mode, flags=re.M)
fixture = (root / 'experiments/audio-capacity/audio_modes_fixture.c').read_text()
fixture = fixture.replace('/* MODE */', (root / 'src/psp/audio_mode.h').read_text() + '\n' + mode)
me = (root / 'src/psp/audio_me.c').read_text()
shared = me[me.index('typedef enum {'):me.index('static volatile u32 sSharedStorage')]
shared += 'static volatile u32 PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_COUNT];\n'
shared += me[me.index('static int sMixerOnMe;'):me.index('#if PSP_AUDIO_VME\n#define sVmeState')]
shared += me[me.index('static s32 sPendingCommandCount;'):me.index('static SceUID sCompletionSema')]
fixture = fixture.replace('/* MAILBOX */', shared)
fixture = fixture.replace('/* HANDOVER */', me[me.index('static int psp_audio_me_retire'):me.index('void PspAudioMe_GetVmeSmokeResult')])
fixture = fixture.replace('/* TASK */', function('src/audio/audio_thread.c', 'AudioThread_CreateTask'))
worker = me[me.index('__attribute__((noinline, aligned(4))) void meLibOnProcess'):me.index('int PspAudioMe_Boot')]
assert worker.index('if (sMeInvalidateMixer)') < worker.index('sMeResult = PspAudioMixer_ExecuteCommandListMe')
entry = (root / 'src/sys/sys_main.c').read_text()
assert 'PspAudioMode_GetActive() == PSP_AUDIO_OFF || task == NULL' in entry
with tempfile.TemporaryDirectory(prefix='sf64-audio-modes-') as temporary:
    source = Path(temporary) / 'audio.c'
    source.write_text(fixture)
    binary = Path(temporary) / 'audio'
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-variable',
                    '-Wno-unused-but-set-variable', '-Wno-pointer-to-int-cast', '-Wno-int-to-pointer-cast',
                    '-fsanitize=address,undefined', '-g', str(source), '-o', str(binary)], check=True)
    for args in ([], ["timeout"], ["direct", "fault"]):
        subprocess.run([str(binary), *args], check=True, env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"})
