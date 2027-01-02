"""Compare a fixed 1 ms MIST wait with a command count based first check."""

import argparse
from pathlib import Path
import runpy

poll = runpy.run_path(str(Path(__file__).with_name("me-poll.py")))
replace = poll["replace"]


def prepare(root, manual):
    root = root.resolve()
    poll["prepare"](root, True, manual, False)
    path = root / ("src/psp/audio_me.c" if manual else "fixture/audio_me.c")
    source = path.read_text()
    timeout = "        if ((sceKernelGetSystemTimeLow() - sPendingStart) >= PSP_AUDIO_ME_TIMEOUT_US) {"
    source = replace(source, """        if (psp_audio_mist_finished()) {
            break;
        }
""" + timeout, """        if (psp_audio_mist_finished()) {
            break;
        }
        u32 elapsed = sceKernelGetSystemTimeLow() - sPendingStart;
        if (elapsed >= PSP_AUDIO_ME_TIMEOUT_US) {""")
    delay = "1000" if manual else "sCMeProbe[3] ? 1000 : PSP_AUDIO_ME_POLL_US"
    target = "sPendingCommandCount < 1000 ? sPendingCommandCount * 10 : 10000"
    if not manual:
        target = f"sCMeProbe[3] ? ({target}) : 0"
    wait = f"""        u32 firstCheck = {target};
        sceKernelDelayThread(firstCheck > elapsed + 1000 ? firstCheck - elapsed : 1000);"""
    path.write_text(replace(source, f"        sceKernelDelayThread({delay});", wait))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest="mode", required=True)
    for mode in ("prepare", "manual"):
        modes.add_parser(mode).add_argument("root", type=Path)
    report = modes.add_parser("report")
    report.add_argument("fixed", type=Path)
    report.add_argument("adaptive", type=Path)
    args = parser.parse_args()
    if args.mode == "report":
        fixed, a = poll["measure"](args.fixed, stock=True)
        adaptive, b = poll["measure"](args.adaptive, stock=True, slow=True)
        if a != b:
            raise ValueError("unmatched PRX, settings or PCM pool")
        print("Distributions show median / p95 / p99 / maximum.\n")
        print("| Measure | Fixed 1 ms | Adaptive first check |")
        print("| --- | ---: | ---: |")
        for key in fixed:
            print(f"| {key} | {fixed[key]} | {adaptive[key]} |")
    else:
        prepare(args.root, args.mode == "manual")
