#!/usr/bin/env python3
"""Compare tiled conversion and repeated row scrolls with the scalar paths."""

from pathlib import Path
import subprocess
import tempfile

gu = Path("src/psp/gfx/gfx_psp_gu_texture.c").read_text()
lib = Path("src/engine/fox_std_lib.c").read_text()
scroll = lib[lib.index("void Lib_Texture_Scroll"):lib.index("void Lib_Texture_Mottle")]
source = """
#include <assert.h>
#include <stdint.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;
#define SEGMENTED_TO_VIRTUAL(p) (p)
#define PSP_RENDERER_DL_INVALIDATE_RGBA16(dl, p) ((void)0)
static u8 psp_gfx_color_transfer_u8(u8 value) { return (value * 37u) & 255; }
"""
source += scroll.replace("Lib_Texture_Scroll", "reference")
source += "#define TARGET_PSP 1\n" + scroll
source += gu[gu.index("static u16 psp_gfx_gu_texture_read_u16"):gu.index("static u32 psp_gfx_gu_texture_read_rgba32")]
source += gu[gu.index("static u8 sPspGfxGuTextureTransformed5"):gu.index("static void psp_gfx_gu_texture_decode_ia8")]
source += """
int main(void) {
    static u16 pixels[65536], decoded[65536], original[1024];
    psp_gfx_gu_texture_init_transformed5();
    for (unsigned i = 0; i < 65536; i++) pixels[i] = i;
    for (unsigned width = 8; width <= 256; width *= 2) {
        psp_gfx_gu_texture_decode_rgba16_tiles(pixels, width, 65536 / width, decoded);
        for (unsigned i = 0; i < 65536; i++) {
            unsigned x = i % width, y = i / width;
            unsigned dest = (y / 8 * (width / 8) + x / 8) * 64 + y % 8 * 8 + x % 8;
            assert(decoded[dest] == psp_gfx_gu_texture_pack_rgba16_5551(pixels[i], 0));
        }
    }
    memcpy(original, pixels, sizeof(original));
    for (unsigned i = 0; i < 1024; i++) {
        reference(original, 32, 32, 0);
        Lib_Texture_Scroll(pixels, 32, 32, 0);
        assert(!memcmp(original, pixels, sizeof(original)));
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "textures"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-x", "c", "-", "-o", exe],
                   input=source, text=True, check=True)
    subprocess.run([exe], check=True)
