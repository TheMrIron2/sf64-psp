#!/usr/bin/env python3
"""Check that GU texture placement remains identical through fragmented frees."""

from pathlib import Path
import subprocess
import tempfile

from prepare_arena import TEXTURE, legacy

code = Path(TEXTURE).read_text()
allocation = code[code.index("static u32 psp_gfx_gu_texture_align_arena_bytes"):
                  code.index("static int psp_gfx_gu_texture_dimensions")]
block_end = code.index("} PspGfxGuTextureArenaBlock;") + len("} PspGfxGuTextureArenaBlock;")
block = code[code.rindex("typedef struct {", 0, block_end):block_end]
header = """
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t u32;
typedef uint8_t u8;
"""
constants = "\n".join(line for line in code.splitlines() if line.startswith("#define PSP_GFX_GU_TEXTURE_"))
arena = """
static PspGfxGuTextureArenaBlock sPspGfxGuTextureArenaBlocks[PSP_GFX_GU_TEXTURE_ARENA_BLOCKS];
static u32 sPspGfxGuTextureArenaBytes;
static void* sPspGfxGuTextureArenaBase;
"""
test = """
#define blocks sPspGfxGuTextureArenaBlocks
static void release(u32 offset) {
    PspGfxGuTextureArenaBlock before[PSP_GFX_GU_TEXTURE_ARENA_BLOCKS];
    PspGfxGuTextureArenaBlock after[PSP_GFX_GU_TEXTURE_ARENA_BLOCKS];
    memcpy(before, blocks, sizeof(blocks));
    int result = legacy_free(offset);
    memcpy(after, blocks, sizeof(blocks));
    memcpy(blocks, before, sizeof(blocks));
    assert(result == psp_gfx_gu_texture_arena_free(offset));
    for (unsigned i = 0; i < PSP_GFX_GU_TEXTURE_ARENA_BLOCKS; i++) {
        assert(blocks[i].active == after[i].active);
        if (!after[i].active) continue;
        assert(blocks[i].offset == after[i].offset);
        assert(blocks[i].allocated == after[i].allocated);
        assert(blocks[i].bytes == after[i].bytes);
    }
}

int main(void) {
    static char vram[2 * 1024 * 1024];
    unsigned offsets[PSP_GFX_GU_TEXTURE_CACHE_SLOTS];
    unsigned capacities[] = {983040, 1261568, 65536};
    srand(64);
    for (unsigned j = 0; j < 3; j++) {
        unsigned count = 0;
        u32 offset, size = capacities[j];
        psp_gfx_gu_texture_arena_init(vram, size);
        assert(!psp_gfx_gu_texture_arena_alloc(0, &offset));
        assert(!psp_gfx_gu_texture_arena_alloc(UINT32_MAX, &offset));
        assert(!psp_gfx_gu_texture_arena_alloc(size + 1, &offset));
        for (int step = 0; step < 30000; step++) {
            unsigned bytes = 1u << (rand() % 10 + 5);
            bytes = psp_gfx_gu_texture_arena_reserved_bytes(bytes - 1);
            if (count < PSP_GFX_GU_TEXTURE_CACHE_SLOTS && (!count || rand() % 5 >= 2) &&
                psp_gfx_gu_texture_arena_alloc(bytes, &offset)) {
                assert(offset % 64 == 0 && offset + bytes <= size);
                offsets[count++] = offset;
            } else if (count) {
                unsigned i = rand() % count;
                release(offsets[i]);
                release(offsets[i]);
                offsets[i] = offsets[--count];
            }
        }
        while (count) release(offsets[--count]);
        assert(psp_gfx_gu_texture_arena_alloc(size, &offset) == vram && offset == 0);
    }
    puts("GU texture arena matches the original across 90000 operations");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)
    (path / "test.c").write_text("\n".join([header, constants, block, arena, allocation, legacy(), test]))
    subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", str(path / "test.c"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True)
