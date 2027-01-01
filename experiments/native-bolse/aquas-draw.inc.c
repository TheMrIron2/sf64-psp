#include "experiments/native-bolse/aquas-draw.h"
#include <n64psp/math.h>

#define AQ_DRAW_SAMPLES 32
#define AQ_MULT_SAMPLES_PER_TICK 8

typedef struct {
    unsigned tick, total, commands, matrices;
    unsigned times[AQ_DRAW_COUNT], calls[AQ_DRAW_COUNT];
    unsigned aligned[4], overlap;
} AquasDrawRow;

typedef struct {
    n64psp_mat4f left, right;
    unsigned offset;
} AquasMultiplyInput;

int gAquasDrawSample;
unsigned gAquasDrawAccounted;
static AquasDrawRow sDrawRows[AQ_DRAW_SAMPLES];
static unsigned sDrawCount, sMultiplyCount, sMultiplyAtStart;
static AquasMultiplyInput sMultiply[AQ_DRAW_SAMPLES * AQ_MULT_SAMPLES_PER_TICK];

void AquasDraw_Begin(unsigned tick) {
    gAquasDrawSample = gAquasMode == 'a' && tick >= AQ_FIRST && tick <= AQ_LAST &&
                       (tick - AQ_FIRST) % 7 == 0 && sDrawCount < AQ_DRAW_SAMPLES;
    if (gAquasDrawSample) {
        sDrawRows[sDrawCount].tick = tick;
        gAquasDrawAccounted = 0;
        sMultiplyAtStart = sMultiplyCount;
    }
}

static void AquasDraw_ClockControl(void) {
    AQ_DRAW_SCOPE(AQ_DRAW_ORIGIN);
    __asm__ volatile("" ::: "memory");
}

void AquasDraw_End(unsigned drawUs, unsigned commands, unsigned matrices) {
    if (!gAquasDrawSample) return;
    AquasDrawRow* row = &sDrawRows[sDrawCount];
    row->total = drawUs;
    row->commands = commands;
    row->matrices = matrices;
    for (unsigned i = 0; i < 128; i++) AquasDraw_ClockControl();
    sDrawCount++;
    gAquasDrawSample = 0;
}

void AquasDraw_Close(AquasDrawScope* scope) {
    if (scope->phase < 0) return;
    unsigned elapsed = sceKernelGetSystemTimeLow() - scope->at;
    unsigned child = gAquasDrawAccounted - scope->children;
    unsigned exclusive = elapsed > child ? elapsed - child : 0;
    AquasDrawRow* row = &sDrawRows[sDrawCount];
    row->times[scope->phase] += exclusive;
    row->calls[scope->phase]++;
    gAquasDrawAccounted += exclusive;
}

void AquasDraw_Multiply(const Matrix* left, const Matrix* right) {
    uintptr_t a = (uintptr_t)left, b = (uintptr_t)right;
    unsigned alignment = (a % 16 != 0) | ((b % 16 != 0) << 1);
    AquasDrawRow* row = &sDrawRows[sDrawCount];
    row->aligned[alignment]++;
    if (a < b + sizeof(*right) && b < a + sizeof(*left)) {
        row->overlap++;
        return;
    }
    if (sMultiplyCount - sMultiplyAtStart < AQ_MULT_SAMPLES_PER_TICK) {
        AquasMultiplyInput* input = &sMultiply[sMultiplyCount++];
        __builtin_memcpy(&input->left, left, sizeof(*left));
        __builtin_memcpy(&input->right, right, sizeof(*right));
        input->offset = b % 16;
    }
}

static void AquasDraw_MultiplyStaged(n64psp_mat4f* out, const Matrix* right) {
    n64psp_mat4f aligned;
    __builtin_memcpy(&aligned, right, sizeof(aligned));
    n64psp_mat4f_mul(out, out, &aligned);
}

static void AquasDraw_SaveMultiply(FILE* file) {
    unsigned matrixDiff = 0, elementDiff = 0;
    unsigned elapsed[3] = {0};
    unsigned batches = 0;
    for (unsigned i = 0; i < sMultiplyCount; i++) {
        const AquasMultiplyInput* input = &sMultiply[i];
        n64psp_mat4f reference = input->left, result = input->left;
        Matrix_Mult((Matrix*)&reference, (Matrix*)&input->right, MTXF_APPLY);
        n64psp_mat4f_mul(&result, &result, &input->right);
        matrixDiff += __builtin_memcmp(&reference, &result, sizeof(result)) != 0;
        for (unsigned j = 0; j < 4; j++) {
            for (unsigned k = 0; k < 4; k++) {
                elementDiff += __builtin_memcmp(&reference.m[j][k], &result.m[j][k], sizeof(float)) != 0;
            }
        }
        if (!input->offset) continue;
        enum { REPEATS = 32 };
        n64psp_mat4f work[REPEATS];
        unsigned char storage[sizeof(Matrix) + 16] __attribute__((aligned(16)));
        Matrix* unaligned = (Matrix*)(storage + input->offset);
        __builtin_memcpy(unaligned, &input->right, sizeof(*unaligned));
        for (unsigned arm = 0; arm < 3; arm++) {
            unsigned mode = (arm + batches) % 3;
            for (unsigned j = 0; j < REPEATS; j++) work[j] = input->left;
            unsigned start = sceKernelGetSystemTimeLow();
            switch (mode) {
                case 0:
                    for (unsigned j = 0; j < REPEATS; j++) Matrix_Mult((Matrix*)&work[j], unaligned, MTXF_APPLY);
                    break;
                case 1:
                    for (unsigned j = 0; j < REPEATS; j++) AquasDraw_MultiplyStaged(&work[j], unaligned);
                    break;
                case 2:
                    for (unsigned j = 0; j < REPEATS; j++) n64psp_mat4f_mul(&work[j], &work[j], &input->right);
                    break;
            }
            elapsed[mode] += sceKernelGetSystemTimeLow() - start;
        }
        batches++;
    }
    fprintf(file, "samples,matrix_bit_differences,element_bit_differences,calls_per_arm,scalar_us,staged_us,aligned_us\n");
    fprintf(file, "%u,%u,%u,%u,%u,%u,%u\n", sMultiplyCount, matrixDiff, elementDiff, batches * 32,
            elapsed[0], elapsed[1], elapsed[2]);
}

static void AquasDraw_Save(void) {
    static const char* const names[] = {
#define AQ_NAME(id, name) #name,
        AQ_DRAW_PHASES(AQ_NAME)
#undef AQ_NAME
    };
    FILE* file = fopen("host0:/aquas-draw.csv", "w");
    if (!file) return;
    fputs("tick,draw_us,commands,matrices,phase,calls,exclusive_us,aligned,left_unaligned,right_unaligned,both_unaligned,overlap\n", file);
    for (unsigned i = 0; i < sDrawCount; i++) {
        const AquasDrawRow* row = &sDrawRows[i];
        for (unsigned p = 0; p < AQ_DRAW_COUNT; p++) {
            int mult = p == AQ_DRAW_MULT;
            fprintf(file, "%u,%u,%u,%u,%s,%u,%u,%u,%u,%u,%u,%u\n", row->tick, row->total, row->commands,
                    row->matrices, names[p], row->calls[p], row->times[p], mult ? row->aligned[0] : 0,
                    mult ? row->aligned[1] : 0, mult ? row->aligned[2] : 0, mult ? row->aligned[3] : 0,
                    mult ? row->overlap : 0);
        }
    }
    fclose(file);
    file = fopen("host0:/aquas-multiply.csv", "w");
    if (!file) return;
    AquasDraw_SaveMultiply(file);
    fclose(file);
}
