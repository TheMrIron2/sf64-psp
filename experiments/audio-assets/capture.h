#include <stdio.h>
extern unsigned decodeInfo[256][4], decodeCount;
static unsigned samples[65536][6], sampleCount, overflow;
static unsigned char dump[1024*1024];
static unsigned used;

static void append_input(const void* ptr, unsigned n) {
    if (n > sizeof(dump)-used) {
        overflow = 1;
        return;
    }
    __builtin_memcpy(dump+used, ptr, n);
    used += n;
}

static void capture_inputs(const Acmd* list, unsigned count) {
    append_input(&serial, 4);
    append_input(&count, 4);
    append_input(list, count*8);
    for (unsigned i = 0; i < count; ++i) {
        unsigned w = list[i].words.w0, bytes = 0;
        switch (w >> 24) {
            case A_ADPCM: case A_RESAMPLE: case A_SETLOOP: case A_S8DEC: bytes = 32; break;
            case A_FILTER: bytes = ((w >> 16) & 255) > A_INIT ? 16 : 32; break;
            case A_LOADADPCM: bytes = w & 0xffffff; break;
            case A_LOADBUFF: bytes = psp_audio_me_command_dma_size(w); break;
        }
        append_input(&bytes, 4);
        if (bytes) append_input((void*)list[i].words.w1, bytes);
    }
}

static void capture_costs(unsigned count) {
    if (count != decodeCount || sampleCount+count > 65536) {
        overflow = 1;
        return;
    }
    for (unsigned i = 0; i < count; ++i) {
        unsigned* row = samples[sampleCount++];
        row[0] = serial;
        row[1] = COSTS[i];
        for (unsigned j = 0; j < 4; ++j) row[2+j] = decodeInfo[i][j];
    }
}

void capture_save(void) {
    FILE* fp = fopen("host0:/samples.bin", "wb");
    if (!fp) return;
    fwrite(&overflow, 4, 1, fp);
    fwrite(samples, sizeof(samples[0]), sampleCount, fp);
    fclose(fp);
    fp = fopen("host0:/commands.bin", "wb");
    if (!fp) return;
    fwrite(dump, 1, used, fp);
    fclose(fp);
}
