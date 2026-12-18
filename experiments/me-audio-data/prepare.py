#!/usr/bin/env python3
"""Generate the audio data placement experiment from the resident mixer diagnostic."""

import argparse
from pathlib import Path
import runpy

RESIDENT = runpy.run_path("experiments/me-mixer/prepare_resident.py")
MIXER = RESIDENT["base"]
edit = RESIDENT["edit"]
SRC = "experiments/me-audio-data"


def prepare_census(out):
    pcm = out / "audio_pcm.c"
    pcm.write_text(Path("src/psp/audio_pcm.c").read_text())
    edit(pcm, "void PspAudioPcm_Init(void) {",
         f'#include "{SRC}/census.inc.c"\n\nvoid PspAudioPcm_Init(void) {{')
    edit(pcm, "        samples[i] = dst;", """        samples[i] = dst;
        audio_trial_record_pcm(i, pcm_bytes(e));""")
    me = out / "audio_me.c"
    edit(me, "#include <pspkernel.h>", f'#include <pspkernel.h>\n#include "{SRC}/trial.h"')
    edit(me, "    psp_audio_me_collect_ranges(commands, commandCount);",
         """    if (gPaceActive && (Pace_ActorOptions() & AUDIO_TRIAL_CENSUS)) {
        AudioTrial_CountPcm(commands, commandCount);
    }
    psp_audio_me_collect_ranges(commands, commandCount);""")
    trace = out / "trace.inc.c"
    edit(trace, '#include "experiments/me-mixer/resident.h"',
         f'#include "experiments/me-mixer/resident.h"\n#include "{SRC}/trial.h"')
    edit(trace, "    if (!sPaceSaved || sPaceMode != 'B' || phase == SAVED) return;",
         "    if (!sPaceSaved || (sPaceMode != 'B' && sPaceMode != 'Z') || phase == SAVED) return;")
    edit(trace, "        fclose(file);\n        phase = SAVED;",
         """        if (sPaceOptions & AUDIO_TRIAL_CENSUS) AudioTrial_SaveCensus();
        fclose(file);
        phase = SAVED;""")


def prepare_interpreter(out):
    header = out / "mixer_state.h"
    edit(header, '#include "src/psp/audio_mixer.h"', f'#include "src/psp/audio_mixer.h"\n#include "{SRC}/trial.h"')
    edit(header, "s32 count, PspAudioEnvelope* env);",
         "s32 count, PspAudioEnvelope* env, const AudioTrialMap* map);")
    mixer = out / "audio_mixer.c"
    edit(mixer, "s32 commandCount, PspAudioEnvelope* env) {\n#endif",
         "s32 commandCount, PspAudioEnvelope* env, const AudioTrialMap* map) {\n#endif")
    edit(mixer, "aLoadBufferImplAt(mixer, (const void*) w1, w0 & 0xFFFF, ((w0 >> 16) & 0xFF) << 4);",
         """{
                    u32 bytes = ((w0 >> 16) & 0xFF) << 4;
                    aLoadBufferImplAt(mixer, AudioTrial_Resolve(map, w1, bytes, 0), w0 & 0xFFFF, bytes);
                }""")
    edit(mixer, "aSaveBufferImplAt(mixer, w0 & 0xFFFF, (s16*) w1, ((w0 >> 16) & 0xFF) << 4);",
         """{
                    u32 bytes = ((w0 >> 16) & 0xFF) << 4;
                    aSaveBufferImplAt(mixer, w0 & 0xFFFF, AudioTrial_Resolve(map, w1, bytes, 1), bytes);
                }""")
    source = mixer.read_text()
    for before, after in (
        ("&sRspaStorage, commands, commandCount, NULL);", "&sRspaStorage, commands, commandCount, NULL, NULL);"),
        ("&sRspaStorage, commands, commandCount, env);", "&sRspaStorage, commands, commandCount, env, NULL);"),
        ("state, commands, commandCount, NULL);", "state, commands, commandCount, NULL, NULL);"),
    ):
        if source.count(before) != 1:
            raise ValueError(f"{mixer}: missing wrapper {before!r}")
        source = source.replace(before, after)
    mixer.write_text(source)
    worker = out / "worker.inc.c"
    edit(worker, "    PspAudioEnvelope* envelope, u32 options) {",
         "    PspAudioEnvelope* envelope, u32 options, const AudioTrialMap* map) {")
    edit(worker, "PspAudioMixer_ExecuteAt(state, commands, count, envelope);",
         "PspAudioMixer_ExecuteAt(state, commands, count, envelope, map);")


def prepare_data(out, verify):
    prepare_interpreter(out)
    worker = out / "audio_me.c"
    edit(worker, "#include <pspkernel.h>", "#include <pspkernel.h>\n#include <stdio.h>")
    if verify:
        edit(worker, '#include "experiments/me-mixer/resident_verify.inc.c"',
             f'#include "{SRC}/placement.inc.c"\n#include "{SRC}/verify.inc.c"')
    else:
        edit(worker, '#include "experiments/me-mixer/resident.inc.c"',
             f'#include "experiments/me-mixer/resident.inc.c"\n#include "{SRC}/placement.inc.c"')
    edit(worker, "static void psp_audio_me_invalidate_inputs_me(const Acmd* commands, s32 commandCount) {",
         "static int psp_audio_me_invalidate_inputs_me(const Acmd* commands, s32 commandCount, const AudioTrialMap* map) {")
    edit(worker, """            case A_LOADBUFF:
            case A_SAVEBUFF:
                psp_audio_me_invalidate_range_me((void*) (uintptr_t) w1,
                                                  psp_audio_me_command_dma_size(w0));
                break;""",
         """            case A_LOADBUFF:
            case A_SAVEBUFF: {
                u32 bytes = psp_audio_me_command_dma_size(w0);
                if (!map || !map->writable || AudioTrial_Resolve(map, w1, bytes, 1) == (void*)w1) {
                    if (AudioTrial_ReverbOverlap(map, w1, bytes)) return 0;
                    psp_audio_me_invalidate_range_me((void*)(uintptr_t)w1, bytes);
                }
                break;
            }""")
    edit(worker, """}

static void psp_audio_me_writeback_outputs_me(const Acmd* commands, s32 commandCount, int stateInDdr) {""",
         """    return 1;
}

static void psp_audio_me_writeback_outputs_me(const Acmd* commands, s32 commandCount, int stateInDdr) {""")
    edit(worker, "void psp_audio_me_writeback_outputs_me(const Acmd* commands, s32 commandCount, int stateInDdr) {",
         """void psp_audio_me_writeback_outputs_me(const Acmd* commands, s32 commandCount, int stateInDdr,
                                               const AudioTrialMap* map) {""")
    edit(worker, """            case A_SAVEBUFF:
                psp_audio_me_writeback_range_me((void*) (uintptr_t) w1,
                                                 psp_audio_me_command_dma_size(w0));
                break;""",
         """            case A_SAVEBUFF: {
                u32 bytes = psp_audio_me_command_dma_size(w0);
                if (AudioTrial_Resolve(map, w1, bytes, 1) == (void*)w1) {
                    psp_audio_me_writeback_range_me((void*)(uintptr_t)w1, bytes);
                }
                break;
            }""")
    edit(worker, "void mixer_trial_worker(int qualified) {", "void mixer_trial_worker(int qualified, AudioTrialArena* data) {")
    edit(worker, """    int localAvailable = qualified && address >= 0x803f0000 &&
                         address + sizeof(local) <= 0x80400000;""",
         """    int localAvailable = qualified && data && address >= 0x803d8000 &&
                         address + sizeof(local) <= (u32)(uintptr_t)data;""")
    edit(worker, "            u32 options = TRIAL_CONTROL;",
         """            u32 options = TRIAL_CONTROL;
            const AudioTrialMap* map = audio_data_acquire(data, options);""")
    edit(worker, "psp_audio_me_invalidate_inputs_me(commands, commandCount);",
         "if (!psp_audio_me_invalidate_inputs_me(commands, commandCount, map)) DATA.errors++;")
    edit(worker, "psp_audio_me_writeback_outputs_me(commands, commandCount, !resident);",
         "psp_audio_me_writeback_outputs_me(commands, commandCount, !resident, map);")
    old = (
        """            if (options & MIXER_TRIAL_AUDIT) {
                sMeResult = mixer_resident_verify(arena, commands, commandCount, envelope);
            } else {
                sMeResult = mixer_trial_execute(PspAudioMixer_GetStateAddress(), arena, commands,
                                               commandCount, envelope, options);
            }""" if verify else
        """            sMeResult = mixer_trial_execute(PspAudioMixer_GetStateAddress(), arena, commands, commandCount,
                                           envelope, options);"""
    )
    audit_branch = """
            } else if (options & MIXER_TRIAL_AUDIT) {
                sMeResult = audio_data_verify(arena, commands, commandCount, envelope, map);""" if verify else ""
    edit(worker, old, """            if (DATA.errors || (map && !audio_data_guards(data))) {
                sMeResult = -3;""" + audit_branch + """
            } else {
                sMeResult = mixer_trial_execute(PspAudioMixer_GetStateAddress(), arena, commands,
                                               commandCount, envelope, options, map);
            }""")
    edit(worker, "            mixer_resident_export(&local);",
         """            if (!audio_data_export(data)) psp_audio_me_exit(PSP_AUDIO_ME_FAULT);
            mixer_resident_export(&local);""")
    edit(worker, """__attribute__((noinline, aligned(4))) void meLibOnProcess(void) {
    u32 sp = mixer_trial_sp();
    mixer_trial_worker(hw(ME_CORE_KERNEL_ADDR | 0x18) == 0x279c637c &&
                       sp >= 0x803ffc00 && sp <= 0x80400000);
}""",
         """static __attribute__((noinline, noclone)) void audio_data_worker(void) {
    AudioTrialArena arena __attribute__((aligned(64)));
    int checked = audio_data_check_arena(&arena);
    mixer_trial_worker(1, checked ? &arena : NULL);
}

__attribute__((noinline, aligned(4))) void meLibOnProcess(void) {
    u32 sp = mixer_trial_sp();
    if (hw(ME_CORE_KERNEL_ADDR | 0x18) == 0x279c637c && sp >= 0x803ffc00 && sp <= 0x80400000) {
        audio_data_worker();
    } else {
        mixer_trial_worker(0, NULL);
    }
}""")
    edit(worker, "if (RESIDENT_STALE && (sWorker != ME_AVAILABLE || sMeState != PSP_AUDIO_ME_IDLE)) return 0;",
         "if ((RESIDENT_STALE || DATA.reverbStale) && (sWorker != ME_AVAILABLE || sMeState != PSP_AUDIO_ME_IDLE)) return 0;")
    edit(worker, "        if (RESIDENT_STALE && !mixer_resident_release()) return 0;",
         """        if ((RESIDENT_STALE || DATA.reverbStale) && !mixer_resident_release()) return 0;
        audio_data_release_cpu();""")
    marker = "    TRIAL_CONTROL = Pace_ActorOptions() & (MIXER_TRIAL_LOCAL | MIXER_TRIAL_RESIDENT);"
    if verify:
        marker = "    TRIAL_CONTROL = options & (MIXER_TRIAL_LOCAL | MIXER_TRIAL_RESIDENT);"
    edit(worker, marker, """    TRIAL_CONTROL = Pace_ActorOptions() & (MIXER_TRIAL_RESIDENT | AUDIO_TRIAL_PCM | AUDIO_TRIAL_REVERB);
    audio_data_prepare_cpu(TRIAL_CONTROL);""")
    heap = out / "audio_heap.c"
    heap.write_text(Path("src/audio/audio_heap.c").read_text())
    edit(heap, "            AudioHeap_Init();", "            if (!AudioTrial_BeforeHeapReset()) return false;\n            AudioHeap_Init();")
    heap.write_text(f'#include "{SRC}/trial.h"\n' + heap.read_text() + f'\n#include "{SRC}/reverb.inc.c"\n')
    trace = out / "trace.inc.c"
    edit(trace, "        if (sPaceOptions & AUDIO_TRIAL_CENSUS) AudioTrial_SaveCensus();",
         """        if (sPaceOptions & AUDIO_TRIAL_CENSUS) AudioTrial_SaveCensus();
        else AudioTrial_SaveData();""")


def prepare_controls(out):
    impl = out / "placement.inc.c"
    impl.write_text(Path(f"{SRC}/placement.inc.c").read_text())
    edit(impl, "    u32 auditedWrites;", "    u32 auditedWrites;\n    u32 immutableBase;\n    u32 immutableEnd;")
    edit(impl, "static int audio_data_fill_pcm(AudioTrialArena* arena) {",
         "static int audio_data_fill_pcm(AudioTrialArena* arena, u32 options) {")
    edit(impl, "        u32 first = (span.address - map->poolBase) >> AUDIO_TRIAL_PAGE_SHIFT;",
         """        if (options & AUDIO_TRIAL_LOOKUP) map->spans[map->count - 1].local = span.address;
        u32 first = (span.address - map->poolBase) >> AUDIO_TRIAL_PAGE_SHIFT;""")
    edit(impl, "if (!audio_data_fill_pcm(arena)) DATA.errors++;",
         "if (!audio_data_fill_pcm(arena, options)) DATA.errors++;")
    worker = out / "audio_me.c"
    edit(worker, f'#include "{SRC}/placement.inc.c"', '#include "placement.inc.c"')
    edit(worker, "static void psp_audio_me_collect_ranges(const Acmd* commands, s32 commandCount) {",
         """static void psp_audio_me_collect_ranges(const Acmd* commands, s32 commandCount,
                                       u32 immutableBase, u32 immutableEnd) {""")
    edit(worker, """            case A_LOADBUFF:
                psp_audio_me_record_input((void*) (uintptr_t) w1, psp_audio_me_command_dma_size(w0));
                break;""",
         """            case A_LOADBUFF: {
                u32 bytes = psp_audio_me_command_dma_size(w0);
                if (!AudioTrial_ImmutableSpan(immutableBase, immutableEnd, w1, bytes)) {
                    psp_audio_me_record_input((void*)(uintptr_t)w1, bytes);
                }
                break;
            }""")
    edit(worker, "static int psp_audio_me_invalidate_inputs_me(const Acmd* commands, s32 commandCount, const AudioTrialMap* map) {",
         """static int psp_audio_me_invalidate_inputs_me(const Acmd* commands, s32 commandCount,
                                                   const AudioTrialMap* map, u32 immutableBase, u32 immutableEnd) {""")
    edit(worker, """                if (!map || !map->writable || AudioTrial_Resolve(map, w1, bytes, 1) == (void*)w1) {""",
         """                if ((w0 >> 24) == A_LOADBUFF && AudioTrial_ImmutableSpan(immutableBase, immutableEnd, w1, bytes)) break;
                if (!map || !map->writable || AudioTrial_Resolve(map, w1, bytes, 1) == (void*)w1) {""")
    edit(worker, "if (!psp_audio_me_invalidate_inputs_me(commands, commandCount, map)) DATA.errors++;",
         """if (!psp_audio_me_invalidate_inputs_me(commands, commandCount, map,
                                                     DATA.immutableBase, DATA.immutableEnd)) DATA.errors++;""")
    edit(worker, "    psp_audio_me_collect_ranges(commands, commandCount);",
         """    unsigned immutableBase = 0, immutableEnd = 0;
    if (Pace_ActorOptions() & AUDIO_TRIAL_IMMUTABLE) {
        AudioTrial_PcmBounds(&immutableBase, &immutableEnd);
    }
    DATA.immutableBase = immutableBase;
    DATA.immutableEnd = immutableEnd;
    psp_audio_me_collect_ranges(commands, commandCount, immutableBase, immutableEnd);""")
    edit(worker, "Pace_ActorOptions() & (MIXER_TRIAL_RESIDENT | AUDIO_TRIAL_PCM | AUDIO_TRIAL_REVERB);",
         """Pace_ActorOptions() & (MIXER_TRIAL_RESIDENT | AUDIO_TRIAL_PCM | AUDIO_TRIAL_REVERB | AUDIO_TRIAL_LOOKUP);""")


def prepare(build, verify):
    MIXER["latency"]["prepare"](build)
    generated = build / "actor-hooks"
    MIXER["prepare_mixer"](generated)
    MIXER["prepare_worker"](generated, False)
    MIXER["prepare_transitions"](generated)
    RESIDENT["prepare_executor"](generated)
    RESIDENT["prepare_protocol"](generated, verify)
    RESIDENT["prepare_release"](generated)
    prepare_census(generated)
    return generated


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--verify", action="store_true")
    parser.add_argument("--placement", action="store_true")
    parser.add_argument("--controls", action="store_true")
    args = parser.parse_args()
    generated = prepare(args.build, args.verify)
    if args.placement or args.verify or args.controls:
        prepare_data(generated, args.verify)
    if args.controls:
        prepare_controls(generated)
