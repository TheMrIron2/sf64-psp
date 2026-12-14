"""Model signed high-half saturation on the existing width vectors."""
from pathlib import Path
import re

source = Path('src/psp/audio_me.c').read_text()
cases = source.split('sCases[PSP_AUDIO_VME_ADPCM_AUDIT_CASES] = {')[1].split('};')[0]
pairs = re.findall(r'\{\s*\{([^}]+)\},\s*\{([^}]+)\}', cases)
assert len(pairs) == 16


def clip(x):
    return min(32767, max(-32768, x))


def signed(x):
    return (x + (1 << 31)) % (1 << 32) - (1 << 31)


def vector(field):
    return map(int, field.split(','))


words, signs = [], []
for i, (a, b) in enumerate(pairs):
    wide = sum(x*y for x,y in zip(vector(a),vector(b),strict=True))
    split = (clip(wide >> 16) << 16) | (wide & 65535)
    if split != signed(wide):
        words.append(i)
        if clip(signed(wide)>>11) != clip(split>>11):
            signs.append(i)
        print(i, wide, signed(wide), split, clip(signed(wide)>>11), clip(split>>11))
    if i == 1:
        assert wide == 8782540802 and signed(wide) == 192606210 and split != signed(wide)

assert words == [1, 2, 3, 4, 12, 13, 15] and signs == [12, 13, 15]
print("Signed split rejected on seven low words and three clipping signs")
