"""Extract the current mixer and state layout for the standalone PRX."""
from pathlib import Path

src = Path("src/psp/audio_mixer.c").read_text()


def section(first, last):
    start = src.index(first)
    return src[start:src.index(last, start)]


code = section("/*", '#include "sys.h"') + """
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
typedef int16_t ADPCM_STATE[16];
#define PspAudioProfile_RecordEnvMixer(...) ((void)0)
#pragma GCC push_options
#pragma GCC optimize("unroll-loops")
"""
code += section("#define ROUND_UP_64", "static s32 sRspaIsolated")
code += "#define rspa (*sRspa)\n"
code += section("static inline int16_t clamp16", "\n}") + "\n}\n"
code += section("void aEnvSetup1Impl(", "#ifndef SSE2_AVAILABLE")
code += "#pragma GCC pop_options\n"
Path("build/experiments/vme-agu/scalar.h").write_text(code)
