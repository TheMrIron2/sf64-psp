#ifndef NATIVE_AQUAS_CAPTURE_H
#define NATIVE_AQUAS_CAPTURE_H

enum { AQ_FIRST = 3740, AQ_LAST = 3890, AQ_CAPACITY = 700 };

typedef struct {
    unsigned id, vi, tick, simulation, renderOnly, due, missed, simVIs, presentVIs;
    unsigned vblank, game, draw, controller, taskWait, prepare, audio, work;
} AquasWake;

typedef struct {
    unsigned sampled, ordered, fallback, state, setupMatrix, clip, prepare, mesh, particle, texture;
    unsigned setups, particleDraws, particles, largestBatch;
    unsigned foldedUs, matrixUs, dynamicUs, materialUs, restoreUs, reusedSetups, fastSetups, fastMatrices;
} AquasNative;

extern volatile int gAquasMode;
extern AquasWake gAquasWake, gAquasDispatch, gAquasWakes[AQ_CAPACITY];
extern volatile unsigned gAquasWakeCount, gAquasMEWaitCount, gAquasMEWaitUs;
extern AquasNative gAquasNative;
extern unsigned gAquasGameDraw;

#endif
