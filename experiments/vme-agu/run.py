"""Issue one explicit address test or decode an archived response."""
import argparse
import itertools
from pathlib import Path
import struct
import time

root = Path("build/experiments/vme-agu/hostfs")
fields = "stage error before first last after prepare config execute extract guards missing".split()


metrics = ("stage error voice scalar total classify build upload pcm gain config dry wet add extract restore "
           "longest guards mismatches lane index expected actual status busy useful baseline").split()


def read(path):
    if path.stat().st_size == 1380:
        data = struct.unpack("<345I", path.read_bytes())
        row = dict(zip(metrics, data))
        print(path.name, row)
        if row["stage"] != 7 or row["error"] or row["guards"] or row["mismatches"]:
            raise SystemExit("Stopped on envelope failure")
        return
    data = struct.unpack("<316I", path.read_bytes())
    status = dict(zip(fields, data))
    for k in fields[2:6]:
        status[k] = hex(status[k])
    print(path, status)
    ctx = data[12:118]
    print("ctx", " ".join(f"{i}={v:08x}" for i, v in enumerate(ctx) if v))
    values = [v if v < 2**31 else v - 2**32 for v in data[118:294]]
    print("runs", " ".join(f"{v}x{len(list(g))}" for v, g in itertools.groupby(values))[:145])
    if status["error"] or status["stage"] != 5 or status["guards"] or status["missing"]:
        raise SystemExit("Stopped on hardware fault or guard failure")
    q = struct.unpack("<12I", path.with_suffix(".in").read_bytes())
    def gain(j):
        return [j, -32768+j//2 if j % 2 else 32767-j//2,
                (65530+17321*j) % 65536, (3-12001*j) % 65536][q[6]]
    assert list(data[294:]) == [gain(i) & 0xffffffff for i in range(22)]
    linear = q[1:6] == (4, 1, 0, 0, 0)
    expected = list(range(176)) if linear else [gain(i//8) for i in range(176)]
    if q[11] in (1, 3):
        expected = [i%22*8 + i//22 + 1 for i in range(176)]
    elif q[11] == 0 and not linear:
        expected = [gain(i%22) for i in range(176)]
    print("differences", sum(a != b for a, b in zip(values, expected)))
    if values != expected:
        raise SystemExit(2)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--read", type=Path)
    parser.add_argument("--envelope", action="store_true")
    env = dict(voices=1, length=176, flags=0, dma=0, seed=1, overlap=0, order=0)
    addr = dict(mode=2, step=1, inner=1, period=21, format=0x20000, vector=0,
                     src=32, dst=256, delay=6, count=175, bank=0)
    for k,v in (env | addr).items():
        parser.add_argument("--" + k, type=lambda s: int(s, 0), default=v)
    args = vars(parser.parse_args())
    archive = args.pop("read")
    if archive:
        return read(archive)
    table, fw, cpu, bus, nonce, req, size = struct.unpack("<7I", (root/"ready.bin").read_bytes())
    envelope = args.pop("envelope")
    stage = 7 if envelope else 5
    if (req, size) != ((32, 1380) if envelope else (48, 1264)):
        raise SystemExit("Wrong PRX or stale session")
    values = [args[k] for k in (env if envelope else addr)]
    if (table, cpu, bus) != (2, 333, 166):
        raise SystemExit("Unexpected core or clocks")
    for n in range(1, 33):
        path = root/f"{nonce:08x}-{n:02d}.in"
        out = path.with_suffix(".out")
        if not path.exists():
            break
        if not out.exists() or struct.unpack("<2I", out.read_bytes()[:8]) != (stage, 0):
            raise SystemExit("No further issues after failure or missing response")
    else:
        raise SystemExit("Session limit")
    tmp = path.with_suffix(".tmp")
    with tmp.open("xb") as f:
        f.write(struct.pack("<I" + "I"*len(values), n, *values))
    tmp.rename(path)
    for _ in range(100):
        time.sleep(0.05)
        if out.exists() and out.stat().st_size == size:
            return read(out)
    raise SystemExit("Timed out. Preserve the session and reset")


if __name__ == "__main__":
    main()
