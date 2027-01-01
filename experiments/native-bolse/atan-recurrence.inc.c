#define ATAN_STEP(n) conv = ((f32) ((n) * (n)) * sq) / ((f32) (2 * (n) + 1) + conv)
    ATAN_STEP(24);
    ATAN_STEP(23);
    ATAN_STEP(22);
    ATAN_STEP(21);
    ATAN_STEP(20);
    ATAN_STEP(19);
    ATAN_STEP(18);
    ATAN_STEP(17);
    ATAN_STEP(16);
    ATAN_STEP(15);
    ATAN_STEP(14);
    ATAN_STEP(13);
    ATAN_STEP(12);
    ATAN_STEP(11);
    ATAN_STEP(10);
    ATAN_STEP(9);
    ATAN_STEP(8);
    ATAN_STEP(7);
    ATAN_STEP(6);
    ATAN_STEP(5);
    ATAN_STEP(4);
    ATAN_STEP(3);
    ATAN_STEP(2);
    ATAN_STEP(1);
#undef ATAN_STEP
