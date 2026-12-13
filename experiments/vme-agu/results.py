"""Validate the live trial and make an ordinary frame-pacing report copy."""
from collections import Counter
import math
from pathlib import Path
from statistics import median, mean
import struct
import sys


def report(folder):
    meta = dict(line.split("=", 1) for line in (folder / "frame-pacing.done").read_text().splitlines())
    rows = list(struct.iter_unpack("<7I", (folder / "frame-pacing.bin").read_bytes()))
    assert int(meta["rows"]) == len(rows) and int(meta["dropped"]) == 0
    assert [int(meta[k]) for k in ("cpu_mhz","quality","audio_start","audio_end","me_start","me_end")] == [333,1,2,2,1,1]
    groups = {k: [r[2:] for r in rows if r[1] == k] for k in (31,32,34,39,40)}
    jobs, detail, output, trials, active = groups.values()
    assert len(trials) == len(active) == len(jobs) == len(detail)
    assert all(a[1] == d[3] for a,d in zip(active, detail))
    scale = median(((b[1]-a[1]) & 0xffffffff)/((b[0]-a[0]) & 0xffffffff) for a,b in zip(jobs,jobs[1:]))
    print(folder, "ticks/us", scale, "jobs", len(jobs), "output", len(output), "errors", Counter(r[1] for r in trials))
    assert output and abs(len(output)-len(jobs)) <= 4 and all(r[1] > 1 and r[2] == output[0][2] and not any(r[3:]) for r in output)
    print("empty counter at entry and exit",output[0][2],output[-1][2])
    qualification = [r[2:] for r in rows if r[1] == 42]
    if qualification:
        print("checked jobs, groups, voices, max hold, fault", qualification[-1])
        assert len(qualification) == len(jobs) and not any(q[4] for q in qualification)
    notes = [r[2:] for r in rows if r[1] == 41]
    if notes:
        for i, player in enumerate(("music", "fanfare", "sfx", "voice")):
            print(player, "nonzero/total", sum(r[i] & 65535 for r in notes), sum(r[i] >> 16 for r in notes))
        print("player gains x1024", Counter((r[4] >> 16, r[4] & 65535) for r in notes).most_common(3))
    for arm in (0,1,2):
        subset = [(sum(j[2:])/scale,d[2],r[2],r[3],r[4],a[0])
                  for j,d,r,a in zip(jobs,detail,trials,active) if r[0] == arm]
        if not subset:
            continue
        us, cmds, batches, voices, longest, nonzero = zip(*subset)
        timing = sorted(us)
        hold = max(a[2] for r,a in zip(trials, active) if r[0] == arm)
        gaps = []
        start = None
        for t, event, *_ in rows:
            if event == 25:
                start = t
            elif event == 26 and start is not None:
                gaps.append((start, t))
                start = None
        period = min(r[4]*1e6/r[5] for r in rows if r[1] == 29)
        margins = []
        for left, right, trial in zip(jobs, jobs[1:], trials):
            if trial[0] != arm:
                continue
            dt = (right[0]-left[0]) & 0xffffffff
            waits = [(b-a) & 0xffffffff for a,b in gaps
                     if (a-left[0]) & 0xffffffff <= dt and (b-left[0]) & 0xffffffff <= dt]
            if len(waits) == 1:
                margins.append(period-dt+waits[0])
        print("cycles", len(margins), "min margin us", min(margins, default=None))
        print(["scalar","timed","shadow"][arm], len(us), "groups",sum(batches),"voices",sum(voices),
              "active",sum(nonzero), "max busy",max(longest),"max hold",hold,"commands",round(mean(cmds),2),
              "us", [round(v,2) for v in [mean(us),timing[math.ceil(.95*len(us))-1],
                                           timing[math.ceil(.99*len(us))-1],max(us)]])
    if any(r[1] for r in trials) or (any(r[0] for r in trials) and not any(r[3] for r in trials)):
        print("first failures",[(i,r) for i,r in enumerate(trials) if r[1]][:3])
        raise SystemExit("Hardware trial invalid")
    cleaned = Path("build/experiments/vme-agu/reports")/folder.parent.name/folder.name
    cleaned.mkdir(parents=True, exist_ok=True)
    keep = [r for r in rows if r[1] < 39]
    meta["rows"] = len(keep)
    (cleaned/"frame-pacing.bin").write_bytes(b"".join(struct.pack("<7I", *r) for r in keep))
    (cleaned/"frame-pacing.done").write_text("".join(f"{k}={v}\n" for k,v in meta.items()))


if __name__ == "__main__":
    for name in sys.argv[1:]:
        report(Path(name))
