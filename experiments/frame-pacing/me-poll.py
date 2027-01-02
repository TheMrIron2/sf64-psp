"""Test MIST completion polling with one Corneria PRX per ME clock setting."""

import argparse
from collections import namedtuple
from hashlib import sha256
from pathlib import Path
import runpy
import struct

clock = runpy.run_path(str(Path(__file__).with_name("me-clock.py")))
report = runpy.run_path(str(Path(__file__).with_name("report-corneria-me.py")))
fixture = clock["fixture"]
replace = fixture["replace"]
Control = namedtuple("Control", "binary pool settings used tier")
WAIT = """        sceKernelDelayThread(PSP_AUDIO_ME_POLL_US);
    }
    sMeState = PSP_AUDIO_ME_IDLE;"""


def half_rate(text):
    start = "        u32 cmeStart = cme_count();"
    text = replace(text, start, """        volatile u32* ratios = (volatile u32*) ((uintptr_t) sCMeMailbox | 0x40000000u);
        u32 savedRatio = hw(0xbc200000);
        if (savedRatio == 0x01ff01ff) {
            hw(0xbc200000) = 0x00010002;
            meLibSync();
        }
        ratios[2] = savedRatio;
        ratios[3] = hw(0xbc200000);
""" + start)
    finish = "        sCMeCycles = cme_count() - cmeStart;"
    text = replace(text, finish, finish + """
        if (savedRatio == 0x01ff01ff) {
            hw(0xbc200000) = savedRatio;
            meLibSync();
        }
        ratios[4] = hw(0xbc200000);""")
    record = "    CMe_RecordJob(sPendingCommandCount, sCMeCycles, sCMeVmeGroups,"
    return replace(text, record, """    {
        volatile u32* ratios = (volatile u32*) ((uintptr_t) sCMeMailbox | 0x40000000u);
        if (!sCMeProbe[5]) sCMeProbe[5] = ratios[2];
        sCMeProbe[6] = ratios[3];
        if (sCMeProbe[5] != ratios[2] || ratios[3] != 0x00010002 || ratios[4] != ratios[2]) sCMeProbe[7]++;
    }
""" + record)


def prepare(root, stock, manual, half):
    root = root.resolve()
    if root == fixture["WORKSPACE"]:
        raise ValueError("use an isolated snapshot")
    if manual:
        path = root / "src/psp/audio_me.c"
        text = path.read_text()
        if not stock:
            text = clock["full_rate"](text)
        path.write_text(replace(text, WAIT, WAIT.replace("PSP_AUDIO_ME_POLL_US", "1000")))
        return
    fixture["prepare"](root, True)
    generated = root / "fixture"
    path = generated / "corneria-me.inc.c"
    start = "void CMe_Prepare(void) {"
    text = replace(path.read_text(), start, start + "\n    int fd;")
    check = "    if (!sCMeFrames || !sCMeJobs) sCMeDone = 1;"
    path.write_text(replace(text, check, check + """
    fd = sceIoOpen("host0:/cm-backoff", 0x0001, 0);
    if (fd >= 0) {
        sCMeProbe[3] = 1;
        sceIoClose(fd);
    }"""))

    path = generated / "audio_me.c"
    text = path.read_text()
    if half:
        text = half_rate(text)
    elif not stock:
        text = clock["full_rate"](text)
    marker = "static u32 cme_count(void)"
    text = replace(text, marker, "static u32 polls;\n" + marker)
    start = "    sPendingStart = sceKernelGetSystemTimeLow();"
    text = replace(text, start, "    polls = 0;\n" + start)
    text = replace(text, "    CMe_RecordJob(sPendingCommandCount, sCMeCycles, sCMeVmeGroups,",
                   "    CMe_RecordJob(sPendingCommandCount, polls, sCMeVmeGroups,")
    path.write_text(replace(text, WAIT, """        ++polls;
        sceKernelDelayThread(sCMeProbe[3] ? 1000 : PSP_AUDIO_ME_POLL_US);
    }
    sMeState = PSP_AUDIO_ME_IDLE;"""))

    if stock:
        path = generated / "audio_pcm.c"
        marker = "sCMeProbe[2] = tier;"
        path.write_text(replace(path.read_text(), marker, marker + "\n        sCMeProbe[4] = 1;"))


def measure(directory, *, slow=False, stock=False, legacy=False, half=False, zero=False):
    probe = struct.unpack("<8I", (directory / "cm-probe.bin").read_bytes())
    pool, used, tier, backoff, firmware, saved, active, changes = probe
    frames, jobs, output, window = report["capture"](directory / "cm-profile.bin")
    if zero:
        if saved or active or changes < len(jobs):
            raise ValueError(f"{directory}: expected a zero divider readback")
    elif half:
        if not saved or active != 0x00010002 or changes:
            raise ValueError(f"{directory}: unexpected ME ratio or failed restore")
    elif saved or active or changes:
        raise ValueError(f"{directory}: unexpected divider probe")
    if (backoff, firmware) != (slow, stock) or not used or not tier or window != (520, 6200):
        raise ValueError(f"{directory}: unexpected delay, missing PCM pool or incomplete flight")
    metrics = report["summarize"](frames, jobs, output, window, cycles=False)
    metrics["PCM base / bytes / tier mask"] = f"{pool:#010x} / {used} / {tier}"
    metrics["ME divider before / during mix"] = (
        f"{saved:#010x} / {active:#010x}" if half or zero else "Unmeasured"
    )
    waits = sum(job[2] for job in jobs)
    metrics["Delay calls / mean per batch"] = "N/A" if legacy else f"{waits} / {waits / len(jobs):.2f}"
    edges = (520, 1500, 2500, 3500, 4500, 5500, 6200)
    for start, end in zip(edges, edges[1:]):
        times = [t + d for tick, _, t, d, shown in frames if shown and start <= tick < end]
        seconds = ((times[-1] - times[0]) & report["MASK"]) / 1e6
        metrics[f"Presentations/s at ticks {start}–{end - 1}"] = f"{(len(times) - 1) / seconds:.3f}"
    binary = sha256((directory / "starfox64.psp.prx").read_bytes()).digest()
    return metrics, Control(binary, pool, (directory / "sf64-settings.cfg").read_bytes(), used, tier)


def pair(paths, label, reference=None, **options):
    normal, control = measure(paths[0], **options)
    slow, trial = measure(paths[1], slow=True, **options)
    if control != trial:
        raise ValueError(f"{label}: unmatched PRX, settings or PCM pool")
    if reference and (control.settings != reference.settings or
                      control.used != reference.used or control.tier != reference.tier):
        raise ValueError(f"{label}: unmatched settings or PCM tier")
    return {f"{label}, 100 µs": normal, f"{label}, 1000 µs": slow}, control


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest="mode", required=True)
    generate = modes.add_parser("prepare")
    generate.add_argument("root", type=Path)
    generate.add_argument("--stock", action="store_true", help="keep the firmware ME divider")
    generate.add_argument("--manual", action="store_true", help="apply the 1 ms wait to a fresh unprofiled snapshot")
    generate.add_argument("--half", action="store_true", help="measure 1:2 during mixing and check restoration")
    compare = modes.add_parser("report")
    compare.add_argument("normal", type=Path)
    compare.add_argument("slow", type=Path)
    compare.add_argument("--stock", nargs=2, type=Path, metavar=("NORMAL", "SLOW"))
    compare.add_argument("--legacy", type=Path)
    compare.add_argument("--half", nargs=2, type=Path, metavar=("NORMAL", "SLOW"))
    compare.add_argument("--zero", nargs=2, type=Path, metavar=("NORMAL", "SLOW"),
                         help="report a rejected divider check separately when both initial readings were zero")
    args = parser.parse_args()
    if args.mode == "prepare":
        if args.half and (args.manual or args.stock):
            parser.error("--half requires a separate profiled build")
        prepare(args.root, args.stock, args.manual, args.half)
        return
    full, control = pair((args.normal, args.slow), "1:1 override")
    columns = {}
    if args.legacy:
        legacy, previous = measure(args.legacy, legacy=True)
        if control.settings != previous.settings:
            raise ValueError("unmatched legacy settings")
        columns["Pre-MIST"] = legacy
    if args.stock:
        stock, _ = pair(args.stock, "Firmware", control, stock=True)
        columns.update(stock)
    if args.half:
        half, _ = pair(args.half, "1:2", control, half=True)
        columns.update(half)
    if args.zero:
        zero, _ = pair(args.zero, "Zero readback", control, zero=True)
        columns.update(zero)
    columns.update(full)
    print("Distributions show median / p95 / p99 / max.\n")
    print("| Measure | " + " | ".join(columns) + " |")
    print("| --- |" + " ---: |" * len(columns))
    for key in next(iter(full.values())):
        print(f"| {key} | " + " | ".join(values[key] for values in columns.values()) + " |")


if __name__ == "__main__":
    main()
