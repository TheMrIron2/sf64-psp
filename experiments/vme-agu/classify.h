typedef struct {
    unsigned x, y;
} Command;

// Only accept scratch traffic below the first dry channel
static int scratch(unsigned addr, unsigned bytes) {
    return addr >= 0x450 && addr < 0x990 && bytes <= 0x990 - addr;
}

static int independent(Command cmd, unsigned* in, unsigned* out, unsigned* size) {
    unsigned a = cmd.x & 65535, b = cmd.y >> 16, c = cmd.y & 65535;
    unsigned f = cmd.x >> 16 & 255, n = (*size + 31) & ~31u;
    switch (cmd.x >> 24) {
        case 8:
            *in = a;
            *out = b;
            *size = c;
            return 1;
        case 1:
            return n && scratch(*in, n / 32 * (f & 4 ? 5 : 9)) && scratch(*out, n + 32);
        case 5:
            return !(f & 2) && n && scratch(*in - 24, 2*n + 56) && scratch(*out, n);
        case 2:
            return !b && scratch(a, (c+15) & ~15u);
        case 10:
            return scratch(a, (c+15) & ~15u) && scratch(b, (c+15) & ~15u);
        case 17:
            return a && scratch(b, 4*((a+7) & ~7u)) && scratch(c, 2*((a+7) & ~7u));
        case 20:
            return scratch(a, 16*f);
        case 0: case 11: case 15: case 18: case 22:
            return 1;
        default:
            return 0;
    }
}

static int compatible(Command cmd, unsigned length, unsigned allowed) {
    return cmd.y == 0x99b1c9e1 && (cmd.x & ~allowed) == (0x13450000 | (length << 8));
}

// Return the span ending immediately after the final compatible voice
int span(const Command* list, int count, unsigned length, unsigned allowed) {
    unsigned in = 0, out = 0, size = 0;
    int end = 0;
    for (int i = 0; i < count; ++i) {
        Command cmd = list[i];
        if (cmd.x >> 24 == 19) {
            if (!compatible(cmd, length, allowed)) break;
            end = i+1;
        } else if (!independent(cmd, &in, &out, &size)) break;
    }
    return end;
}
