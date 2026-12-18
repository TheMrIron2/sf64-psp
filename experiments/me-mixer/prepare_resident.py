#!/usr/bin/env python3
"""Add persistent placement and a bounded ownership protocol to the mixer diagnostic."""

import argparse
from pathlib import Path
import runpy

base = runpy.run_path("experiments/me-mixer/prepare.py")
edit = base["edit"]


def prepare_executor(out):
    worker = out / "worker.inc.c"
    worker.write_text(Path("experiments/me-mixer/worker.inc.c").read_text())
    edit(worker, "    MixerTrialLocal* local, const Acmd* commands, s32 count, PspAudioEnvelope* envelope, u32 options) {\n"
         "    PspAudioMixerState* shared = PspAudioMixer_GetStateAddress();",
         "    PspAudioMixerState* shared, MixerTrialLocal* local, const Acmd* commands, s32 count,\n"
         "    PspAudioEnvelope* envelope, u32 options) {")
    edit(worker, """        started = mixer_trial_ticks();
        mixer_trial_copy(state, shared);
        copy = mixer_trial_ticks() - started;""",
         """        if (!(options & MIXER_TRIAL_RESIDENT)) {
            started = mixer_trial_ticks();
            mixer_trial_copy(state, shared);
            copy = mixer_trial_ticks() - started;
        }""")
    edit(worker, """        } else {
            started = mixer_trial_ticks();
            mixer_trial_copy(shared, state);""",
         """        } else if (!(options & MIXER_TRIAL_RESIDENT)) {
            started = mixer_trial_ticks();
            mixer_trial_copy(shared, state);""")


def prepare_protocol(out, verify):
    path = out / "audio_me.c"
    edit(path, "    PSP_AUDIO_ME_FAULT,", "    PSP_AUDIO_ME_FAULT,\n    PSP_AUDIO_ME_EXPORT,")
    edit(path, '#include "experiments/me-mixer/worker.inc.c"',
         '#include "experiments/me-mixer/resident.h"\n#include "worker.inc.c"\n'
         '#include "experiments/me-mixer/resident.inc.c"')
    edit(path, "static void psp_audio_me_writeback_outputs_me(const Acmd* commands, s32 commandCount) {",
         "static void psp_audio_me_writeback_outputs_me(const Acmd* commands, s32 commandCount, int stateInDdr) {")
    edit(path, "    psp_audio_me_writeback_range_me(PspAudioMixer_GetStateAddress(), PspAudioMixer_GetStateSize());",
         """    if (stateInDdr) {
        psp_audio_me_writeback_range_me(PspAudioMixer_GetStateAddress(), PspAudioMixer_GetStateSize());
    }""")
    edit(path, "            psp_audio_me_writeback_outputs_me(commands, commandCount);",
         "            psp_audio_me_writeback_outputs_me(commands, commandCount, !resident);")
    edit(path, """            MixerTrialLocal* arena = localAvailable && (options & MIXER_TRIAL_LOCAL) ? &local : NULL;
            sMeResult = mixer_trial_execute(arena, commands, commandCount, envelope, options);""",
         """            int resident = localAvailable && (options & MIXER_TRIAL_RESIDENT);
            MixerTrialLocal* arena = localAvailable && (options & (MIXER_TRIAL_LOCAL | MIXER_TRIAL_RESIDENT))
                                       ? &local : NULL;
            u32 importTicks = 0;
            if (resident && !RESIDENT_STALE) importTicks = mixer_resident_import(&local);
            sMeResult = mixer_trial_execute(PspAudioMixer_GetStateAddress(), arena, commands, commandCount,
                                           envelope, options);
            if (importTicks) TRIAL_COPY += importTicks;""")
    edit(path, "#if PSP_AUDIO_VME\n        } else if (sMeState == PSP_AUDIO_ME_VME_SMOKE) {",
         """        } else if (sMeState == PSP_AUDIO_ME_EXPORT) {
            mixer_resident_export(&local);
#if PSP_AUDIO_VME
        } else if (sMeState == PSP_AUDIO_ME_VME_SMOKE) {""")
    edit(path, "// The audio scheduler transfers mixer ownership after pending ME work completes",
         """static int mixer_resident_release(void) {
    u32 start = sceKernelGetSystemTimeLow();
    u32 ticket = RESIDENT_REQUEST + 1;
    RESIDENT_REQUEST = ticket;
    mixer_resident_sync();
    sMeState = PSP_AUDIO_ME_EXPORT;
    mixer_resident_sync();
    while (!sMeExit && sMeState == PSP_AUDIO_ME_EXPORT &&
           sceKernelGetSystemTimeLow() - start < PSP_AUDIO_ME_TIMEOUT_US) {
        sceKernelDelayThread(PSP_AUDIO_ME_POLL_US);
    }
    mixer_resident_sync();
    if (sMeExit || sMeState != PSP_AUDIO_ME_IDLE || sMeResult || RESIDENT_ACK != ticket || RESIDENT_STALE) {
        sLastError = psp_audio_me_retire(-3);
        return 0;
    }
    return 1;
}

// The audio scheduler transfers mixer ownership after pending ME work completes""")
    edit(path, "    if (sWorker != ME_AVAILABLE) enabled = 0;\n    if (enabled && !sMixerOnMe) {",
         """    if (RESIDENT_STALE && (sWorker != ME_AVAILABLE || sMeState != PSP_AUDIO_ME_IDLE)) return 0;
    if (sWorker != ME_AVAILABLE) enabled = 0;
    if (enabled && !sMixerOnMe) {""")
    edit(path, """    } else if (!enabled && sMixerOnMe) {
        psp_audio_me_invalidate_range_cpu""",
         """    } else if (!enabled && sMixerOnMe) {
        if (RESIDENT_STALE && !mixer_resident_release()) return 0;
        psp_audio_me_invalidate_range_cpu""")
    edit(path, "    TRIAL_CONTROL = Pace_ActorOptions() & (MIXER_TRIAL_LOCAL | MIXER_TRIAL_AUDIT);",
         "    TRIAL_CONTROL = Pace_ActorOptions() & (MIXER_TRIAL_LOCAL | MIXER_TRIAL_RESIDENT);")
    if verify:
        audited = out / "verify.inc.c"
        audited.write_text(Path("experiments/me-mixer/verify.inc.c").read_text().split(
            "static __attribute__((noinline, noclone)) s32 mixer_trial_verify(", 1)[0])
        boundary = out / "resident.inc.c"
        boundary.write_text(Path("experiments/me-mixer/resident.inc.c").read_text())
        edit(boundary, "    if (!mixer_resident_guards(arena) || !PspAudioMixer_ValidateAt(&arena->state)) {",
             "    if (RESIDENT_SHARED[7] || !mixer_resident_guards(arena) || !PspAudioMixer_ValidateAt(&arena->state)) {")
        edit(path, '#include "experiments/me-mixer/resident.inc.c"',
             '#include "resident.inc.c"\n#include "verify.inc.c"\n'
             '#include "experiments/me-mixer/resident_verify.inc.c"')
        edit(path, "    RESIDENT_REQUEST = ticket;",
             """    RESIDENT_SHARED[7] = (Pace_ActorOptions() & MIXER_TRIAL_REJECT_EXPORT) != 0;
    RESIDENT_REQUEST = ticket;""")
        edit(path, """            sMeResult = mixer_trial_execute(PspAudioMixer_GetStateAddress(), arena, commands, commandCount,
                                           envelope, options);""",
             """            if (options & MIXER_TRIAL_AUDIT) {
                sMeResult = mixer_resident_verify(arena, commands, commandCount, envelope);
            } else {
                sMeResult = mixer_trial_execute(PspAudioMixer_GetStateAddress(), arena, commands,
                                               commandCount, envelope, options);
            }""")
        edit(path, "    TRIAL_CONTROL = Pace_ActorOptions() & (MIXER_TRIAL_LOCAL | MIXER_TRIAL_RESIDENT);",
             """    static u32 trialJobs;
    unsigned options = Pace_ActorOptions();
    TRIAL_CONTROL = options & (MIXER_TRIAL_LOCAL | MIXER_TRIAL_RESIDENT);
    if (gPaceActive && (options & MIXER_TRIAL_AUDIT) && (trialJobs++ & 7) == 0) {
        TRIAL_CONTROL |= MIXER_TRIAL_AUDIT;
    }""")
        edit(path, """        if (TRIAL_CONTROL & MIXER_TRIAL_AUDIT) {
            PACE_EVENT(MIXER_TRIAL_DIGEST, TRIAL_HASHES[0], TRIAL_HASHES[1],
                       TRIAL_HASHES[2], TRIAL_HASHES[3], TRIAL_HASHES[4]);
        }
    }""",
             """    }
    if (TRIAL_CONTROL & MIXER_TRIAL_AUDIT) {
        PACE_EVENT(MIXER_TRIAL_DIGEST, TRIAL_HASHES[0], TRIAL_HASHES[1],
                   TRIAL_HASHES[2], TRIAL_HASHES[3], TRIAL_HASHES[4]);
    }""")


def prepare_release(out):
    trace = out / "trace.inc.c"
    edit(trace, '#include "experiments/me-mixer/trial.h"',
         '#include "experiments/me-mixer/trial.h"\n#include "experiments/me-mixer/resident.h"')
    edit(trace, "void Pace_Boundary(void) {\n    mixer_trial_transitions();",
         """static void mixer_trial_end(void) {
    enum { WAITING, RELEASING, SAVED };
    static int phase;
    static unsigned begin;
    unsigned stats[7];

    if (!sPaceSaved || sPaceMode != 'B' || phase == SAVED) return;
    if (phase == WAITING) {
        begin = sceKernelGetSystemTimeLow();
        PspAudioMode_Request(PSP_AUDIO_SYNC);
        phase = RELEASING;
        return;
    }
    if (PspAudioMode_GetActive() != PSP_AUDIO_SYNC && sceKernelGetSystemTimeLow() - begin < 2000000) return;
    MixerResident_Stats(stats);
    FILE* file = fopen("host0:/mixer-resident.done", "w");
    if (file != NULL) {
        fprintf(file, "stale=%u\\nimports=%u\\nexports=%u\\nrequests=%u\\nacks=%u\\n"
                      "import_ticks=%u\\nexport_ticks=%u\\nmode=%d\\nerror=%d\\n",
                stats[0], stats[1], stats[2], stats[3], stats[4], stats[5], stats[6],
                PspAudioMode_GetActive(), PspAudioMe_GetLastError());
        fprintf(file, "complete=1\\n");
        fclose(file);
        phase = SAVED;
    }
}

void Pace_Boundary(void) {
    mixer_trial_end();
    mixer_trial_transitions();""")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--verify", action="store_true")
    args = parser.parse_args()
    base["latency"]["prepare"](args.build)
    generated = args.build / "actor-hooks"
    base["prepare_mixer"](generated)
    base["prepare_worker"](generated, False)
    base["prepare_transitions"](generated)
    prepare_executor(generated)
    prepare_protocol(generated, args.verify)
    prepare_release(generated)
