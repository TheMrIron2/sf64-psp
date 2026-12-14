    if (pitch_accumulator == 0 && nbytes == 352 && pitch == 0x8000) {
        for (i = 0; i < 176; ++i, ++in) *out++ = fir_sample(in, 0);
    } else if (pitch_accumulator == 0 && nbytes == 352 && pitch == 0x4000) {
        for (i = 0; i < 88; ++i, ++in) {
            *out++ = fir_sample(in, 0);
            *out++ = fir_sample(in, 32);
        }
    } else if (pitch_accumulator == 0 && nbytes == 352 && pitch == 0x5800) {
        for (i = 0; i < 11; ++i, in += 11) {
            for (int j = 0; j < 16; ++j)
                *out++ = fir_sample(in + (11*j >> 4), 44*j & 63);
        }
    } else {
        do {
            for (i = 0; i < 8; i++) {
                *out++ = fir_sample(in, pitch_accumulator >> 10);
                pitch_accumulator += pitch << 1;
                in += pitch_accumulator >> 16;
                pitch_accumulator &= 0xffff;
            }
            nbytes -= 8 * sizeof(int16_t);
        } while (nbytes > 0);
    }
