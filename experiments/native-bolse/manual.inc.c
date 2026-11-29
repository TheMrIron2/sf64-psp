#include "experiments/native-bolse/world.h"
#include "macros.h"
#include "sf64level.h"

int gWorldMode = 1;
int World_Gu(void) { return PspGfxBackend_IsGu(); }
WorldStats gWorldStats;
volatile int gCorneriaTrial = WORLD_CORNERIA_TRIAL;
static unsigned sCorneriaFrameUs, sCorneriaLastPresent, sCorneriaTick, sCorneriaHasTick;
static struct {
    u32 intervals[60];
    unsigned count, frontend, packing, tasks, runs, objects, candidates;
} sCorneriaWindow;
static struct {
    unsigned frontend, packing, interval, p95, runs, objects, candidates;
} sCorneriaMean;

typedef struct {
    const char* reason;
    const char* name;
    const Gfx* target;
    u32 w0, w1;
    int level, setup;
} WorldFallback;

static WorldFallback sFallbacks[256];
static u16 sFallbackLookup[512];
static unsigned sFallbackCount;
static unsigned sFallbackWritten;

void World_Fallback(int level, const char* reason, const char* name, const Gfx* target,
                    u32 w0, u32 w1, int setup) {
    u32 key = ((u32) target >> 3) ^ ((u32) reason >> 2) ^ (w0 >> 16) ^
              (w0 & 0xffff) ^ (u32) setup ^ (u32) level;
    unsigned slot = (key ^ (key >> 9)) & (ARRAY_COUNT(sFallbackLookup) - 1);
    if (sFallbackCount == ARRAY_COUNT(sFallbacks)) return;
    while (sFallbackLookup[slot]) {
        const WorldFallback* entry = &sFallbacks[sFallbackLookup[slot] - 1];
        if (entry->level == level && entry->reason == reason && entry->target == target &&
            entry->w0 == w0 && entry->setup == setup && (target || entry->w1 == w1)) return;
        slot = (slot + 1) & (ARRAY_COUNT(sFallbackLookup) - 1);
    }
    sFallbacks[sFallbackCount++] = (WorldFallback) { reason, name, target, w0, w1, level, setup };
    sFallbackLookup[slot] = sFallbackCount;
}

void World_Status(int level, int active, u32 w0, u32 w1, int setup, u32 base) {
    static u32 seenW0[128], seenW1[128];
    static int seenSetup[128];
    static unsigned count;
    FILE* file;
    unsigned i;

    if (active) return;
    for (i = 0; i < count; i++) {
        if (seenW0[i] == w0 && seenW1[i] == w1 && seenSetup[i] == setup) return;
    }
    if (count == ARRAY_COUNT(seenW0)) return;
    file = fopen("native-bolse-fallback.log", "a");
    if (!file) return;
    if (!count) fprintf(file, "setup table %08lx\n", (unsigned long) base);
    fprintf(file, "Bolse level %d world-packet command %08lx %08lx setup %d target %08lx\n",
            level, (unsigned long) w0, (unsigned long) w1, setup,
            (w0 >> 24) == (u8) G_DL ? (unsigned long) w1 : 0UL);
    fclose(file);
    seenW0[count] = w0;
    seenW1[count] = w1;
    seenSetup[count++] = setup;
}

static void World_ResetLogs(void) {
    FILE* file = fopen("native-fast-fallback.log", "w");
    if (file) fclose(file);
    file = fopen("native-bolse-fallback.log", "w");
    if (file) fclose(file);
}

static void World_BeginPresentation(void) {
    unsigned mode = gCorneriaTrial;
    if (gWorldStats.corneriaTrial != mode) {
        gWorldStats.corneriaTrial = mode;
        sCorneriaWindow.count = 0;
        sCorneriaMean.frontend = 0;
        sCorneriaLastPresent = sCorneriaHasTick = 0;
    }
    gWorldStats.passes = 0;
    gWorldStats.region = 0;
    gWorldStats.nativeLeaves = 0;
    gWorldStats.streamedLeaves = 0;
    gWorldStats.compatibilityLeaves = 0;
    gWorldStats.restoredSlots = 0;
    gWorldStats.sceneryRuns = gWorldStats.sceneryObjects = gWorldStats.sceneryClip = 0;
    gWorldStats.scenerySeen = gWorldStats.sceneryPackUs = gWorldStats.sceneryCandidates = 0;
}

static void World_RecordFrontend(u32 elapsed) {
    sCorneriaFrameUs = elapsed;
}

static void World_RecordPresentation(u32 now) {
    unsigned i, count, sum = 0;
    u32 previous = sCorneriaLastPresent;
    sCorneriaLastPresent = gWorldStats.scenerySeen ? now : 0;
    if (!sCorneriaLastPresent || !previous) {
        sCorneriaWindow.count = 0;
        sCorneriaHasTick = 0;
        return;
    }
    if (!sCorneriaWindow.count) {
        sCorneriaWindow.frontend = sCorneriaWindow.packing = sCorneriaWindow.tasks = 0;
        sCorneriaWindow.runs = sCorneriaWindow.objects = sCorneriaWindow.candidates = 0;
    }
    sCorneriaWindow.intervals[sCorneriaWindow.count++] = now - previous;
    sCorneriaWindow.frontend += sCorneriaFrameUs;
    sCorneriaWindow.runs += gWorldStats.sceneryRuns;
    sCorneriaWindow.objects += gWorldStats.sceneryObjects;
    sCorneriaWindow.candidates += gWorldStats.sceneryCandidates;
    if (!sCorneriaHasTick || sCorneriaTick != gWorldStats.sceneryTick) {
        sCorneriaHasTick = 1;
        sCorneriaTick = gWorldStats.sceneryTick;
        sCorneriaWindow.packing += gWorldStats.sceneryPackUs;
        sCorneriaWindow.tasks++;
    }
    count = sCorneriaWindow.count;
    if (count != ARRAY_COUNT(sCorneriaWindow.intervals)) return;
    for (i = 0; i < count; i++) {
        u32 interval = sCorneriaWindow.intervals[i];
        unsigned j = i;
        sum += interval;
        while (j && interval < sCorneriaWindow.intervals[j - 1]) {
            sCorneriaWindow.intervals[j] = sCorneriaWindow.intervals[j - 1];
            j--;
        }
        sCorneriaWindow.intervals[j] = interval;
    }
    sCorneriaMean.frontend = sCorneriaWindow.frontend / count;
    sCorneriaMean.packing = sCorneriaWindow.tasks ? sCorneriaWindow.packing / sCorneriaWindow.tasks : 0;
    sCorneriaMean.runs = sCorneriaWindow.runs;
    sCorneriaMean.objects = sCorneriaWindow.objects;
    sCorneriaMean.candidates = sCorneriaWindow.candidates;
    sCorneriaMean.interval = sum / count;
    sCorneriaMean.p95 = sCorneriaWindow.intervals[(count * 95 + 99) / 100 - 1];
    sCorneriaWindow.count = 0;
}

static void World_DrawCorneriaOverlay(void) {
    char text[80];
    unsigned count = snprintf(text, sizeof(text), "CO %s N%u/%u",
        gWorldStats.corneriaTrial == WORLD_CORNERIA_LOG ? "LOG" :
        gWorldStats.corneriaTrial == WORLD_CORNERIA_TRIAL ? "PACKET" :
        gWorldStats.corneriaTrial == WORLD_CORNERIA_RETAINED ? "RETAINED" : "FAST GU",
        gWorldStats.sceneryObjects, gWorldStats.sceneryCandidates);
    PspOverlay_Rect(0, 9, count * 6, 8, 0xFF000000);
    PspOverlay_Text(0, 9, 0xFFFFFFFF, text);
    if (sCorneriaMean.frontend) {
        count = snprintf(text, sizeof(text), "MEAN us DL%u PK%u",
            sCorneriaMean.frontend, sCorneriaMean.packing);
        PspOverlay_Rect(0, 18, count * 6, 8, 0xFF000000);
        PspOverlay_Text(0, 18, 0xFFFFFFFF, text);
    }
}

static int World_Overlay(char* text, size_t size) {
    if (World_Enabled()) return snprintf(text, size, " %s", gWorldStats.passes ? "NATIVE" : "FALLBACK");
    return 0;
}

static void World_FlushFallbacks(void) {
    FILE* file;

    if (sFallbackWritten == sFallbackCount) return;
    file = fopen("native-fast-fallback.log", "a");
    if (!file) return;
    while (sFallbackWritten < sFallbackCount) {
        const WorldFallback* entry = &sFallbacks[sFallbackWritten++];
        fprintf(file, "%s %s command %08lx %08lx setup %d target %p %s\n",
                entry->level == LEVEL_CORNERIA ? "Corneria" : "Bolse", entry->reason,
                (unsigned long) entry->w0, (unsigned long) entry->w1, entry->setup,
                (const void*) entry->target, entry->name ? entry->name : "");
    }
    fclose(file);
}
