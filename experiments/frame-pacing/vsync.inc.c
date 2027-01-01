static void* sPacePendingBuffer;
static unsigned sPaceRequestVi;

int Pace_AcquireDrawBuffer(void) {
    unsigned waits = 0;
    int result = 0;
    void* current = NULL;

    if (sPacePendingBuffer == NULL) return 1;

    unsigned drawBuffer = (unsigned) sceGeEdramGetAddr() + sDrawBufferOffset;
    PACE_EVENT(PACE_ACQUIRE_BEGIN, (unsigned) sPacePendingBuffer, drawBuffer, sPaceRequestVi, 0, 0);
    for (;;) {
        int stride, format;

        result = sceDisplayGetFrameBuf(&current, &stride, &format, PSP_DISPLAY_SETBUF_IMMEDIATE);
        if (result == 0 && current == sPacePendingBuffer &&
            ((unsigned) current & 0x1fffffffU) != (drawBuffer & 0x1fffffffU) &&
            sceDisplayGetVcount() != sPaceRequestVi) {
            sPacePendingBuffer = NULL;
            break;
        }
        if (waits == 2) break;
        if (waits == 1) {
            sPaceRequestVi = sceDisplayGetVcount();
            result = sceDisplaySetFrameBuf(sPacePendingBuffer, PSP_GU_FRAMEBUFFER_WIDTH,
                                           PSP_DISPLAY_PIXEL_FORMAT_565, PSP_DISPLAY_SETBUF_NEXTFRAME);
            if (result < 0) break;
        }
        waits++;
        result = sceDisplayWaitVblankStart();
        if (result < 0) break;
    }
    PACE_EVENT(PACE_ACQUIRE_END, waits, sPacePendingBuffer == NULL, (unsigned) current, result, sceDisplayGetVcount());
    return sPacePendingBuffer == NULL;
}
