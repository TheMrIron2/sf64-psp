#!/usr/bin/env python3
"""Build a state-explicit interpreter and a paired copy-backed ME probe."""

from pathlib import Path
import re
import runpy
import sys

latency = runpy.run_path("experiments/frame-pacing/prepare_latency.py")
edit = latency["edit"]

STATEFUL = (
    "ClearBuffer", "LoadBuffer", "SaveBuffer", "LoadADPCM", "SetBuffer",
    "Interleave", "DMEMMove", "SetLoop", "ADPCMdec", "Resample", "EnvSetup1",
    "EnvSetup2", "EnvMixer", "Mix", "S8Dec", "AddMixer", "Duplicate",
    "DMEMMove2", "ResampleZoh", "Interl", "Filter", "HiLoGain", "UnkCmd19",
)
REPLAY = ("EnvSetup1", "EnvSetup2", "EnvMixer")


def prepare_mixer(out):
    data = Path("src/psp/audio_mixer.c").read_text()
    layout = re.search(r"typedef struct \{\n    uint16_t in;.*?\} PspAudioMixerState;", data, re.S)
    if not layout:
        raise ValueError("could not locate the mixer state layout")
    public = Path("src/psp/audio_mixer.h").read_text()
    hooks = re.findall(r"^void a(?:EnvSetup1|EnvSetup2|EnvMixer)Impl\([^;]+;", public, re.M)
    if len(hooks) != len(REPLAY):
        raise ValueError("could not locate the envelope replay signatures")
    replay_decls = "\n".join(line.replace("Impl(", "ImplAt(PspAudioMixerState* mixer, ") for line in hooks)
    envelope_decl = re.search(r"^int PspAudioEnvelope_Mix\([^;]+;", public, re.M)
    if not envelope_decl:
        raise ValueError("could not locate the envelope entry signature")
    envelope_decl = envelope_decl[0].replace("_Mix(", "_MixAt(PspAudioMixerState* mixer, ")
    (out / "mixer_state.h").write_text(
        '#ifndef ME_TRIAL_STATE_H\n#define ME_TRIAL_STATE_H\n'
        '#include "src/psp/audio_mixer.h"\n\n'
        + layout[0].replace("DMEM_BUF_SIZE", "0x1B90") + "\n"
        + replay_decls + "\n" + envelope_decl + """
_Static_assert(sizeof(PspAudioMixerState) == 7424, "update trial state size");
s32 PspAudioMixer_ExecuteAt(PspAudioMixerState* mixer, const Acmd* commands,
                            s32 count, PspAudioEnvelope* env);
s32 PspAudioMixer_ValidateAt(PspAudioMixerState* mixer);
#endif
""")
    data = data.replace(layout[0], "")
    data = data.replace('#include "src/psp/audio_mixer.h"', '#include "mixer_state.h"')
    data = data.replace("#define DMEM_BUF_SIZE (0x1B90) // 7056 B\n", "")
    data = data.replace("static PspAudioMixerState* sRspa = &sRspaStorage;\nstatic s32 sRspaIsolated;\n#define rspa (*sRspa)",
                        "#define rspa (*mixer)")
    if "static PspAudioMixerState* sRspa" in data:
        raise ValueError("global state selector remains in the source")
    data = data.replace("sizeof(rspa)", "sizeof(PspAudioMixerState)")
    data = data.replace("s32 PspAudioMixer_ValidateState(void) {",
                        "s32 PspAudioMixer_ValidateAt(PspAudioMixerState* mixer) {")
    for opcode in STATEFUL:
        name = f"a{opcode}Impl"
        linkage = "" if opcode in REPLAY else "static "
        data, matches = re.subn(rf"^void {name}\(",
                                f"{linkage}void {name}At(PspAudioMixerState* mixer, ",
                                data, flags=re.M)
        if not matches:
            raise ValueError(f"missing opcode definition {name}")
        data = data.replace(f"{name}(", f"{name}At(mixer, ")
    data = data.replace("PspAudioEnvelope_Mix(env,", "PspAudioEnvelope_MixAt(mixer, env,")
    start = data.index("s32 PspAudioMixer_ExecuteCommandList(const Acmd* commands")
    data = data[:start]
    signature = """static s32 psp_audio_mixer_execute_command_list(const Acmd* commands,
                                                s32 commandCount, PspAudioEnvelope* env)"""
    if data.count(signature) != 1:
        raise ValueError("missing quiet mixer entry")
    data = data.replace(signature, """__attribute__((noinline, noclone))
s32 PspAudioMixer_ExecuteAt(PspAudioMixerState* mixer, const Acmd* commands,
                            s32 commandCount, PspAudioEnvelope* env)""")
    data += """
s32 PspAudioMixer_ValidateState(void) {
    return PspAudioMixer_ValidateAt(&sRspaStorage);
}

s32 PspAudioMixer_ExecuteCommandList(const Acmd* commands, s32 commandCount) {
    return PspAudioMixer_ExecuteAt(&sRspaStorage, commands, commandCount, NULL);
}

s32 PspAudioMixer_ExecuteCommandListMe(const Acmd* commands, s32 commandCount, PspAudioEnvelope* env) {
    return PspAudioMixer_ExecuteAt(&sRspaStorage, commands, commandCount, env);
}

s32 PspAudioMixer_ExecuteCommandListState(void* state, const Acmd* commands, s32 commandCount) {
    if (state == NULL) return -1;
    return PspAudioMixer_ExecuteAt(state, commands, commandCount, NULL);
}
"""
    (out / "audio_mixer.c").write_text(data)


def prepare_worker(out, verify):
    worker = out / "audio_me.c"
    envelope = out / "audio_envelope.h"
    edit(envelope, "static void replay(PspAudioEnvelope* env,",
         "static void replay(PspAudioMixerState* mixer, PspAudioEnvelope* env,")
    edit(envelope, "replay(env, pcm);", "replay(mixer, env, pcm);")
    for opcode in REPLAY:
        edit(envelope, f"a{opcode}Impl(", f"a{opcode}ImplAt(mixer, ")
    edit(envelope, "int PspAudioEnvelope_Mix(PspAudioEnvelope* env,",
         "int PspAudioEnvelope_MixAt(PspAudioMixerState* mixer, PspAudioEnvelope* env,")
    edit(worker, '#include "audio_envelope.h"', """#include "mixer_state.h"
#include "audio_envelope.h"
#include "experiments/me-mixer/trial.h"
#include "experiments/me-mixer/worker.inc.c" """.rstrip())
    edit(worker, "__attribute__((noinline, aligned(4))) void meLibOnProcess(void) {",
         """static __attribute__((noinline, noclone)) void mixer_trial_worker(int qualified) {""")
    edit(worker, "    storage.count = 0;\n#endif\n    while (sMeState",
         """    storage.count = 0;
    MixerTrialLocal local __attribute__((aligned(64)));
    u32 address = (u32)(uintptr_t)&local;
    int localAvailable = qualified && address >= 0x803f0000 &&
                         address + sizeof(local) <= 0x80400000;
    if (localAvailable) {
        local.before[15] = 0x6ab63e95;
        local.after[0] = 0x9549c16a;
    }
    __asm__ volatile ("mtc0 $zero, $9\\nmtc0 %0, $11\\nsync\\nnop\\nnop\\nnop" :: "r"(~0u) : "memory");
#endif
    while (sMeState""")
    edit(worker, "            s32 commandCount = (s32) sMeCommandCount;",
         """            s32 commandCount = (s32) sMeCommandCount;
            u32 started = mixer_trial_ticks();
            u32 options = TRIAL_CONTROL;""")
    edit(worker, """            sMeResult = PspAudioMixer_ExecuteCommandListMe(commands, commandCount,
                PSP_AUDIO_ME_SHARED[10] ? NULL : envelope);""",
         """            MixerTrialLocal* arena = localAvailable && (options & MIXER_TRIAL_LOCAL) ? &local : NULL;
            sMeResult = mixer_trial_execute(arena, commands, commandCount, envelope, options);""")
    edit(worker, """            if ((sMeResult == 0) && !PspAudioMixer_ValidateState()) {
                sMeResult = -3;
            }
#if defined(PSP_LOG_ENABLED) && PSP_LOG_ENABLED""", """#if defined(PSP_LOG_ENABLED) && PSP_LOG_ENABLED""")
    edit(worker, """            meLibSync();
            sMeState = PSP_AUDIO_ME_IDLE;
            meLibSync();
            if (sMeCompletionEnabled) {
                meLibSendExternalSoftInterrupt();
            }
#if PSP_AUDIO_VME""",
         """            __asm__ volatile ("sync" ::: "memory");
            TRIAL_SERVICE = mixer_trial_ticks() - started;
            __asm__ volatile ("sync" ::: "memory");
            sMeState = PSP_AUDIO_ME_IDLE;
            meLibSync();
            if (sMeCompletionEnabled) {
                meLibSendExternalSoftInterrupt();
            }
#if PSP_AUDIO_VME""")
    edit(worker, "static int psp_audio_me_retire(int error) {", """__attribute__((noinline, aligned(4))) void meLibOnProcess(void) {
    u32 sp = mixer_trial_sp();
    mixer_trial_worker(hw(ME_CORE_KERNEL_ADDR | 0x18) == 0x279c637c &&
                       sp >= 0x803ffc00 && sp <= 0x80400000);
}

static int psp_audio_me_retire(int error) {""")
    edit(worker, "    PSP_AUDIO_ME_SHARED[10] = Pace_ActorOptions() & (1u << 26);",
         """    TRIAL_CONTROL = Pace_ActorOptions() & (MIXER_TRIAL_LOCAL | MIXER_TRIAL_AUDIT);""")
    edit(worker, "    sPending = 0;\n    PACE_EVENT(PACE_ME_WAIT_END, reason,",
         """    if (!sLastError) {
        PACE_EVENT(MIXER_TRIAL_JOB, TRIAL_ADDRESS, TRIAL_COPY, TRIAL_MIX, TRIAL_SERVICE, TRIAL_SP);
        if (TRIAL_CONTROL & MIXER_TRIAL_AUDIT) {
            PACE_EVENT(MIXER_TRIAL_DIGEST, TRIAL_HASHES[0], TRIAL_HASHES[1],
                       TRIAL_HASHES[2], TRIAL_HASHES[3], TRIAL_HASHES[4]);
        }
    }
    sPending = 0;
    PACE_EVENT(PACE_ME_WAIT_END, reason,""")
    if verify:
        edit(worker, '#include "experiments/me-mixer/worker.inc.c"',
             '#include "experiments/me-mixer/worker.inc.c"\n#include "experiments/me-mixer/verify.inc.c"')
        edit(worker, "            sMeResult = mixer_trial_execute(arena, commands, commandCount, envelope, options);",
             """            if (options & MIXER_TRIAL_AUDIT) {
                sMeResult = mixer_trial_verify(arena, commands, commandCount, envelope);
            } else {
                sMeResult = mixer_trial_execute(arena, commands, commandCount, envelope, options);
            }""")
        edit(worker, "    TRIAL_CONTROL = Pace_ActorOptions() & (MIXER_TRIAL_LOCAL | MIXER_TRIAL_AUDIT);",
             """    static u32 trialJobs;
    u32 options = Pace_ActorOptions();
    TRIAL_CONTROL = options & MIXER_TRIAL_LOCAL;
    if (gPaceActive && (options & MIXER_TRIAL_AUDIT) && (trialJobs++ & 7) == 0) {
        TRIAL_CONTROL |= MIXER_TRIAL_AUDIT;
    }""")
        edit(worker, """        if (TRIAL_CONTROL & MIXER_TRIAL_AUDIT) {
            PACE_EVENT(MIXER_TRIAL_DIGEST, TRIAL_HASHES[0], TRIAL_HASHES[1],
                       TRIAL_HASHES[2], TRIAL_HASHES[3], TRIAL_HASHES[4]);
        }
    }""",
             """    }
    if (TRIAL_CONTROL & MIXER_TRIAL_AUDIT) {
        PACE_EVENT(MIXER_TRIAL_DIGEST, TRIAL_HASHES[0], TRIAL_HASHES[1],
                   TRIAL_HASHES[2], TRIAL_HASHES[3], TRIAL_HASHES[4]);
    }""")


def prepare_transitions(out):
    trace = out / "trace.inc.c"
    trace.write_text(Path("experiments/frame-pacing/trace.inc.c").read_text())
    edit(out / "renderer_bridge.c", '"experiments/frame-pacing/trace.inc.c"', '"trace.inc.c"')
    edit(trace, '#include "src/psp/audio_mode.h"',
         '#include "src/psp/audio_mode.h"\n#include "experiments/me-mixer/trial.h"')
    edit(trace, "void Pace_Boundary(void) {", """static void mixer_trial_transitions(void) {
    static int lastRequest = -1;
    static int lastApplied = -1;
    PspAudioMode requested;
    PspAudioMode applied;

    if (!gPaceActive || sPaceMode != 'B' || !(sPaceOptions & MIXER_TRIAL_TRANSITIONS)) return;
    requested = gGameFrameCount < 660 || gGameFrameCount >= 760 ? PSP_AUDIO_ASYNC :
                gGameFrameCount < 710 ? PSP_AUDIO_OFF : PSP_AUDIO_SYNC;
    if (requested != lastRequest) {
        PspAudioMode_Request(requested);
        lastRequest = requested;
    }
    applied = PspAudioMode_GetActive();
    if (applied != lastApplied) {
        PACE_EVENT(MIXER_TRIAL_MODE, gGameFrameCount, requested, applied, PspAudioMe_IsActive(), 0);
        lastApplied = applied;
    }
}

void Pace_Boundary(void) {
    mixer_trial_transitions();""")


if __name__ == "__main__":
    build = Path(sys.argv[1])
    latency["prepare"](build)
    out = build / "actor-hooks"
    prepare_mixer(out)
    prepare_worker(out, "--verify" in sys.argv[2:])
    prepare_transitions(out)
