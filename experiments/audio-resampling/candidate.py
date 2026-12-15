"""Read the integrated function while the test tree stays at the accepted PCM revision."""
from pathlib import Path


def production():
    mixer = (Path(__file__).resolve().parents[2]/'src/psp/audio_mixer.c').read_text()
    start = mixer.index('void aResampleImpl(')
    end = mixer.index('\n#else\n\nstatic const ALIGN_ASSET', start)
    return mixer[start:end].replace('void aResampleImpl(', 'static __attribute__((noinline)) void fir_pair(')
