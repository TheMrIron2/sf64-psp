static uint32_t seed = 0xC0FFEE;

static uint32_t next_word(void) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

int main(void) {
    ADPCM_STATE history[2] = { 0 };
    unsigned counts[] = { 0, 1, 15, 16, 17, 127, 175, 176, 191, 192, 193, 255 };
    unsigned targets[] = { 0x8098b0c8, 0x80808080, 0x608098b0, 0xb0c88098 };
    for (unsigned t = 0; t < 65536; t++) {
        unsigned flags = t < 32768 ? t % 8 : t & 4;
        unsigned count = counts[(t / 32) % 12];
        unsigned dest = targets[(t / 384) % 4];
        sRspa = states;
        if (t <= 32768 && !(t % 256)) {
            for (unsigned i = 0; i < sizeof(rspa); i++) ((uint8_t*)sRspa)[i] = next_word();
        }
        rspa.in = 0x450;
        rspa.out = 0x600;
        rspa.nbytes = next_word() % 385;
        for (int i = 0; i < 12; i++) {
            uint8_t* frame = rspa.buf + i * (flags & 4 ? 5 : 9);
            frame[0] = (next_word() % (flags & 4 ? 15 : 13)) * 16 + (next_word() & 7);
            for (int j = 1; j < (flags & 4 ? 5 : 9); j++) frame[j] = next_word();
        }
        rspa.vol[0] = t % 3 ? next_word() : 0xffff;
        rspa.vol[1] = next_word();
        rspa.vol_wet = t % 5 ? next_word() : 0;
        rspa.rate_wet = next_word();
        states[1] = states[0];
        old_decode(flags, history[0]);
        sRspa++;
        aADPCMdecImpl(flags, history[1]);
        if (memcmp(states, states + 1, sizeof(rspa)) || memcmp(history, history + 1, sizeof(*history))) {
            fprintf(stderr, "decoder mismatch at %u\n", t);
            return 1;
        }
        for (int i = 0; i < 2; i++) {
            sRspa = states + i;
            (i ? aEnvMixerImpl : old_env)(0x600, count, t & 1, t & 2, t & 4, t & 8, t & 16, dest, 2, 0);
        }
        if (memcmp(states, states + 1, sizeof(rspa))) {
            fprintf(stderr, "envelope mismatch at %u\n", t);
            return 1;
        }
    }
    puts("65536 ADPCM and stereo envelope pairs matched including 32768 consecutive history updates");
    return 0;
}
