#ifndef CONTROLLER_STICK_H
#define CONTROLLER_STICK_H

static inline int Controller_ApplyStickDeadZone(int axis) {
    int magnitude = (axis < 0 ? -axis : axis) - 16;

    if (magnitude <= 0) {
        return 0;
    }
    if (magnitude > 60) {
        magnitude = 60;
    }
    return axis < 0 ? -magnitude : magnitude;
}

#endif
