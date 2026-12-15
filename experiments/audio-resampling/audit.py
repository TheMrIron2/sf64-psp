"""Check the shipped function against the PSP qualification images after resolving linked addresses."""
from pathlib import Path
import re
import subprocess

out = Path('build/experiments/audio-resampling')


def instructions(build):
    path = out/'tree/build/experiments/audio-assets'/build if build != 'quiet' else out/build
    elf = path/'starfox64.psp.elf'
    label = 'aResampleImpl' if build == 'quiet' else 'fir_pair'
    text = subprocess.check_output(['psp-objdump', '-d', '--disassemble='+label, elf], text=True)
    (out/(build+'.s')).write_text(text)
    words = [int(x, 16) for x in re.findall(r'^\s*\w+:\s*([0-9a-f]{8})\s+', text, re.M)]
    symbols = subprocess.check_output(['psp-nm', elf], text=True)
    assert len(words) == 185, (build, len(words))
    for i, symbol in [(0,'sRspa'),(20,'resample_table'),(171,'resample_table')]:
        addr = int(re.search(r'^([0-9a-f]+) \w '+symbol+'$', symbols, re.M)[1], 16)
        lo = words[i+1] & 65535
        assert ((words[i] & 65535) << 16) + (lo if lo < 32768 else lo-65536) == addr
        words[i] &= 0xffff0000
        words[i+1] &= 0xffff0000
    return words


expected = instructions('verify')
for build in ('schedule','integrated','quiet'):
    assert instructions(build) == expected, build
    print(build, len(expected), 'instructions equivalent to verify')
