#include "experiments/locked-60/scenes.h"

__asm__(".pushsection .text\n.set push\n.set noreorder\n.include \"pspstub.s\"\n"
        "STUB_START \"Pace60\",0x40090000,0x00020005\n"
        "STUB_FUNC 0xBBCF5050,Sampler_Start\nSTUB_FUNC 0xF97D3843,Sampler_Stop\nSTUB_END\n"
        ".set pop\n.popsection\n");

enum { SIXTY_TICKS = 16384, SIXTY_SAMPLES = 98304 };

typedef struct {
    u16 tick, sim, fresh, replay, replays, missed;
} SixtyTick;

typedef struct {
    u32 pc, tag;
} SixtySample;

static SixtyTick sSixtyTicks[SIXTY_TICKS];
static SixtySample sSixtySample[SIXTY_SAMPLES];
static unsigned sSixtyCount;
volatile u32 sSixtyTag __attribute__((aligned(64)));
static int sSixtyLevel, sSixtyStart, sSixtySamples, sSixtyResult;

int Sampler_Start(SixtySample* out, u32 limit, const volatile u32* tag, u32 period);
int Sampler_Stop(void);

static void Sixty_Start(void) {
    if (sPaceOptions & (1u << 20)) {
        SceUID id = sceKernelLoadModule("host0:/frame-pacing/sampler.prx", 0, NULL);
        int status;

        sSixtyResult = id;
        if (id < 0) return;
        sSixtyResult = sceKernelStartModule(id, 0, NULL, &status, NULL);
        if (sSixtyResult < 0) return;
        // a prime period avoids locking to the refresh
        sSixtyResult = Sampler_Start(sSixtySample, SIXTY_SAMPLES, &sSixtyTag, 197);
    }
}

typedef struct {
    u32 tick;
    s16 slot, state, status, pad;
    float x, y, z, ground;
} SixtyMine;

static SixtyMine sSixtyMines[12000];
static int sSixtyMineCount;

void Sixty_LogMine(int slot, int state, int status, float x, float y, float z, float ground) {
    if (gPaceActive && sSixtyMineCount < 12000) {
        sSixtyMines[sSixtyMineCount++] = (SixtyMine) { sGeTick, slot, state, status, 0, x, y, z, ground };
    }
}

static void Sixty_Stop(void) {
    if (sSixtyMineCount) {
        FILE* file = fopen("host0:/mines.bin", "wb");

        if (file) {
            fwrite(sSixtyMines, sizeof(SixtyMine), sSixtyMineCount, file);
            fclose(file);
        }
    }

    if (sSixtyResult) {
        FILE* file = fopen("host0:/samples.bin", "wb");
        // the link address of this function gives the module base
        u32 base = (u32) (uintptr_t) Pace_BootLevel;

        sSixtySamples = Sampler_Stop();
        if (file) {
            fwrite(&base, 4, 1, file);
            fwrite(&base, 4, 1, file);
            fwrite(sSixtySample, sizeof(SixtySample), sSixtySamples, file);
            fclose(file);
        }
    }
    if (sPaceOptions & 256) {
        FILE* file = fopen("host0:/scan.bin", "wb");

        if (file) {
            fwrite(sSixtyTicks, sizeof(SixtyTick), sSixtyCount, file);
            fclose(file);
        }
    }
}

// keep one row for each tick and mark the stage for the sampler
static int Sixty_Note(unsigned at, unsigned event, unsigned a, unsigned c, unsigned d) {
    static unsigned simAt, renderAt, tick, replay, shown;
    SixtyTick* row = sSixtyCount ? &sSixtyTicks[sSixtyCount - 1] : NULL;

    if (!gPaceActive) return 1;
    switch (event) {
        case PACE_SIM_BEGIN:
            simAt = at;
            sSixtyTag = ((c + 1) << 4) | 1;
            break;
        case PACE_SIM_END:
            sSixtyTag = c << 4;
            if (simAt && sSixtyCount < SIXTY_TICKS) {
                sSixtyTicks[sSixtyCount++] = (SixtyTick) { .tick = c, .sim = (at - simAt) / 10 };
            }
            break;
        case PACE_DISPATCH:
            tick = d;
            replay = c;
            break;
        case PACE_RENDER_BEGIN:
            renderAt = at;
            sSixtyTag = (tick << 4) | (replay ? 6 : 2);
            break;
        case PACE_GE_WAIT_END:
            sSixtyTag = tick << 4;
            if (row && row->tick == (u16) tick && renderAt) {
                if (replay) {
                    row->replay += (at - renderAt) / 10;
                    row->replays++;
                } else {
                    row->fresh = (at - renderAt) / 10;
                }
            }
            break;
        case PACE_VBLANK:
            // the same picture on two refreshes is a missed frame
            if (row && d == shown) row->missed++;
            shown = d;
            break;
    }
    return (sPaceOptions & 256) != 0;
}

// the level under test and the distance it starts from
// one address of the module comes first so the names can be found
void Sixty_Stream(const Gfx* dl) {
    static int done;
    u32 base[2] = { (u32) (uintptr_t) Pace_BootLevel, (u32) (uintptr_t) dl };
    FILE* file;

    if (!gPaceActive || done || !(sPaceOptions & 256) || !(sPaceLast & 1)) return;
    done = 1;
    file = fopen("host0:/stream.bin", "wb");
    if (!file) return;
    fwrite(base, sizeof(base), 1, file);
    while (dl) {
        const Gfx* end = dl;

        while (end->words.w0 >> 24 != (u8) G_ENDDL && end->words.w0 != ((u32) (u8) G_DL << 24 | G_DL_NOPUSH << 16)) end++;
        fwrite(dl, sizeof(Gfx), end + 1 - dl, file);
        dl = end->words.w0 >> 24 == (u8) G_ENDDL ? NULL : (const Gfx*) (uintptr_t) end->words.w1;
    }
    fclose(file);
}

int Sixty_Level(int* start) {
    *start = sSixtyStart;
    return sPaceMode == 'N' ? sSixtyLevel : -1;
}

void Sixty_LogBoss(int state, int timer, int period, unsigned fcr) {
    FILE* file = fopen("host0:/goras.log", "a");

    if (!file) return;
    fprintf(file, "state %d timer %d period %d fcr %08x\n", state, timer, period, fcr);
    fclose(file);
}
