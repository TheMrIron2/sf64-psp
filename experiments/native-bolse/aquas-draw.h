#ifndef NATIVE_AQUAS_DRAW_H
#define NATIVE_AQUAS_DRAW_H

#include "sf64math.h"
extern unsigned int sceKernelGetSystemTimeLow(void);

#define AQ_DRAW_PHASES(X) \
    X(ACTORS, actors) X(EFFECTS, effects) X(VISIBILITY, visibility) \
    X(SKELETON, skeleton) X(LIMB_INDEX, limb_index) X(ANIMATION, animation) \
    X(OVERRIDE, override) X(POST_LIMB, post_limb) X(LIGHTING, lighting) \
    X(MULT, multiply) X(NEW, matrix_new) X(TRANSLATE, translate) X(ROTATE, rotate) \
    X(SCALE, scale) X(STACK, stack) X(COPY, matrix_copy) X(VECTOR, matrix_vector) \
    X(CONVERT, matrix_convert) X(RECORD, interpolation_record) X(COMMAND, command) \
    X(EXTRACT, ordered_extraction) X(TEXTURE, texture_scroll) X(ORIGIN, clock_control)

#define AQ_ENUM(id, name) AQ_DRAW_##id,
typedef enum { AQ_DRAW_PHASES(AQ_ENUM) AQ_DRAW_COUNT } AquasDrawPhase;
#undef AQ_ENUM

typedef struct {
    unsigned at, children;
    int phase;
} AquasDrawScope;

extern int gAquasDrawSample;
extern unsigned gAquasDrawAccounted;
void AquasDraw_Begin(unsigned tick);
void AquasDraw_End(unsigned drawUs, unsigned commands, unsigned matrices);
void AquasDraw_Close(AquasDrawScope* scope);
void AquasDraw_Multiply(const Matrix* left, const Matrix* right);

static inline AquasDrawScope AquasDraw_Open(AquasDrawPhase phase) {
    if (!gAquasDrawSample) return (AquasDrawScope) { .phase = -1 };
    return (AquasDrawScope) { sceKernelGetSystemTimeLow(), gAquasDrawAccounted, phase };
}

#define AQ_DRAW_SCOPE(phase) \
    AquasDrawScope aqScope __attribute__((cleanup(AquasDraw_Close))) = AquasDraw_Open(phase)
#define AQ_DRAW_WORK(phase, ...) do { AQ_DRAW_SCOPE(phase); __VA_ARGS__; } while (0)

#endif
