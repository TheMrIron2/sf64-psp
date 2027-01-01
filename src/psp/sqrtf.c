#include <math.h>

// newlib takes square roots in software
float sqrtf(float x) {
    float root;

    __asm__("sqrt.s %0, %1" : "=f"(root) : "f"(x));
    return root;
}
