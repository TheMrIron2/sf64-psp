static int transfer(void* local, u32 offset, u32 n, u32 ctrl) {
    u32 start = ticks();
    if (STATUS & 0xa00) return 1;
    hw(0x440ff010) = ((u32)local & 0x1fffffff) | 0x40000000;
    hw(0x440ff014) = (n - 1) << 16;
    hw(0x440ff018) = offset;
    hw(0x440ff020) = (ctrl & 2) ? 2 : 4;
    hw(0x440ff024) = 7;
    hw(0x440ff028) = 0x10000 | (n / 8);
    CONTROL = ctrl;
    SYNC();
    for (int i = 0; i < 8192; ++i) {
        u32 status = STATUS;
        if ((status & 0x800) || ticks() - start > 1000000) break;
        if (!(status & 0x200)) {
            STATUS = 0x82;
            SYNC();
            return STATUS & 0xa00;
        }
    }
    return 1;
}
