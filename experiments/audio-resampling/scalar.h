static inline int32_t fir_clip(int32_t value) {
#ifdef __psp__
    __asm__("max %0, %0, %1\n\tmin %0, %0, %2"
            : "+&r"(value) : "r"(-32768), "r"(32767));
    return value;
#else
    return clamp16(value);
#endif
}

static inline int16_t fir_point(const int16_t* base, uint32_t position) {
    const int16_t* x = base + (position >> 16);
    const int16_t* c = resample_table[(position >> 10) & 63];
    int32_t a = (x[0] * c[0] + 0x4000) >> 15;
    int32_t b = (x[1] * c[1] + 0x4000) >> 15;
    int32_t d = (x[2] * c[2] + 0x4000) >> 15;
    int32_t e = (x[3] * c[3] + 0x4000) >> 15;
    return fir_clip((a + b) + (d + e));
}

static __attribute__((noinline)) void fir_pair(uint8_t flags, uint16_t pitch, RESAMPLE_STATE state) {
    int16_t* initial = BUF_S16(rspa.in);
    int16_t* base = initial - 4;
    int16_t* out = BUF_S16(rspa.out);
    int count = ROUND_UP_16(rspa.nbytes) / 2;
    uint32_t position = 0;
    uint32_t step = (uint32_t)pitch << 1;
    int i;

    if (flags & A_INIT) {
        for (i = 0; i < 4; ++i) base[i] = 0;
    } else {
        if (flags & 2) {
            for (i = 0; i < 8; ++i) initial[i - 8] = state[i + 8];
            base -= state[5] >> 1;
        }
        for (i = 0; i < 4; ++i) base[i] = state[i];
        position = (uint16_t)state[4];
    }

    // The second window can read the first output
    if (!count) count = 8;
    do {
        out[0] = fir_point(base, position);
        out[1] = fir_point(base, position + step);
        position += step * 2;
        out += 2;
        count -= 2;
    } while (count > 0);

    base += position >> 16;
    state[4] = (int16_t)position;
    for (i = 0; i < 4; ++i) state[i] = base[i];
    int offset = (base - initial + 4) & 7;
    state[5] = offset ? -8 - offset : 0;
    for (i = 0; i < 8; ++i) state[i + 8] = base[i - offset];
}
