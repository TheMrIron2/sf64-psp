static Acmd list[1024] __attribute__((aligned(64)));
static unsigned seed = 0x12345678;

static unsigned word(void) {
    seed = seed * 1664525u + 1013904223u;
    return seed >> 4;
}

static void mark(unsigned char* bits, PspAudioMeCacheRange* ranges, unsigned n, unsigned key) {
    for (unsigned i = 0; i < n; i++) {
        uintptr_t start = (uintptr_t)ranges[i].address;
        if (start == (uintptr_t)list) continue;
        assert(start >= 0x10000 && start + ranges[i].size <= 0x40000);
        for (unsigned j = 0; j < ranges[i].size; j += 64) bits[(start+j)/64] |= key;
    }
}

int main(void) {
    unsigned ops[] = { A_ADPCM, A_RESAMPLE, A_S8DEC, A_LOADBUFF, A_SAVEBUFF, A_FILTER, A_SETLOOP, A_LOADADPCM };
    unsigned full = 0;
    for (int test = 0; test < 4096; test++) {
        unsigned char old[4096] = {0}, current[4096] = {0};
        unsigned n = test ? 1 + word() % 1024 : 1024;
        for (unsigned i = 0; i < n; i++) {
            unsigned op = ops[word() % 8];
            unsigned addr = 0x10000 + (word() % (test % 32 + 1)) * 192 + (word() % 4) * 16;
            if (i % 7 == 0) addr += 4096;
            if (i % 59 == 0) addr = 0;
            if (!test) {
                op = A_ADPCM;
                addr = 0x10000 + 128 * i;
            }
            list[i].words.w0 = (op << 24) | (op == A_LOADADPCM ? 64 : (word() % 12) << 16);
            list[i].words.w1 = addr;
        }
        original_collect(list, n);
        int inputs = sInputRangeOverflow;
        int writes = sWriteRangeOverflow;
        mark(old, sInputRanges, sInputRangeCount, 1);
        mark(old, sWriteRanges, sWriteRangeCount, 2);
        psp_audio_me_collect_ranges(list, n);
        assert(inputs == sInputRangeOverflow && writes == sWriteRangeOverflow);
        full += writes;
        mark(current, sInputRanges, sInputRangeCount, 1);
        mark(current, sWriteRanges, sWriteRangeCount, 2);
        assert(!memcmp(old, current, sizeof(old)));
    }
    assert(full);
    puts("4096 range lists matched including duplicate states collisions overlaps and overflow");
}
