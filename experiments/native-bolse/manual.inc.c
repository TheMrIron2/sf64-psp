#include "experiments/native-bolse/world.h"
int gWorldMode = 1;
int World_Gu(void) { return PspGfxBackend_IsGu(); }
WorldStats gWorldStats;

void World_Status(int active, u32 w0, u32 w1, int setup, u32 base) {
    static u32 seenW0[128], seenW1[128];
    static unsigned count;
    static int status = -1;
    static int wroteBase;
    int fresh = 0;
    if (!active) {
        unsigned i;
        for (i = 0; i < count; i++)
            if (seenW0[i] == w0 && seenW1[i] == w1) break;
        if (i == count && count < 128) {
            seenW0[i] = w0;
            seenW1[i] = w1;
            count++;
            fresh = 1;
        }
    }
    if (status != active || fresh) {
        FILE* file = fopen("native-bolse-fallback.log", "a");
        if (file) {
            if (!wroteBase) {
                fprintf(file, "setup table %08lx\n", (unsigned long)base);
                wroteBase = 1;
            }
            fprintf(file, "%s command %08lx %08lx setup %d\n",
                    active ? "native" : "fallback",
                    (unsigned long)w0, (unsigned long)w1, setup);
            fclose(file);
        }
        status = active;
    }
}
