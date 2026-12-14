#include "experiments/native-bolse/world.h"
#include "macros.h"
#include "sf64level.h"

int gWorldMode = 1;
int World_Gu(void) { return PspGfxBackend_IsGu(); }
WorldStats gWorldStats;
volatile int gCorneriaTrial = WORLD_CORNERIA_TRIAL;
int gWorldExpanded = 1;
int gWorldClipEnabled = 1;
int gWorldPreparedState = 1;
#ifdef NATIVE_WORLD_CENSUS
#include "experiments/native-bolse/mission-census.inc.c"
#endif
#ifdef NATIVE_CORNERIA_CAPTURE
#include "experiments/native-bolse/corneria-capture.inc.c"
#endif

#ifndef NATIVE_WORLD_QUIET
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

#else
void World_Fallback(int level, const char* reason, const char* name, const Gfx* target,
                    u32 w0, u32 w1, int setup) {}
void World_Status(int level, int active, u32 w0, u32 w1, int setup, u32 base) {}
static void World_ResetLogs(void) {}
#endif

static void World_BeginPresentation(void) {
    gWorldStats = (WorldStats) {0};
    gWorldStats.corneriaTrial = gCorneriaTrial;
}

static void World_DrawOrderedOverlay(void) {
    char text[80];
    unsigned count = snprintf(text, sizeof(text), "%s %s N%u/%u", World_MissionLabel(gWorldStats.level),
        gWorldStats.corneriaTrial == WORLD_CORNERIA_LOG ? "LOG" :
        gWorldStats.corneriaTrial == WORLD_CORNERIA_TRIAL ? "NATIVE" :
        gWorldStats.corneriaTrial == WORLD_CORNERIA_RETAINED ? "RETAINED" : "FAST GU",
        gWorldStats.nativeMeshes + gWorldStats.groundNative,
        gWorldStats.candidates + gWorldStats.groundNative + gWorldStats.groundFallback);
#ifdef NATIVE_WORLD_CENSUS
    count += snprintf(text + count, sizeof(text) - count, sCensusError ? " CENSUS ERR" : " REC %u", sCensusSaved);
#endif
    PspOverlay_Rect(0, 9, count * 6, 8, 0xFF000000);
    PspOverlay_Text(0, 9, 0xFFFFFFFF, text);
}

static int World_Overlay(char* text, size_t size) {
    if (World_Enabled()) return snprintf(text, size, " %s", gWorldStats.passes ? "NATIVE" : "FALLBACK");
    return 0;
}

static void World_FlushFallbacks(void) {
#ifndef NATIVE_WORLD_QUIET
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
#endif
}
