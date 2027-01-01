"""Bake the immutable US radio glyphs into a swizzled GE texture."""
import re
import struct
from pathlib import Path

ROOT = Path('src/assets/ast_radio')
WIDTH, HEIGHT = 256, 128


def bake():
    source = (ROOT/'ast_radio.c').read_text().split('gTextCharTextures[][104] = {', 1)[1].split('};', 1)[0]
    filenames = re.findall(r'#include "src/assets/ast_radio/(.+\.ci4\.inc\.c)"', source)
    groups = [[int(n, 16) for n in re.findall(r'0x[\da-fA-F]+', (ROOT/name).read_text())]
              for name in filenames]
    palette_source = Path('src/engine/fox_msg_palette.c').read_text()
    palette = [int(n, 16) for n in re.findall(r'0x[\da-fA-F]+', palette_source)]
    if len(groups) != 24 or any(len(group) != 104 for group in groups):
        raise ValueError('unexpected US radio glyph layout')
    if len(palette) != 64 or any(color != (0xffff if i & (1 << (i // 16)) else 0)
                                 for i, color in enumerate(palette)):
        raise ValueError('radio palettes no longer encode four independent glyphs')
    linear = [0] * (WIDTH * HEIGHT)
    for glyph in range(len(groups) * 4):
        x0, y0 = glyph % 14 * 18, glyph // 14 * 15
        pixels, bit = groups[glyph // 4], glyph % 4
        for y in range(15):
            ty = min(12, max(0, y - 1))
            for x in range(18):
                tx = min(15, max(0, x - 1))
                packed = pixels[ty * 8 + tx // 2]
                idx = packed & 15 if tx & 1 else packed >> 4
                linear[(y0 + y) * WIDTH + x0 + x] = palette[(idx >> bit) & 1]
    return struct.pack(f'<{WIDTH * HEIGHT}H', *(
        linear[y * WIDTH + x] for by in range(0, HEIGHT, 8) for bx in range(0, WIDTH, 8)
        for y in range(by, by + 8) for x in range(bx, bx + 8)))


if __name__ == '__main__':
    import sys

    Path(sys.argv[1]).write_bytes(bake())
