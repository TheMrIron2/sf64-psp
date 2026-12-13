static struct {
    unsigned arm;
    unsigned mask;
    unsigned counts[3];
    unsigned padding[11];
} testState __attribute__((aligned(64)));

void Probe_Select(unsigned arm, unsigned sample) {
    testState.arm = arm;
    testState.mask = sample ? 3 : 0;
}

unsigned Probe_Checked(unsigned index) {
    return testState.counts[index];
}

static void probe_copy(PspAudioMixerState* dst, const PspAudioMixerState* src) {
    volatile u32* d = (volatile u32*)dst;
    const volatile u32* s = (const volatile u32*)src;
    unsigned i;
    for (i = 0; i < sizeof(*dst) / 4; i++) d[i] = s[i];
}

static void probe_check(void) {
    const u32* a = (const u32*)&shadow;
    const u32* b = (const u32*)&rspa;
    unsigned i;
    for (i = 0; i < sizeof(shadow) / 4; i++) testState.counts[2] += a[i] != b[i];
}

static void probe_decode(uint8_t flags, ADPCM_STATE state) {
    if (testState.mask & 1) {
        PspAudioMixerState* real = sRspa;
        ADPCM_STATE other;
        unsigned i;
        testState.mask &= ~1u;
        probe_copy(&shadow, real);
        for (i = 0; i < 16; i++) other[i] = state[i];
        original_decode(&shadow, flags, other);
        aADPCMdecImpl(flags, state);
        probe_check();
        for (i = 0; i < 16; i++) testState.counts[2] += other[i] != state[i];
        testState.counts[0]++;
    } else if (testState.arm & 2) {
        aADPCMdecImpl(flags, state);
    } else {
        original_decode(sRspa, flags, state);
    }
}

static void probe_envelope(uint16_t input, uint16_t count, bool swap, bool a, bool b, bool c, bool d,
                           uint32_t dest, uint32_t channels, uint32_t cutoff) {
    if (testState.mask & 2) {
        PspAudioMixerState* real = sRspa;
        testState.mask &= ~2u;
        probe_copy(&shadow, real);
        original_envelope(&shadow, input, count, swap, a, b, c, d, dest, channels, cutoff);
        aEnvMixerImpl(input, count, swap, a, b, c, d, dest, channels, cutoff);
        probe_check();
        testState.counts[1]++;
    } else if (testState.arm & 1) {
        aEnvMixerImpl(input, count, swap, a, b, c, d, dest, channels, cutoff);
    } else {
        original_envelope(sRspa, input, count, swap, a, b, c, d, dest, channels, cutoff);
    }
}
