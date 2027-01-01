void* Parallel_Input(unsigned slot);
void* Parallel_Output(unsigned slot);
unsigned Parallel_InputBytes(void);
unsigned Parallel_OutputBytes(void);
int Parallel_Build(unsigned slot);

int Parallel_AudioDue(void) {
    return yield_audio();
}

static __attribute__((noinline)) void media_batch(unsigned seq) {
    BARRIER();
    timing.begin = timing.last = media_ticks();
    timing.seq = seq;
    timing.budget = LINK.credit;
    timing.longest = 0;
    unsigned slot = LINK.mode;
    meLibDcacheInvalidateRange((u32)Parallel_Input(slot), Parallel_InputBytes());
    unsigned cache = media_ticks() - timing.begin;
    unsigned status = Parallel_Build(slot);
    if (status == JOB_OK) {
        unsigned begin = media_ticks();
        meLibDcacheWritebackRange((u32)Parallel_Output(slot), Parallel_OutputBytes());
        cache += media_ticks() - begin;
        yield_audio();
    }
    LINK.ended = media_ticks();
    LINK.started = timing.begin;
    LINK.longest = timing.longest;
    LINK.status = status;
    LINK.cache = cache;
    BARRIER();
    LINK.done = seq;
    BARRIER();
}
