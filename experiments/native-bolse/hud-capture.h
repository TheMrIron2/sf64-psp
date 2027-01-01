#ifndef SF64_NATIVE_HUD_CAPTURE_H
#define SF64_NATIVE_HUD_CAPTURE_H

typedef struct {
    unsigned rectangles, sprites, glyphs, commands, draws;
    unsigned rectUs, emitUs, stateUs, lookupUs, convertUs, flushUs, atlasUs, prepares, converts;
    unsigned largestUploadUs, largestUpload, gePrimitives, stripRows;
} HudCapture;

extern HudCapture gHudCapture;
extern int gHudCaptureEnabled, gHudDetailed, gHudNative;
extern unsigned gHudCaptureTick;

#endif
