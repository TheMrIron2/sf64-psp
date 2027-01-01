#ifndef PARALLEL_BATCH_H
#define PARALLEL_BATCH_H

enum { LIMIT = 384, BUCKETS = 256, POLL = 16, MAX_CHAIN = 24 };
enum { ORIGINAL, INLINE_JOB, MEDIA_JOB, VERIFY_JOB };
// Use the pacing reader slots reserved for worker experiments
enum { JOB_PUBLISH = 30, JOB_TIMING = 31, JOB_CONSUME = 32, JOB_RESULT = 36 };
enum { JOB_OK, AUDIO_DUE, TOO_DENSE, EXPIRED, NOT_READY, NO_CREDIT, FULL, TOO_BIG, UNAVAILABLE };

typedef struct {
    unsigned identity, site;
    float period;
    unsigned char view, flags, axis, world;
} Key;

typedef struct {
    float m[16];
} Transform;

typedef struct {
    Key keys[LIMIT];
    Transform matrices[LIMIT];
} Snapshot;

typedef struct {
    unsigned invalid[LIMIT / 32];
    unsigned now, before, bank;
    float alpha;
} Plan;

typedef struct {
    short old[LIMIT];
    Transform matrices[LIMIT];
} Result;

typedef struct {
    short head[BUCKETS], next[LIMIT], link[LIMIT], remaining[LIMIT], group[LIMIT];
} Scratch;

typedef struct {
    unsigned publish, cancel, credit, mode, reserved[12];
    unsigned done, status, mismatch, started, ended, longest, cache, reservedWord, audioStart, audioEnd, vme, pad[5];
} Channel;

typedef struct {
    Plan plan;
    Snapshot data[2];
    Result output;
} Job;

_Static_assert(sizeof(Plan) == 64 && sizeof(Channel) == 128, "mailbox layout");
_Static_assert(sizeof(Scratch) % 64 == 0 && sizeof(Job) % 64 == 0, "private lines");
_Static_assert(sizeof(Key) == 16 && sizeof(Transform) == 64, "snapshot layout");
extern Job parallelJob;
extern volatile Channel parallelFlags;
#define LINK (*(volatile Channel*)((uintptr_t)&parallelFlags | 0x40000000u))
#define BARRIER() __asm__ volatile("sync" ::: "memory")

#endif
