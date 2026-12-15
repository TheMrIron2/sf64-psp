const s16* fir_table(void) {
    return resample_table[0];
}

unsigned fir_reference(unsigned index, s16* input, s16* out, s16* state, u32* info) {
    static const unsigned pitches[] = {32768, 0x9567, 0x4000, 0x5800, 65535, 1};
    static const unsigned lengths[] = {176, 160, 192, 64, 184, 8};
    static PspAudioMixerState test __attribute__((aligned(64)));
    PspAudioMixerState* saved = sRspa;
    unsigned pitch = pitches[index%6];
    unsigned n = lengths[(index/6)%6];
    unsigned phase = (index/6)%3 == 0 ? 0 : (index/6)%3 == 1 ? 65535 : 0x4def;
    if (index >= 36) n = 176;
    sRspa = &test;
    rspa.in = 0x808;
    rspa.out = 0x450;
    rspa.nbytes = n*2;
    unsigned seed = index + 74;
    for (unsigned i = 0; i < 416; ++i) {
        seed = seed*1664525u+1013904223u;
        input[i] = seed >> 16;
    }
    input[0] = 16384;
    input[1] = -16384;
    input[2] = 16383;
    input[3] = -16385;
    for (int i = 4; i < 12; ++i) input[i] = i < 8 ? 32767 : -32768;
    for (int i = 0; i < 416; ++i) (BUF_S16(0x800))[i] = input[i];
    for (int i = 0; i < 16; ++i) state[i] = input[i];
    state[4] = phase;
    u32 start = probe_count();
    fir_pair(0,pitch,state);
    u32 elapsed = probe_count()-start;
    for (int i = 0; i < n; ++i) out[i] = (BUF_S16(0x450))[i];
    sRspa = saved;
    info[0] = n;
    info[1] = pitch;
    info[2] = phase;
    info[3] = index;
    return elapsed;
}
