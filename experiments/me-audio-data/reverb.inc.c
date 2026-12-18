#include "experiments/me-audio-data/trial.h"

void AudioTrial_ReverbRanges(unsigned* count, AudioTrialSpan* spans) {
    *count = 0;
    if (gAudioSpecId != AUDIOSPEC_BO || gAudioResetStep || gNumSynthReverbs != 2) return;
    u32 end = 0;
    for (u32 i = 0; i < 2; i++) {
        const SynthesisReverb* ring = &gSynthReverbs[i];
        u32 bytes = ring->windowSize * 2;
        u32 left = (u32)(uintptr_t)ring->leftRingBuf;
        u32 right = (u32)(uintptr_t)ring->rightRingBuf;
        if (!ring->useReverb || ring->downsampleRate != 1 || !bytes || !left ||
            ring->bufSizePerChan != ring->windowSize || left < end || right < left + bytes) return;
        spans[2 * i] = (AudioTrialSpan){ left, bytes, 0 };
        spans[2 * i + 1] = (AudioTrialSpan){ right, bytes, 0 };
        end = right + bytes;
    }
    *count = 4;
}
