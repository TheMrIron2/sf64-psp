#!/usr/bin/env python3
"""Add independent clock, interpolation and scalar ME controls to an isolated build."""

from pathlib import Path
import subprocess
import sys


def edit(path, old, new):
    data = path.read_text()
    if data.count(old) != 1:
        raise ValueError(f"{path} expected one hook for {old!r}")
    path.write_text(data.replace(old, new))


def prepare(build):
    out = build / "actor-hooks"
    subprocess.run([sys.executable, "experiments/actor-geometry/prepare.py", str(out)], check=True)
    edit(out / "sys_main.c", "& PACE_RETAINED_REPLAY_MIDPOINT", "& (1u << 25)")
    header = out / "audio_envelope.h"
    header.write_text(Path("src/psp/audio_envelope.h").read_text())
    edit(header, "struct PspAudioEnvelope {", "struct PspAudioEnvelope {\n    u32 groups, voices;")
    edit(header, "    env->count = 0;",
         "    env->groups++; env->voices += env->count;\n    env->count = 0;")
    worker = out / "audio_me.c"
    edit(worker, '"src/psp/audio_envelope.h"', '"audio_envelope.h"')
    # The quiet mailbox has nine spare words in its cache line
    edit(worker, "static volatile u32 sSharedStorage[",
         '_Static_assert(PSP_AUDIO_ME_SHARED_COUNT == 7, "check latency mailbox slots");\n'
         "static volatile u32 sSharedStorage[")
    edit(worker, "    sMeCommands = (u32) (uintptr_t) commands;",
         "    PSP_AUDIO_ME_SHARED[10] = Pace_ActorOptions() & (1u << 26);\n"
         "    sMeCommands = (u32) (uintptr_t) commands;")
    edit(worker, "            sMeResult = PspAudioMixer_ExecuteCommandListMe(commands, commandCount, envelope);",
         """            storage.groups = storage.voices = 0;
            sMeResult = PspAudioMixer_ExecuteCommandListMe(commands, commandCount,
                PSP_AUDIO_ME_SHARED[10] ? NULL : envelope);
            PSP_AUDIO_ME_SHARED[7] = storage.groups;
            PSP_AUDIO_ME_SHARED[8] = storage.failure;
            PSP_AUDIO_ME_SHARED[9] = storage.voices;""")
    edit(worker, "PACE_ME_WAIT_END, reason, sLastError, 0, 0, 0",
         "PACE_ME_WAIT_END, reason, sLastError, PSP_AUDIO_ME_SHARED[7], PSP_AUDIO_ME_SHARED[8], PSP_AUDIO_ME_SHARED[9]")


if __name__ == "__main__":
    prepare(Path(sys.argv[1]))
