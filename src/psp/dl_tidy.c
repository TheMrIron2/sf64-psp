#include "src/psp/dl_tidy.h"
#include "src/psp/command_source.h"
#include "src/psp/renderer.h"
#include "src/psp/zoness_water_cull.h"
#include <stdint.h>

// state commands wait until something draws and only the ones that change the state are written back
// a command that is not understood is kept in place and forgets what was known

enum {
    TIDY_CALL = 0x0600,
    TIDY_JUMP = 0x0601,
    TIDY_STATES = 16,
    TIDY_LISTS = 256,
    TIDY_LIST_COMMANDS = 4096,
    TIDY_LIST_DEPTH = 3,
    TIDY_COMBINE = 1,
    TIDY_TEXTURE = 2,
    // commands that wait for a draw
    TIDY_STATE = 1,
    TIDY_FOG_COLOR = 2,
    TIDY_FOG_RANGE = 4,
    TIDY_PRIM = 8,
    TIDY_ENV = 16,
    TIDY_LIGHT_BLOCK = 32,
    TIDY_MATRIX = 64,
};

#define TIDY_LOAD ((u32) PSP_RENDERER_DL_OP_MTXF << 24 | (G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW) << 16 | sizeof(Mtx))
#define TIDY_LIGHTS ((u32) (u8) G_MOVEWORD << 24 | G_MWO_NUMLIGHT << 8 | G_MW_NUMLIGHT)
#define TIDY_FOG ((u32) (u8) G_MOVEWORD << 24 | G_MWO_FOG << 8 | G_MW_FOG)
#define TIDY_LIGHT(i) ((u32) (u8) G_MOVEMEM << 24 | (u32) (G_MV_L0 + (i) * 2) << 16 | sizeof(Light))

typedef struct {
    u32 geometry, geometryKnown;
    u32 low, lowKnown;
    u32 high, highKnown;
    u32 combine[2], texture[2];
    u32 known;
} TidyState;

typedef struct {
    Gfx* out;
    // what the kept commands have set and what the next draw needs
    TidyState current, wanted;
    Gfx states[TIDY_STATES];
    // the last setup among the waiting commands
    u32 stateCount, setupAt;
    Gfx fog[2], prim, env, matrix;
    Gfx fogCurrent[2], primCurrent, envCurrent, matrixCurrent;
    const Light* lights;
    const Light* lightsCurrent;
    u32 pending;
} Tidy;

typedef struct {
    const Gfx* list;
    u8 plain;
    u8 clobbers;
    TidyState delta;
} TidyList;

static TidyState sTidySetups[SETUPDL_MAX];
static TidyList sTidyLists[TIDY_LISTS];
static int sTidyReady;

static u32 tidy_mask(u32 w0) {
    u32 length = w0 & 0xFF;

    return (length >= 32 ? 0xFFFFFFFFu : (1u << length) - 1) << (w0 >> 8 & 0xFF);
}

static int tidy_apply(TidyState* state, const Gfx* cmd) {
    const u32 w0 = cmd->words.w0, w1 = cmd->words.w1;
    u32 mask;

    switch (w0 >> 24) {
        case (u8) G_SETGEOMETRYMODE:
            state->geometry |= w1;
            state->geometryKnown |= w1;
            return 1;
        case (u8) G_CLEARGEOMETRYMODE:
            state->geometry &= ~w1;
            state->geometryKnown |= w1;
            return 1;
        case (u8) G_SETOTHERMODE_L:
            mask = tidy_mask(w0);
            state->low = (state->low & ~mask) | (w1 & mask);
            state->lowKnown |= mask;
            return 1;
        case (u8) G_SETOTHERMODE_H:
            mask = tidy_mask(w0);
            state->high = (state->high & ~mask) | (w1 & mask);
            state->highKnown |= mask;
            return 1;
        case (u8) G_SETCOMBINE:
            state->combine[0] = w0;
            state->combine[1] = w1;
            state->known |= TIDY_COMBINE;
            return 1;
        case (u8) G_TEXTURE:
            state->texture[0] = w0;
            state->texture[1] = w1;
            state->known |= TIDY_TEXTURE;
            return 1;
        case (u8) G_RDPPIPESYNC:
            return 1;
    }
    return 0;
}

static void tidy_apply_setup(TidyState* state, const TidyState* setup) {
    state->geometry = (state->geometry & ~setup->geometryKnown) | setup->geometry;
    state->geometryKnown |= setup->geometryKnown;
    state->low = (state->low & ~setup->lowKnown) | setup->low;
    state->lowKnown |= setup->lowKnown;
    state->high = (state->high & ~setup->highKnown) | setup->high;
    state->highKnown |= setup->highKnown;
    if (setup->known & TIDY_COMBINE) {
        state->combine[0] = setup->combine[0];
        state->combine[1] = setup->combine[1];
    }
    if (setup->known & TIDY_TEXTURE) {
        state->texture[0] = setup->texture[0];
        state->texture[1] = setup->texture[1];
    }
    state->known |= setup->known;
}

static void tidy_prepare(void) {
    u32 i, j;

    for (i = 0; i < SETUPDL_MAX; i++) {
        for (j = 0; tidy_apply(&sTidySetups[i], &gRcpSetupDLs[i][j]); j++) {}
    }
    sTidyReady = 1;
}

static const TidyState* tidy_setup(u32 address) {
    u32 offset = address - (u32) (uintptr_t) gRcpSetupDLs;

    if (offset >= sizeof(gRcpSetupDLs) || offset % sizeof(gRcpSetupDLs[0])) return NULL;
    return &sTidySetups[offset / sizeof(gRcpSetupDLs[0])];
}

// static lists with known state deltas let the pass keep fog lights and unchanged setup state
static int tidy_scan(const Gfx* list, u32 depth, TidyState* delta, u8* clobbers) {
    u32 i;

    for (i = 0; i < TIDY_LIST_COMMANDS; i++) {
        const Gfx* cmd = &list[i];

        switch (cmd->words.w0 >> 24) {
            case (u8) G_ENDDL:
                return 1;
            case (u8) G_DL: {
                const TidyState* setup;

                if (cmd->words.w0 >> 16 != TIDY_CALL) return 0;
                setup = cmd->words.w0 & 0xFFFF ? NULL : tidy_setup(cmd->words.w1);
                if (setup) {
                    tidy_apply_setup(delta, setup);
                    break;
                }
                if (depth == TIDY_LIST_DEPTH ||
                    !tidy_scan((const Gfx*) (uintptr_t) cmd->words.w1, depth + 1, delta, clobbers)) {
                    return 0;
                }
                break;
            }
            case (u8) G_VTX:
            case (u8) G_TRI1:
            case (u8) G_TRI2:
            case (u8) G_SETTIMG:
            case (u8) G_SETTILE:
            case (u8) G_SETTILESIZE:
            case (u8) G_LOADTILE:
            case (u8) G_LOADBLOCK:
            case (u8) G_LOADTLUT:
            case (u8) G_RDPPIPESYNC:
            case (u8) G_RDPLOADSYNC:
            case (u8) G_RDPTILESYNC:
            case (u8) G_RDPFULLSYNC:
                break;
            case (u8) G_SETPRIMCOLOR:
                *clobbers |= TIDY_PRIM;
                break;
            case (u8) G_SETENVCOLOR:
                *clobbers |= TIDY_ENV;
                break;
            default:
                if (!tidy_apply(delta, cmd)) return 0;
                break;
        }
    }
    return 0;
}

static const TidyList* tidy_plain(const Gfx* list) {
    extern u8 _edata[];
    TidyList* entry = &sTidyLists[((uintptr_t) list >> 3 ^ (uintptr_t) list >> 11) & (TIDY_LISTS - 1)];

    // lists built while the game runs can change
    if ((uintptr_t) list >= (uintptr_t) _edata || (uintptr_t) list & 3 || !list) return NULL;
    if (entry->list != list) {
        entry->list = list;
        entry->clobbers = 0;
        __builtin_memset(&entry->delta, 0, sizeof(entry->delta));
        entry->plain = (u8) tidy_scan(list, 0, &entry->delta, &entry->clobbers);
    }
    return entry->plain ? entry : NULL;
}

static int tidy_same(const Gfx* a, const Gfx* b) {
    return a->words.w0 == b->words.w0 && a->words.w1 == b->words.w1;
}

static const Light* tidy_light(const Light* first, u32 index) {
    const Lights7* block = (const Lights7*) ((const u8*) first - __builtin_offsetof(Lights7, l));

    return index < 7 ? &block->l[index] : (const Light*) &block->a;
}

static const Light* tidy_light_block(const Gfx* cmd, const Gfx* end) {
    const Light* first;
    u32 i;

    if (end - cmd < 9 || cmd->words.w1 != NUML(NUMLIGHTS_7)) return NULL;
    first = (const Light*) (uintptr_t) cmd[1].words.w1;
    if (!first || (uintptr_t) first & 7) return NULL;
    for (i = 0; i < 8; i++) {
        if (cmd[i + 1].words.w0 != TIDY_LIGHT(i) || cmd[i + 1].words.w1 != (uintptr_t) tidy_light(first, i)) return NULL;
    }
    return first;
}

static int tidy_same_lights(const Light* a, const Light* b) {
    u32 i;

    if (a == b) return 1;
    if (!a || !b) return 0;
    for (i = 0; i < 8; i++) {
        const Light* left = tidy_light(a, i);
        const Light* right = tidy_light(b, i);

        if (left->l.col[0] != right->l.col[0] || left->l.col[1] != right->l.col[1] ||
            left->l.col[2] != right->l.col[2]) {
            return 0;
        }
        if (i < 7 && (left->l.dir[0] != right->l.dir[0] || left->l.dir[1] != right->l.dir[1] ||
                      left->l.dir[2] != right->l.dir[2])) {
            return 0;
        }
    }
    return 1;
}

static int tidy_same_state(const TidyState* a, const TidyState* b) {
    const u32* left = (const u32*) a;
    const u32* right = (const u32*) b;
    u32 i, differs = 0;

    for (i = 0; i < sizeof(*a) / sizeof(u32); i++) differs |= left[i] ^ right[i];
    return !differs;
}

static void tidy_states(Tidy* tidy) {
    u32 i = 0;

    if (!tidy_same_state(&tidy->current, &tidy->wanted)) {
        if (tidy->setupAt) {
            TidyState last = tidy->current;

            // the last setup often replaces everything before it
            tidy_apply_setup(&last, tidy_setup(tidy->states[tidy->setupAt].words.w1));
            for (i = tidy->setupAt + 1; i < tidy->stateCount; i++) tidy_apply(&last, &tidy->states[i]);
            i = tidy_same_state(&last, &tidy->wanted) ? tidy->setupAt : 0;
        }
        for (; i < tidy->stateCount; i++) *tidy->out++ = tidy->states[i];
        tidy->current = tidy->wanted;
    }
    tidy->stateCount = tidy->setupAt = 0;
}

static void tidy_wait(Tidy* tidy, const Gfx* cmd, const TidyState* setup) {
    if (tidy->stateCount == TIDY_STATES) tidy_states(tidy);
    if (setup) {
        tidy->setupAt = tidy->stateCount;
        tidy_apply_setup(&tidy->wanted, setup);
    } else {
        tidy_apply(&tidy->wanted, cmd);
    }
    tidy->states[tidy->stateCount++] = *cmd;
    tidy->pending |= TIDY_STATE;
}

#define TIDY_FLUSH(bit, value, last)                                \
    if ((tidy->pending & (bit)) && !tidy_same(&(value), &(last))) { \
        last = value;                                               \
        *tidy->out++ = value;                                       \
    }

// the matrix comes last so it stays next to the mesh
static void tidy_flush_pending(Tidy* tidy) {
    u32 i;

    if (tidy->stateCount) tidy_states(tidy);
    TIDY_FLUSH(TIDY_FOG_COLOR, tidy->fog[0], tidy->fogCurrent[0]);
    TIDY_FLUSH(TIDY_FOG_RANGE, tidy->fog[1], tidy->fogCurrent[1]);
    TIDY_FLUSH(TIDY_PRIM, tidy->prim, tidy->primCurrent);
    TIDY_FLUSH(TIDY_ENV, tidy->env, tidy->envCurrent);
    if (tidy->pending & TIDY_LIGHT_BLOCK) {
        if (!tidy_same_lights(tidy->lights, tidy->lightsCurrent)) {
            tidy->out->words.w0 = TIDY_LIGHTS;
            tidy->out++->words.w1 = NUML(NUMLIGHTS_7);
            for (i = 0; i < 8; i++) {
                tidy->out->words.w0 = TIDY_LIGHT(i);
                tidy->out++->words.w1 = (uintptr_t) tidy_light(tidy->lights, i);
            }
            tidy->lightsCurrent = tidy->lights;
        }
    }
    TIDY_FLUSH(TIDY_MATRIX, tidy->matrix, tidy->matrixCurrent);
    tidy->pending = 0;
}

static inline void tidy_flush(Tidy* tidy) {
    if (tidy->pending) tidy_flush_pending(tidy);
}

static void tidy_forget(Tidy* tidy) {
    static const Gfx nothing;

    __builtin_memset(&tidy->current, 0, sizeof(tidy->current));
    tidy->wanted = tidy->current;
    // no command that waits is all zero
    tidy->fogCurrent[0] = tidy->fogCurrent[1] = tidy->primCurrent = tidy->envCurrent = tidy->matrixCurrent = nothing;
    tidy->lightsCurrent = NULL;
}

Gfx* PspDisplayList_Tidy(Gfx* first, Gfx* end) {
    Tidy tidy;
    Gfx* in = first;

    if (!sTidyReady) tidy_prepare();
    __builtin_memset(&tidy, 0, sizeof(tidy));
    tidy.out = first;
    while (in < end) {
        // writing back never passes the command being read
        const Gfx cmd = *in;
        const TidyState* setup;

        switch (cmd.words.w0 >> 24) {
            case (u8) G_RDPPIPESYNC:
                *tidy.out++ = cmd;
                in++;
                continue;
            case PSP_RENDERER_DL_OP_MTXF:
                if (cmd.words.w0 != TIDY_LOAD) break;
                tidy.matrix = cmd;
                tidy.pending |= TIDY_MATRIX;
                in++;
                continue;
            case (u8) G_SETPRIMCOLOR:
                tidy.prim = cmd;
                tidy.pending |= TIDY_PRIM;
                in++;
                continue;
            case (u8) G_SETENVCOLOR:
                tidy.env = cmd;
                tidy.pending |= TIDY_ENV;
                in++;
                continue;
            case (u8) G_SETFOGCOLOR:
                tidy.fog[0] = cmd;
                tidy.pending |= TIDY_FOG_COLOR;
                in++;
                continue;
            case (u8) G_MOVEWORD:
                if (cmd.words.w0 == TIDY_FOG) {
                    tidy.fog[1] = cmd;
                    tidy.pending |= TIDY_FOG_RANGE;
                    in++;
                    continue;
                }
                if (cmd.words.w0 == TIDY_LIGHTS) {
                    const Light* lights = tidy_light_block(in, end);

                    if (lights) {
                        tidy.lights = lights;
                        tidy.pending |= TIDY_LIGHT_BLOCK;
                        in += 9;
                        continue;
                    }
                }
                break;
            case (u8) G_NOOP:
                if (PSP_COMMAND_SOURCE_TAG_MATCH(cmd.words.w1)) {
                    *tidy.out++ = cmd;
                    in++;
                    continue;
                }
                break;
            case (u8) G_DL:
                if (cmd.words.w0 >> 16 != TIDY_CALL) break;
                setup = cmd.words.w0 & 0xFFFF ? NULL : tidy_setup(cmd.words.w1);
                if (setup) {
                    tidy_wait(&tidy, &cmd, setup);
                    in++;
                    continue;
                }
                tidy_flush(&tidy);
                {
                    const TidyList* info = tidy_plain((const Gfx*) (uintptr_t) cmd.words.w1);

                    if (!info) {
                        tidy_forget(&tidy);
                    } else {
                        static const Gfx nothing;

                        tidy_apply_setup(&tidy.current, &info->delta);
                        tidy.wanted = tidy.current;
                        if (info->clobbers & TIDY_PRIM) tidy.primCurrent = nothing;
                        if (info->clobbers & TIDY_ENV) tidy.envCurrent = nothing;
                    }
                }
                *tidy.out++ = cmd;
                in++;
                continue;
            case (u8) G_TRI1:
            case (u8) G_TRI2:
            case (u8) G_VTX:
            case (u8) G_SETTIMG:
            case (u8) G_SETTILE:
            case (u8) G_SETTILESIZE:
            case (u8) G_LOADBLOCK:
            case (u8) G_LOADTLUT:
            case (u8) G_RDPLOADSYNC:
            case (u8) G_RDPTILESYNC:
            case (u8) G_TEXRECT:
            case (u8) G_RDPHALF_1:
            case (u8) G_RDPHALF_2:
                tidy_flush(&tidy);
                *tidy.out++ = cmd;
                in++;
                continue;
            case (u8) G_SETGEOMETRYMODE:
            case (u8) G_CLEARGEOMETRYMODE:
            case (u8) G_SETOTHERMODE_L:
            case (u8) G_SETOTHERMODE_H:
            case (u8) G_SETCOMBINE:
            case (u8) G_TEXTURE:
                tidy_wait(&tidy, &cmd, NULL);
                in++;
                continue;
        }
        tidy_flush(&tidy);
        // the radar and water groups count the commands after them and a jump leaves this list
        if (cmd.words.w0 >> 16 == TIDY_JUMP || (cmd.words.w0 >> 24 == (u8) G_NOOP &&
                                                (cmd.words.w1 & 0xFFFF0000u) == PSP_RENDERER_DL_RADAR_TAG)) {
            break;
        }
        if (PSP_WATER_GROUP_MARKER_MATCH(cmd.words.w0)) {
            u32 count = (cmd.words.w0 & 0xFF) + 1;

            tidy_forget(&tidy);
            while (count-- && in < end) *tidy.out++ = *in++;
            continue;
        }
        tidy_forget(&tidy);
        *tidy.out++ = cmd;
        in++;
    }
    while (in < end) *tidy.out++ = *in++;
    // later commands can rely on the state at the end
    tidy_flush(&tidy);
    return tidy.out;
}
