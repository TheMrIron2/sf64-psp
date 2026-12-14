static inline int16_t fir_sample(const int16_t* in, unsigned row) {
    const int16_t* tbl = resample_table[row];
    return clamp16(((in[0] * tbl[0] + 0x4000) >> 15) + ((in[1] * tbl[1] + 0x4000) >> 15) +
                   ((in[2] * tbl[2] + 0x4000) >> 15) + ((in[3] * tbl[3] + 0x4000) >> 15));
}
