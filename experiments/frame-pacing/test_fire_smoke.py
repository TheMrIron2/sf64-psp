#!/usr/bin/env python3
"""Compare the resident GU atlas with a padded linear image in GU tile order."""

from pathlib import Path
import re
import subprocess
import tempfile

source = Path("src/psp/gfx/gfx_psp_titania_dust.inc.c").read_text()
init = source[source.index("void PspGfxGu_InitFireSmokeAtlas"):].split("\n}", 1)[0] + "\n}"
sizes = re.findall(r"^    FIRESMOKE_.*,$", source, re.M)
arrays = "\n".join(f"#define aPlFireSmokeFrame{i+1}Tex {'frames' if i < 13 else 'ia'}[{i}]" for i in range(18))
header = """
#include <stdint.h>
#include <stdio.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
static u16 ia[18][1024];
static u32 frames[18][1024], sEffectFireSmokeAtlas[256 * 128], sEffectFireSmokeHandle;
#define PspGfxBackendGu_SealMeshData(p,n) ((void)0)
#define PspGfxGuTexture_Resident(p,w,h,f) 1
static u8 psp_gfx_color_transfer_u8(u8 value) { return (value * 37u) & 255; }
"""
main = """
int main(void) {
    for (unsigned f = 0; f < 18; f++) {
        for (unsigned i = 0; i < 1024; i++) ia[f][i] = frames[f][i] = (f * 1024 + i) * 2654435761u;
    }
    PspGfxGu_InitFireSmokeAtlas();
    return fwrite(sEffectFireSmokeAtlas, 4, 32768, stdout) != 32768;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)
    code = header + "enum {\n" + "\n".join(sizes) + "\n};\n" + arrays + "\n" + init + main
    (path / "atlas.c").write_text(code)
    subprocess.run(["cc", "-O2", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    str(path / "atlas.c"), "-o", str(path / "test")], check=True)
    pixels = subprocess.check_output([str(path / "test")])

expected = bytearray(256 * 128 * 4)
for frame in range(18):
    for y in range(34):
        for x in range(34):
            index = min(31, max(0, y - 1)) * 32 + min(31, max(0, x - 1))
            color = ((frame * 1024 + index) * 2654435761) & 0xFFFFFFFF
            r, g, b, a = color.to_bytes(4, "big")
            if frame >= 13:
                r = g = b
            offset = ((frame // 7 * 34 + y) * 256 + frame % 7 * 34 + x) * 4
            expected[offset:offset+4] = bytes([((v * 37 & 255) * a + 127) // 255 for v in (r, g, b)] + [a])
tiled = b"".join(expected[pos:pos+16] for y in range(0, 128, 8) for x in range(0, 1024, 16)
                 for pos in range(y * 1024 + x, (y + 8) * 1024 + x, 1024))
assert pixels == tiled
print("All 18 fire and smoke frames, borders and unused texels passed")
