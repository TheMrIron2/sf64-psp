#include "experiments/native-bolse/mission-census.h"
#include "src/psp/settings_path.h"
#include <pspiofilemgr.h>

enum { WC_WINDOWS = 3, WC_ROWS = 1024, WC_FRAMES = 120, WC_STRIDE = 7 };
enum { WC_FREE, WC_RECORDING, WC_READY, WC_WRITING };

typedef struct {
    WorldCensusKey key;
    u32 visits, timed, us;
} WorldCensusRow;

typedef struct {
    u32 sequence, phase, boss, firstTick, lastTick, frames, presented, sampled;
    u32 frontUs, peakUs, peakTick, overBudget, droppedVisits, droppedFrames, rows, level;
} WorldCensusHeader;

typedef struct {
    WorldCensusHeader header;
    WorldCensusRow rows[WC_ROWS];
    volatile int state;
} WorldCensusWindow;

_Static_assert(sizeof(WorldCensusHeader) == 64 && sizeof(WorldCensusRow) == 40, "census file layout");

static WorldCensusWindow sCensusWindows[WC_WINDOWS];
static u16 sCensusLookup[WC_ROWS * 2];
static SceUID sCensusSignal;
static char sCensusPath[512], sCensusName[32];
static const char* volatile sCensusError;
static volatile unsigned sCensusSaved;
static WorldCensusWindow* sCensusWindow;
static unsigned sCensusSequence, sCensusDropped, sCensusFrame;
static int sCensusActive, sCensusPaused;

static int World_CensusWrite(SceUID fd, const void* data, unsigned size) {
    const u8* next = data;
    while (size) {
        int bytes = sceIoWrite(fd, next, size);
        if (bytes <= 0) return 0;
        next += bytes;
        size -= bytes;
    }
    return 1;
}

static int World_CensusWriter(SceSize args, void* arg) {
    (void) args;
    (void) arg;
    while (sceKernelWaitSema(sCensusSignal, 1, NULL) >= 0) {
        WorldCensusWindow* window = NULL;
        for (unsigned i = 0; i < WC_WINDOWS; i++) {
            WorldCensusWindow* ready = &sCensusWindows[i];
            if (ready->state == WC_READY && (!window || ready->header.sequence < window->header.sequence))
                window = ready;
        }
        if (!window) continue;
        window->state = WC_WRITING;
        __asm__ volatile("" ::: "memory");
        if (!sCensusError) {
            SceUID fd = sceIoOpen(sCensusPath, PSP_O_WRONLY | PSP_O_APPEND, 0666);
            if (fd < 0) {
                sCensusError = "open";
            } else {
                int written = World_CensusWrite(fd, &window->header, sizeof(window->header)) &&
                              World_CensusWrite(fd, window->rows, window->header.rows * sizeof(window->rows[0]));
                int closed = sceIoClose(fd);
                if (!written || closed < 0) sCensusError = written ? "close" : "write";
                else sCensusSaved = window->header.sequence;
            }
        }
        __asm__ volatile("" ::: "memory");
        window->state = WC_FREE;
    }
    sCensusError = "writer stopped";
    return 0;
}

void World_CensusInit(const char* executable) {
    extern Gfx gRcpSetupDLs[][9];
    SceUID fd = -1, writer;
    unsigned slot;
    const u32 header[] = {0x5345434e, 2, (u32)(uintptr_t)gRcpSetupDLs, WC_STRIDE};

    for (slot = 0; slot < 1000; slot++) {
        SceIoStat existing;
        snprintf(sCensusName, sizeof(sCensusName), "native-census-%03u.bin", slot);
        if (!PspSettingsPath_FromExecutable(sCensusPath, sizeof(sCensusPath), executable, sCensusName)) break;
        if (sceIoGetstat(sCensusPath, &existing) >= 0) continue;
        fd = sceIoOpen(sCensusPath, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0666);
        break;
    }
    if (fd < 0) {
        sCensusError = "create";
        return;
    }
    int written = World_CensusWrite(fd, header, sizeof(header));
    int closed = sceIoClose(fd);
    if (!written || closed < 0) {
        sCensusError = "header write";
        return;
    }
    sCensusError = "start writer";
    sCensusSignal = sceKernelCreateSema("native census", 0, 0, WC_WINDOWS, NULL);
    if (sCensusSignal < 0) return;
    writer = sceKernelCreateThread("native census writer", World_CensusWriter, 0x28, 0x3000,
                                   PSP_THREAD_ATTR_USER, NULL);
    if (writer >= 0 && sceKernelStartThread(writer, 0, NULL) >= 0) {
        sCensusError = NULL;
        return;
    }
    if (writer >= 0) sceKernelDeleteThread(writer);
    sceKernelDeleteSema(sCensusSignal);
}

static void World_CensusSeal(void) {
    if (!sCensusWindow) return;
    sCensusWindow->header.droppedFrames = sCensusDropped;
    __asm__ volatile("" ::: "memory");
    sCensusWindow->state = WC_READY;
    sCensusWindow = NULL;
    if (sceKernelSignalSema(sCensusSignal, 1) < 0) sCensusError = "writer signal";
}

static void World_CensusMenu(void) {
    char text[80];
    const char* error = sCensusError;
    unsigned saved = sCensusSaved;
    if (!sCensusActive) World_CensusSeal();
    if (error) snprintf(text, sizeof(text), "Census error: %s (%u saved)", error, saved);
    else if (saved < sCensusSequence)
        snprintf(text, sizeof(text), "Census saving - %u saved - %s", saved, sCensusName);
    else if (saved) snprintf(text, sizeof(text), "Census paused - %u saved - %s", saved, sCensusName);
    else snprintf(text, sizeof(text), "Census ready - Waiting for mission");
    PspOverlay_Rect(0, 260, 480, 12, 0xFF000000);
    PspOverlay_Text(4, 262, error ? 0xFF8080FF : 0xFFFFFFFF, text);
}

static void World_CensusFrameStart(int paused) {
    sCensusActive = 0;
    sCensusPaused = paused;
    if (paused) World_CensusSeal();
}

int World_CensusBegin(unsigned level, unsigned tick, unsigned phase, unsigned boss) {
    WorldCensusHeader* head;
    if (sCensusActive || sCensusPaused || sCensusError) return 0;
    if (sCensusWindow && (sCensusWindow->header.level != level || sCensusWindow->header.phase != phase ||
        sCensusWindow->header.boss != boss || tick < sCensusWindow->header.lastTick)) World_CensusSeal();
    if (!sCensusWindow) {
        for (unsigned i = 0; i < WC_WINDOWS; i++) {
            if (sCensusWindows[i].state == WC_FREE) {
                sCensusWindow = &sCensusWindows[i];
                break;
            }
        }
        if (!sCensusWindow) {
            sCensusDropped++;
            return 0;
        }
        sCensusWindow->state = WC_RECORDING;
        sCensusWindow->header = (WorldCensusHeader) { .sequence = ++sCensusSequence, .phase = phase, .boss = boss,
                                                      .firstTick = tick, .level = level };
        __builtin_memset(sCensusLookup, 0, sizeof(sCensusLookup));
    }

    head = &sCensusWindow->header;
    head->lastTick = tick;
    head->frames++;
    sCensusActive = 1;
    if (sCensusFrame++ % WC_STRIDE == 0) {
        head->sampled++;
        return 2;
    }
    return 1;
}

void World_CensusRecord(const WorldCensusKey* key, unsigned visits, int sampled, unsigned elapsed) {
    if (!sCensusActive) return;
    u32 hash = key->target ^ (key->target >> 11) ^ (key->source * 0x45d9f3bu) ^
               (key->outcome * 0x9e3779b9u) ^ key->geometry ^
               (key->otherH >> 8) ^ key->otherL ^ (key->material * 127u);
    unsigned slot = (hash ^ (hash >> 16)) & (ARRAY_COUNT(sCensusLookup) - 1);
    WorldCensusHeader* head = &sCensusWindow->header;
    WorldCensusRow* row;
    for (unsigned probe = 0; probe < 32; probe++) {
        unsigned index = sCensusLookup[slot];
        if (!index) {
            if (head->rows == WC_ROWS) break;
            row = &sCensusWindow->rows[head->rows++];
            *row = (WorldCensusRow) { *key, visits, sampled, elapsed };
            sCensusLookup[slot] = head->rows;
            return;
        }
        row = &sCensusWindow->rows[index - 1];
        if (row->key.target == key->target && row->key.source == key->source && row->key.outcome == key->outcome &&
            row->key.geometry == key->geometry && row->key.otherH == key->otherH &&
            row->key.otherL == key->otherL && row->key.material == key->material) {
            row->visits += visits;
            row->timed += sampled;
            row->us += elapsed;
            return;
        }
        slot = (slot + 1) & (ARRAY_COUNT(sCensusLookup) - 1);
    }
    head->droppedVisits += visits;
}

static void World_CensusFrameEnd(unsigned frontend, int presented) {
    if (!sCensusActive) {
        World_CensusSeal();
        return;
    }
    WorldCensusHeader* head = &sCensusWindow->header;
    head->frontUs += frontend;
    head->presented += presented != 0;
    head->overBudget += frontend > 16667;
    if (frontend > head->peakUs) {
        head->peakUs = frontend;
        head->peakTick = head->lastTick;
    }
    if (sCensusFrame == 1 || head->frames == WC_FRAMES || PspMenu_Visible()) World_CensusSeal();
    sCensusActive = 0;
}
