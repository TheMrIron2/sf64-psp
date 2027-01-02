"""Reproduce the PSP Go ME divider controls in an isolated Corneria tree."""

import argparse
from pathlib import Path
import runpy
import statistics
import struct


fixture = runpy.run_path(str(Path(__file__).with_name("prepare-corneria-me.py")))
replace = fixture["replace"]


def full_rate(text):
    start = "        PspAudioEnvelope* envelope = NULL;"
    text = replace(text, start, start + """
        u32 previousRatio = hw(0xbc200000);
        if (previousRatio == 0x00010002) {
            hw(0xbc200000) = 0x01ff01ff;
            meLibSync();
        }""")
    end = '    }\n    __asm__ volatile("sync" ::: "memory");\n    sMistCompleted = 1;'
    return replace(text, end, """        if (previousRatio == 0x00010002) {
            hw(0xbc200000) = previousRatio;
            meLibSync();
        }
""" + end)


def sample(text, mist, alternate):
    marker = "static u32 cme_count(void)"
    text = replace(text, marker, """
#define PROBE ((volatile u32*) ((uintptr_t) sCMeMailbox | 0x40000000u))
static unsigned trial;
static unsigned phaseTimes[5];

static void sample_me(void) {
    unsigned start = sceKernelGetSystemTimeLow();
    unsigned phase = 0;
    while (phase < 5) {
        unsigned next = PROBE[2];
        unsigned elapsed = sceKernelGetSystemTimeLow() - start;
        if (elapsed > 50000) {
            phaseTimes[4] = 50000;
            break;
        }
        while (phase < next && phase < 5) phaseTimes[phase++] = elapsed;
    }
}

""" + marker)
    text = replace(text, "sCMeVmeGroups = 0;", "sCMeVmeGroups = 0;\n        PROBE[2] = 1;")
    if alternate:
        text = replace(text, "        PROBE[2] = 1;", """        PROBE[2] = 1;
        PROBE[4] = hw(0xbc200000);
        PROBE[5] = hw(0xbc200004);
        PROBE[6] = hw(0xbc200008);""")
        call = "        psp_audio_me_mix(commands, commandCount, envelope);\n#if !PSP_AUDIO_PROFILE"
        text = replace(text, call, call.replace("envelope);", "PROBE[9] ? NULL : envelope);"))
    execute = "sMeResult = PspAudioMixer_ExecuteCommandListMe(commands, commandCount, envelope);"
    text = replace(text, execute, "PROBE[2] = 2;\n    " + execute + "\n    PROBE[2] = 3;")
    finish = "sCMeCycles = cme_count() - cmeStart;"
    text = replace(text, finish, r"""PROBE[2] = 4;
        if (PROBE[3]) {
            unsigned n = 120000;
            __asm__ volatile(".set push\n.set noreorder\n1: addiu %0, %0, -1\nbnez %0, 1b\nnop\n.set pop"
                             : "+r"(n) :: "memory");
        }
        PROBE[2] = 5;
        """ + finish)
    start = "    sPendingStart = sceKernelGetSystemTimeLow();"
    select = "    PROBE[9] = (trial >> 3) & 1;\n" if alternate else ""
    text = replace(text, start, """    trial++;
    PROBE[2] = 0;
    PROBE[3] = !(trial & 15);
""" + select + start)
    if mist:
        end = "        sceKernelSignalSema(sMistSubmitGate, 1);\n    }\n#else\n    meLibSync();\n#endif\n}"
    else:
        end = "    sMeState = PSP_AUDIO_ME_RUN;\n    meLibSync();\n}"
    text = replace(text, end, end[:-1] + "    if (!(trial & 15)) sample_me();\n}")
    record = "    CMe_RecordJob(sPendingCommandCount, sCMeCycles, sCMeVmeGroups,"
    return replace(text, record, """    if (!(trial & 15) && !sLastError) {
        CMe_RecordJob(phaseTimes[0], phaseTimes[1], phaseTimes[2], phaseTimes[3], phaseTimes[4]);
    } else """ + record.lstrip())


def prepare(root, mode):
    mist = mode != "legacy-phase"
    if root.resolve() == fixture["WORKSPACE"]:
        raise ValueError("use an isolated snapshot")
    if mode == "manual":
        path = root / "src/psp/audio_me.c"
        path.write_text(full_rate(path.read_text()))
        return
    fixture["prepare"](root, mist)
    directory = root / "fixture"
    path = directory / "audio_me.c"
    text = path.read_text()
    if mode != "mist-speed-full":
        capture = directory / "corneria-me.inc.c"
        capture.write_text(replace(capture.read_text(), "C_ME_TICK_LIMIT 6200", "C_ME_TICK_LIMIT 2000"))
        text = sample(text, mist, mode == "mist-clocks")
    pcm = (root / "src/psp/audio_pcm.c").read_text()
    pcm = replace(pcm, "sizeof(budgets) / sizeof(*budgets) - 1", "3")
    (directory / "audio_pcm.c").write_text(pcm)
    make = directory / "fixture.mk"
    rules = make.read_text().split("\n\n")
    rule, = [rule for rule in rules if "audio_output.o:" in rule]
    make.write_text(make.read_text() + "\n" + rule.replace("audio_output", "audio_pcm") + "\n")
    if mode in ("mist-speed", "mist-speed-full"):
        text = full_rate(text)
    path.write_text(text)


def report(path):
    data = path.read_bytes()
    header = struct.unpack_from("<16I", data)
    split = 64 + 20 * header[1]
    if (header[0] != 1 or len(data) != split + 24 * header[2] or
            header[3:13] != (0, 520, 2000, 2, 2, 1, 1, 0, 222, 111) or any(header[14:])):
        raise ValueError(f"{path} failed the phase capture checks")
    jobs = list(struct.iter_unpack("<5Ii", data[split:]))
    if any(row[-1] < 0 or row[-1] >= 50000 for row in jobs):
        raise ValueError("failed job or phase timeout")
    probes = [row[1:] for row in jobs if row[-1]]
    regular = [row for row in jobs if not row[-1]]
    if abs(len(jobs) - 16 * len(probes)) >= 16:
        raise ValueError("unexpected sampling interval")
    print(path, len(probes), "samples")
    for group in (regular, [r for r in regular if r[3]], [r for r in regular if not r[3]]):
        if group:
            print(len(group), "batches, mean commands and turnaround in us",
                  round(statistics.mean(r[1] for r in group), 2), round(statistics.mean(r[4] for r in group), 2))
    for index, name in enumerate(("first observation", "prepare", "mixer", "finish", "loop")):
        times = [r[index] - (r[index - 1] if index else 0) for r in probes]
        print(name, "mean and median us", round(statistics.mean(times), 2), statistics.median(times))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["legacy-phase", "mist-phase", "mist-clocks", "mist-speed",
                                        "mist-speed-full", "manual", "report"])
    parser.add_argument("path", type=Path)
    args = parser.parse_args()
    if args.mode == "report":
        report(args.path)
    else:
        prepare(args.path.resolve(), args.mode)
