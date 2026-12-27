// draws pairs of a matrix and a retained mesh in one loop because nothing between them can change the state
// each mesh keeps what it needs on a single cache line

enum {
    CHAIN_LEAVES = 512,
    CHAIN_SPANS = 1024,
    CHAIN_KEYS = 64,
    CHAIN_EXITS = 4,
    CHAIN_BATCH_MIN = 3,
    CHAIN_BATCH_MAX = 32,
    CHAIN_BATCH_INDICES = 12,
};

typedef enum {
    CHAIN_LIT,
    CHAIN_POS_UV,
    CHAIN_DECAL,
    CHAIN_COLOR,
} PspChainKind;

// the state that decides how a mesh is drawn
typedef struct {
    u32 otherModeL, otherModeH;
    s32 scaleS, scaleT;
    u32 combine, kind, tinted, white, envBlend;
} PspChainKey;

typedef struct {
    const void* vertices;
    const u16* indices;
    u32 count;
    PspGfxTextureHandle texture;
    PspGfxGuMeshUv uv;
    u8 textureEnv, alphaTest, blend, pointFilter, wrapS, wrapT, premultiplied;
} __attribute__((aligned(64))) PspChainSpan;

typedef struct {
    const Gfx* list;
    u32 key;
    float center[3];
    float extent[3];
    const PspChainSpan* spans;
    const n64psp_mesh_material* exit;
    // only set for textures blended between two colours
    u32 envRgb, primRgb;
    u16 spanCount;
    u16 commands;
    s16 uvOrigin[2];
} __attribute__((aligned(64))) PspChainLeaf;

#define CHAIN_SLOT(list) (((uintptr_t) (list) >> 3 ^ (uintptr_t) (list) >> 12) & (CHAIN_LEAVES - 1))
#define CHAIN_LEAF_SLOT(list, keyId) ((CHAIN_SLOT(list) ^ ((keyId) * 73U)) & (CHAIN_LEAVES - 1))
static PspChainLeaf sChainLeaves[CHAIN_LEAVES];
static const Gfx* sChainImpossible[128];
static const Gfx* sChainKnown[256];
static PspChainSpan sChainSpans[CHAIN_SPANS];
static PspChainKey sChainKeys[CHAIN_KEYS];
static u32 sChainKeyIds[CHAIN_KEYS];
static u32 sChainSpanCount, sChainKeyId;

static __attribute__((noinline)) void chain_reset(void) {
    __builtin_memset(sChainLeaves, 0, sizeof(sChainLeaves));
    __builtin_memset(sChainImpossible, 0, sizeof(sChainImpossible));
    __builtin_memset(sChainKnown, 0, sizeof(sChainKnown));
    sChainSpanCount = 0;
}

static inline u32 chain_find_key(const PspChainKey* key) {
    const u32* words = (const u32*) key;
    u32 i, hash = 0, differs = 0, slot;

    for (i = 0; i < sizeof(*key) / sizeof(u32); i++) hash = (hash << 5 | hash >> 27) ^ words[i];
    hash ^= hash >> 16;
    slot = (hash ^ hash >> 6) & (CHAIN_KEYS - 1);
    for (i = 0; i < sizeof(*key) / sizeof(u32); i++) differs |= ((const u32*) &sChainKeys[slot])[i] ^ words[i];
    if (differs || !sChainKeyIds[slot]) {
        // a new number makes every mesh of the replaced state rebuild when it is next drawn
        sChainKeys[slot] = *key;
        sChainKeyIds[slot] = ++sChainKeyId;
    }
    return sChainKeyIds[slot];
}

// lists that can never join are remembered so they cost one compare
static __attribute__((noinline)) int chain_possible(const Gfx* list) {
    u32 commands, slot = PspGfxRetainedSource_Find(list, &commands);
    const PspGfxRetainedProgram* program;

    if (slot != PSP_RETAINED_CACHE_SLOTS) {
        if (!PspGfxRetainedSource_Get(slot)) return 0;
        program = sRetainedPrograms[slot];
        if (!program || !program->spanCache) return 0;
        if (program->support == 1 && !program->palette && !program->texgen) {
            sChainKnown[CHAIN_SLOT(list) & 255U] = list;
            return 1;
        }
    }
    sChainImpossible[CHAIN_SLOT(list) & 127U] = list;
    return 0;
}

static inline const PspGfxRetainedSpanCache* chain_match_span(const PspGfxRetainedProgram* program, u32 i,
                                                              const PspChainKey* key) {
    const PspGfxRetainedSpanCache* span = &program->spanCache[i];

    if (!span->complete || span->needsExternalPalette) return NULL;
    if (span->valid &&
        span->otherModeL == key->otherModeL && span->otherModeH == key->otherModeH &&
        (span->combineMode | (u32) span->combineUsesTextureAlpha << 8) == key->combine &&
        span->scaleS == key->scaleS && span->scaleT == key->scaleT) {
        return span;
    }
    return psp_gfx_dl_retained_alt_find(&program->spans[i], key->otherModeL, key->otherModeH,
                                        key->combine & 255U, key->combine >> 8, key->scaleS, key->scaleT);
}

// a mesh joins once the normal path has resolved all its textures for this state
static __attribute__((noinline)) int chain_build(const PspGfxDlContext* ctx, const Gfx* list, const PspChainKey* key, u32 keyId,
                                                 u32 envRgb, u32 primRgb) {
    u32 commands, i, slot = PspGfxRetainedSource_Find(list, &commands);
    const PspGfxDlRetainedCache* cache = slot < PSP_RETAINED_CACHE_SLOTS ? PspGfxRetainedSource_Get(slot) : NULL;
    const PspGfxRetainedProgram* program = cache ? sRetainedPrograms[slot] : NULL;
    PspChainLeaf* leaf;
    PspChainSpan* out;
    PspGfxDrawState state;
    PspGfxGuMeshUv uv;
    const u8* vertices;
    u32 stride;
    int opaque;

    if (!program || !program->spanCache || program->support != 1 || program->palette) return 0;
    if (key->kind == CHAIN_LIT) {
        if (program->hasZeroNormal || (key->tinted && program->hasVertexAlpha && sRetainedPersistentActors[slot])) {
            return 0;
        }
        opaque = program->hasVertexAlpha && !sRetainedPersistentActors[slot] &&
                 ((key->combine & 255) == PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA || key->white || key->tinted);
        vertices = (const u8*) PspGfxRetainedSource_GetGeVertices(slot, opaque);
        stride = sizeof(PspGfxGuCompactLitVertex);
    } else if (key->kind == CHAIN_POS_UV) {
        vertices = (const u8*) PspGfxRetainedSource_GetPosUvVertices(slot);
        stride = sizeof(PspGfxGuCompactPosUvVertex);
    } else {
        if (key->kind == CHAIN_COLOR && program->hasVertexAlpha && key->white) return 0;
        vertices = (const u8*) (key->kind == CHAIN_DECAL ? PspGfxRetainedSource_GetDecalVertices(slot)
                                                         : PspGfxRetainedSource_GetColorVertices(slot));
        stride = sizeof(PspGfxGuCompactColorVertex);
    }
    if (!vertices) return 0;

    for (i = 0; i < program->count; i++) {
        const PspGfxRetainedSpanCache* span = &program->spanCache[i];

        if (!program->spans[i].count) continue;
        if (key->envBlend) {
            if (!span->complete || !psp_gfx_dl_retained_env_lookup(ctx, &program->spans[i], &state, &uv, key->otherModeH,
                                                                   envRgb, primRgb)) {
                return 0;
            }
            continue;
        }
        span = chain_match_span(program, i, key);
        if (!span || (span->premultiplied && key->kind != CHAIN_POS_UV) ||
            !PspGfxGuTexture_IsHandleValid(span->handle)) {
            return 0;
        }
    }
    leaf = &sChainLeaves[CHAIN_LEAF_SLOT(list, keyId)];
    if (leaf->list == list && leaf->spans) {
        // the same mesh always needs the same number of spans
        out = (PspChainSpan*) leaf->spans;
    } else {
        if (program->count > CHAIN_SPANS) return 0;
        if (sChainSpanCount + program->count > CHAIN_SPANS) chain_reset();
        out = &sChainSpans[sChainSpanCount];
        sChainSpanCount += program->count;
    }
    leaf->spans = out;
    for (i = 0; i < program->count; i++) {
        const PspGfxRetainedSpanCache* span;
        const n64psp_mesh_span* source = &program->spans[i];

        if (!source->count) continue;
        if (key->envBlend) {
            psp_gfx_dl_retained_env_lookup(ctx, source, &state, &uv, key->otherModeH, envRgb, primRgb);
            *out++ = (PspChainSpan) {
                .vertices = vertices + source->vertex_first * stride,
                .indices = cache->mesh.indices + source->first,
                .count = source->count,
                .texture = state.texture,
                .uv = {
                    uv.scaleS * 32768.0f,
                    uv.scaleT * 32768.0f,
                    uv.offsetS + (float) program->uvOrigin[0] * uv.scaleS,
                    uv.offsetT + (float) program->uvOrigin[1] * uv.scaleT,
                },
                .textureEnv = state.textureEnv,
                .alphaTest = state.alphaTest,
                .blend = state.blend,
                .pointFilter = state.pointFilter,
                .wrapS = state.wrapS,
                .wrapT = state.wrapT,
            };
            continue;
        }
        span = chain_match_span(program, i, key);
        *out++ = (PspChainSpan) {
            .vertices = vertices + source->vertex_first * stride,
            .indices = cache->mesh.indices + source->first,
            .count = source->count,
            .texture = span->handle,
            .uv = {
                span->uv.scaleS * 32768.0f,
                span->uv.scaleT * 32768.0f,
                span->uv.offsetS + (float) program->uvOrigin[0] * span->uv.scaleS,
                span->uv.offsetT + (float) program->uvOrigin[1] * span->uv.scaleT,
            },
            .textureEnv = span->textureEnv,
            .alphaTest = span->alphaTest,
            .blend = span->blend,
            .pointFilter = span->pointFilter,
            .wrapS = span->wrapS,
            .wrapT = span->wrapT,
            .premultiplied = span->premultiplied,
        };
    }
    leaf->list = list;
    leaf->key = keyId;
    leaf->spanCount = out - leaf->spans;
    leaf->commands = cache->mesh.command_count;
    leaf->exit = program->hasExitMaterial ? &program->exitMaterial : NULL;
    for (i = 0; i < 3; i++) {
        leaf->center[i] = program->boundsCenter[i];
        leaf->extent[i] = program->boundsExtent[i];
    }
    leaf->envRgb = envRgb;
    leaf->primRgb = primRgb;
    leaf->uvOrigin[0] = program->uvOrigin[0];
    leaf->uvOrigin[1] = program->uvOrigin[1];
    return 1;
}

static u32 chain_flush_exits(PspGfxDlContext* ctx, const n64psp_mesh_material** exits, u32 count) {
    u32 i;

    for (i = 0; i < count; i++) psp_gfx_dl_retained_material(ctx, exits[i]);
    return 0;
}

// only the last material to set each field matters to later commands
static u32 chain_queue_exit(PspGfxDlContext* ctx, const n64psp_mesh_material** exits, u32 count,
                            const n64psp_mesh_material* exit) {
    while (count && !(exits[count - 1]->flags & ~exit->flags & ~N64PSP_MESH_MIRROR_CHANGED)) count--;
    if (count == CHAIN_EXITS) count = chain_flush_exits(ctx, exits, count);
    exits[count] = exit;
    return count + 1;
}

static int chain_is_load(const Gfx* cmd) {
    return cmd->words.w0 >> 16 == (PSP_GFX_OP_PORT_MTXF << 8 | G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
}

// a replay has to stop at the first command of its next run
static int chain_at_run(const Gfx* cmd) {
    return sRun.mode == RUNS_REPLAY && sRunNext < sRun.count && sReplayRuns[sRunNext].first == cmd;
}

// steps over commands that do nothing and matrices replaced before anything uses them
static const Gfx* chain_skip(const Gfx* cmd) {
    for (;;) {
        const Gfx* next = cmd;

        while (next->words.w0 >> 24 == (u8) G_RDPPIPESYNC) next++;
        if (chain_is_load(next)) {
            const Gfx* after = next + 1;

            if (chain_at_run(next)) return next;
            while (after->words.w0 >> 24 == (u8) G_RDPPIPESYNC) after++;
            if (chain_is_load(after)) {
                cmd = after;
                continue;
            }
        }
        return next;
    }
}

static const Lights7* chain_lights_of(const Light* first) {
    return (const Lights7*) ((const u8*) first - offsetof(Lights7, l));
}

static const void* chain_light_at(const Light* first, u32 index) {
    const Lights7* block = chain_lights_of(first);

    return index < 7 ? (const void*) &block->l[index] : (const void*) &block->a;
}

// seven lights in a row followed by the ambient colour as the game writes them
static const Lights7* chain_light_block(const Gfx* cmd) {
    const Light* light;
    u32 i;

    if (cmd->words.w0 != ((u32) (u8) G_MOVEWORD << 24 | G_MWO_NUMLIGHT << 8 | G_MW_NUMLIGHT) ||
        cmd->words.w1 != NUML(NUMLIGHTS_7) || !psp_gfx_dl_is_native_ptr(cmd[1].words.w1)) {
        return NULL;
    }
    light = (const Light*) (uintptr_t) cmd[1].words.w1;
    for (i = 0; i < 8; i++) {
        if (cmd[i + 1].words.w0 >> 16 != ((u32) (u8) G_MOVEMEM << 8 | (G_MV_L0 + i * 2)) ||
            cmd[i + 1].words.w1 != (uintptr_t) chain_light_at(light, i)) {
            return NULL;
        }
    }
    return chain_lights_of(light);
}

static int chain_lights_equal(const Light* a, const Light* b) {
    return *(const u32*) &a->l.col[0] == *(const u32*) &b->l.col[0] &&
           *(const u32*) &a->l.dir[0] == *(const u32*) &b->l.dir[0];
}

static int chain_block_grouped(const Lights7* block) {
    return chain_lights_equal(&block->l[0], &block->l[1]) && chain_lights_equal(&block->l[0], &block->l[2]) &&
           chain_lights_equal(&block->l[0], &block->l[3]) && chain_lights_equal(&block->l[4], &block->l[5]) &&
           chain_lights_equal(&block->l[4], &block->l[6]);
}

// later commands read every light from the context
static __attribute__((noinline)) void chain_flush_lights(PspGfxDlContext* ctx, const Gfx* cmd) {
    u32 i;

    for (i = 1; i < 9; i++) psp_gfx_dl_handle_movemem(ctx, &cmd[i]);
    ctx->lightingStateDirty = 1;
}

// the renderer groups equal lights so only one of each group has to be read
static __attribute__((noinline)) int chain_use_lights(PspGfxDlContext* ctx, const Lights7* block, const Lights7* last) {
    PspGfxDlLight light;

    if (last && chain_lights_equal(&block->l[0], &last->l[0]) && chain_lights_equal(&block->l[4], &last->l[4]) &&
        *(const u32*) &block->a.l.col[0] == *(const u32*) &last->a.l.col[0]) {
        return 1;
    }
    psp_gfx_dl_load_ambient_light(ctx, (const Light*) &block->a);
    psp_gfx_dl_stage_ambient_light(ctx);
    psp_gfx_dl_load_directional_light(&light, &block->l[0]);
    psp_gfx_dl_stage_grouped_light(&sPspGfxDlGroupedLightingLights[0], &light, 4.0f);
    ctx->lightCount = 7;
    ctx->groupedLightCount = 1;
    if (block->l[4].l.col[0] | block->l[4].l.col[1] | block->l[4].l.col[2]) {
        psp_gfx_dl_load_directional_light(&light, &block->l[4]);
        psp_gfx_dl_stage_grouped_light(&sPspGfxDlGroupedLightingLights[1], &light, 3.0f);
        ctx->groupedLightCount = 2;
    }
    ctx->lightingStateDirty = 0;
    sPspGfxDlRetainedLightingValid = 0;
    return 0;
}

static int chain_is_call(const Gfx* cmd) {
    return cmd->words.w0 == ((u32) (u8) G_DL << 24 | G_DL_PUSH << 16);
}

static int chain_is_pair(const Gfx* cmd) {
    return chain_is_load(cmd) && chain_is_call(cmd + 1) &&
           cmd[0].words.w1 - (uintptr_t) gGfxPools < sizeof(gGfxPools) && !(cmd[0].words.w1 & 15);
}

// small copies of one mesh in a row cost less as one draw than as a matrix and a draw each
static u32 chain_count_copies(const Gfx* cmd) {
    const u32 list = cmd[1].words.w1;
    u32 count = 1;

    while (count < CHAIN_BATCH_MAX) {
        u32 after;

        cmd = chain_skip(cmd + 2);
        if (!chain_is_pair(cmd) || cmd[1].words.w1 != list || chain_at_run(cmd)) break;
        after = cmd[2].words.w0 >> 24;
        if (after == G_TRI1 || after == G_TRI2 || after == 0xB5u) break;
        count++;
    }
    return count;
}

// returns the number of copies handled and the matrix of the last one
static __attribute__((noinline)) u32 chain_draw_copies(PspGfxDlContext* ctx, const PspChainLeaf* leaf, const Gfx* cmd,
                                                       u32 count, float bias, u32 color, PspGfxDrawState* state,
                                                       Matrix* last, const Gfx** end) {
    const PspChainSpan* span = leaf->spans;
    const PspReplayCopies mesh = { span->vertices, span->indices, span->count };
    const int record = sRun.mode == RUNS_RECORD;
    PspGfxVertexReservation reservation;
    PspGfxVertex* out = NULL;
    u32 handled, i, before = gPspGfxGuDraws;

    if (!PspGfxGuDevice_CanAppendOverlay(count * span->count * sizeof(*out) + 4096)) return 0;
    for (handled = 0; handled < count; handled++) {
        const Mtx* matrix = (const Mtx*) (uintptr_t) cmd->words.w1;
        Matrix biased __attribute__((aligned(16)));
        int visible;

        if (!PspFrameInterpolation_ResolveMatrix(matrix, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW, last)) {
            psp_gfx_dl_mtx_copy(last->m, ((const Matrix*) matrix)->m);
        }
        psp_gfx_dl_mtx_copy(biased.m, last->m);
        biased.m[3][2] += bias;
        visible = psp_gfx_dl_retained_classify_bounds(leaf->center, leaf->extent, (const n64psp_mat4f*) &biased,
                                                      (const n64psp_mat4f*) ctx->projection, 8.0f);
        if (visible == RETAINED_FALLBACK) break;
        if (visible == RETAINED_ADMIT) {
            if (!out) {
                if (!PspGfxBackendGu_ReserveVertices(count * span->count, &reservation)) break;
                out = reservation.vertices;
                if (record && sRun.copies < RUNS_COPIES) sReplayCopies[sRun.copies++] = mesh;
                else sRun.mixed = 1;
            }
            for (i = 0; i < span->count; i++) {
                const PspGfxGuCompactPosUvVertex* in = &mesh.vertices[mesh.indices[i]];

                out[i].u = (float) in->u * (span->uv.scaleS * (1.0f / 32768.0f)) + span->uv.offsetS;
                out[i].v = (float) in->v * (span->uv.scaleT * (1.0f / 32768.0f)) + span->uv.offsetT;
                out[i].color = color;
            }
            runs_place_copy(out, &mesh, &biased, 0.0f);
            if (record) runs_patch((u32*) out, matrix, bias, RUNS_COPY | (sRun.copies - 1U));
            out += span->count;
        }
        *end = cmd + 1;
        sRun.matrix = matrix;
        cmd = chain_skip(cmd + 2);
    }
    if (out) PspGfxBackendGu_DrawReservedTriangles(&reservation, out - reservation.vertices, state);
    sRun.meshDraws += gPspGfxGuDraws - before;
#if PROFILE_CENSUS
    if (ctx->clippedQuadrant) ctx->censusQuadrantChainDraws += gPspGfxGuDraws - before;
#endif
    return handled;
}

#define CHAIN_PREPARE() \
    if (!prepared) { \
        prepared = 1; \
        if (psp_gfx_dl_texture_barrier_has_pending(ctx)) psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_OTHER); \
        state.pretransformed = 0; \
        state.compactModel = 1; \
        state.depthTest = (geometry & G_ZBUFFER) != 0; \
        state.depthWrite = (ctx->otherModeL & Z_UPD) != 0; \
        retained_apply_fog(ctx, &state); \
        state.projectionMatrix = &ctx->projection[0][0]; \
        state.projectionSerial = ctx->projectionSerial; \
        if (ctx->clippedQuadrant) psp_gfx_dl_apply_rsp_viewport(ctx, &state); \
    }

// starts at a pair or at a mesh whose matrix is already loaded
// returns the first command it left alone or null when the first mesh needs the normal path
static __attribute__((noinline)) const Gfx* psp_gfx_dl_retained_chain(PspGfxDlContext* ctx, const Gfx* cmd) {
    const Gfx* start = cmd;
    const n64psp_mesh_material* exits[CHAIN_EXITS];
    const PspGfxGuMeshLighting* lighting = NULL;
    const Gfx* lights = NULL;
    const Lights7* block = NULL;
    const Matrix* matrix = NULL;
    Matrix storage[2] __attribute__((aligned(16)));
    Matrix biased __attribute__((aligned(16)));
    PspGfxDrawState state;
    PspChainKey key;
    u32 exitCount = 0, side = 0, geometry = ctx->geometryMode;
    u32 keyId, color, envColor, flags;
    u32 envRgb, primRgb;
    float bias;
    int prepared = 0, premultiply;
    int callerTexgen = (geometry & G_TEXTURE_GEN) != 0;
    int texgenLinear = (geometry & G_TEXTURE_GEN_LINEAR) != 0;

    if (chain_is_call(cmd)) {
        if (!ctx->hasModelview) return NULL;
    } else if (!chain_is_pair(cmd)) {
        const Gfx* next = chain_skip(cmd + 1);

        // the caller has already looked for a run at this matrix
        return chain_is_load(next) ? next : NULL;
    }
    {
        const Gfx* list = psp_gfx_dl_resolve_ptr(ctx, cmd[!chain_is_call(cmd)].words.w1);

        if (sChainKnown[CHAIN_SLOT(list) & 255U] != list &&
            (sChainImpossible[CHAIN_SLOT(list) & 127U] == list || !chain_possible(list))) {
            return NULL;
        }
    }
    if (!ctx->hasProjection || !ctx->textureEnabled ||
        (callerTexgen && (!(geometry & G_LIGHTING) || (texgenLinear && !PspSettings_UseFastGraphics()))) ||
        !psp_gfx_dl_retained_depth_allowed(ctx) || (geometry & G_CULL_BOTH) == G_CULL_BOTH ||
        (psp_gfx_dl_has_subviewport(ctx) && !ctx->clippedQuadrant) ||
        ctx->hudCanvasScaleX != 1.0f) {
        return NULL;
    }
    state.viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, &ctx->projection[0][0]);
    if (!PspGfxBackendGu_MeshSideClipSupported(state.viewport)) return NULL;

    key.otherModeL = ctx->otherModeL;
    key.otherModeH = ctx->otherModeH & ((3U << G_MDSFT_CYCLETYPE) | (3U << G_MDSFT_TEXTFILT));
    key.scaleS = ctx->textureScaleS;
    key.scaleT = ctx->textureScaleT;
    key.combine = (u8) ctx->combineMode | (u32) (u8) ctx->combineUsesTextureAlpha << 8;
    key.tinted = key.white = 0;
    key.envBlend = envRgb = primRgb = 0;
    bias = psp_gfx_dl_depth_bias_enabled(ctx) ? PSP_GFX_DL_DEPTH_BIAS_VIEW : 0.0f;
    premultiply = (ctx->otherModeL & CVG_DST_SAVE) == CVG_DST_SAVE && psp_gfx_dl_blend_enabled(ctx);
    flags = GU_TEXTURE_16BIT | GU_VERTEX_16BIT | GU_INDEX_16BIT | GU_TRANSFORM_3D | GU_COLOR_8888;
    if (geometry & G_LIGHTING) {
        if (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_PRIM_ALPHA) {
            key.white = (ctx->primitiveR & ctx->primitiveG & ctx->primitiveB & ctx->primitiveA) == 255U;
            key.tinted = !key.white;
        } else if (ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_SHADE_DECAL_ALPHA &&
                   ctx->combineMode != PSP_GFX_DL_COMBINE_MODULATE_SHADE_ALPHA &&
                   ctx->combineMode != PSP_GFX_DL_COMBINE_SHADE) {
            return NULL;
        }
        if (premultiply || PspSettings_GetGeLighting() == PSP_GE_LIGHTING_OFF) return NULL;
        key.kind = CHAIN_LIT;
        flags |= GU_NORMAL_8BIT;
        if (ctx->lightingStateDirty) psp_gfx_dl_prepare_effective_lights(ctx);
        lighting = psp_gfx_dl_retained_lighting(ctx, 0);
        if (!lighting) return NULL;
        if (key.tinted) lighting = psp_gfx_dl_retained_tint(ctx, lighting);
    } else if (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_PRIM_ALPHA ||
               ctx->combineMode == PSP_GFX_DL_COMBINE_PRIMITIVE) {
        key.kind = CHAIN_POS_UV;
        flags &= ~GU_COLOR_8888;
    } else if (ctx->combineMode == PSP_GFX_DL_COMBINE_ENV_TEX_PRIM_ALPHA_BLEND) {
        key.kind = CHAIN_POS_UV;
        key.envBlend = 1;
        envRgb = ctx->environmentR | (u32) ctx->environmentG << 8 | (u32) ctx->environmentB << 16;
        primRgb = ctx->primitiveR | (u32) ctx->primitiveG << 8 | (u32) ctx->primitiveB << 16;
        flags &= ~GU_COLOR_8888;
    } else if (premultiply) {
        return NULL;
    } else if (psp_gfx_dl_retained_decal(ctx)) {
        key.kind = CHAIN_DECAL;
    } else if (ctx->combineMode == PSP_GFX_DL_COMBINE_MODULATE_SHADE_ALPHA ||
               ctx->combineMode == PSP_GFX_DL_COMBINE_SHADE) {
        key.kind = CHAIN_COLOR;
    } else {
        return NULL;
    }
    keyId = chain_find_key(&key);
    color = key.kind == CHAIN_POS_UV ? psp_gfx_dl_primitive_color(ctx) : 0;
    envColor = psp_gfx_dl_primitive_rgb_texture_env_color(ctx);

    do {
        const int load = !chain_is_call(cmd);
        const Gfx* call = cmd + load;
        const Mtx* source = load ? (const Mtx*) (uintptr_t) cmd->words.w1 : sRun.matrix;
        const Gfx* list = psp_gfx_dl_resolve_ptr(ctx, call->words.w1);
        PspChainLeaf* leaf =
            &sChainLeaves[CHAIN_LEAF_SLOT(list, keyId)];
        const Matrix* loaded;
        const Matrix* drawn;
        u32 i, after = call[1].words.w0 >> 24;
        int bounds;

        // the normal path keeps the vertices of a mesh whose caller adds triangles
        if (after == G_TRI1 || after == G_TRI2 || after == 0xB5u) break;
        if (sActiveDynaFloor && list == sActiveDynaFloor->sourceDl) break;
        if (cmd != start && chain_at_run(cmd)) break;
        if (sChainImpossible[CHAIN_SLOT(list) & 127U] == list) break;
        if ((leaf->list != list || leaf->key != keyId || leaf->envRgb != envRgb || leaf->primRgb != primRgb) &&
            !chain_build(ctx, list, &key, keyId, envRgb, primRgb)) {
            break;
        }
        if (ctx->stats.commandCount > PSP_GFX_DL_MAX_COMMANDS - leaf->commands - 2U) break;
        if (callerTexgen && leaf->exit && (leaf->exit->flags & N64PSP_MESH_TEXGEN)) break;

        if (load && key.kind == CHAIN_POS_UV && !key.envBlend && !(geometry & G_CULL_BOTH) && leaf->spanCount == 1 &&
            leaf->spans->count <= CHAIN_BATCH_INDICES && PspGfxGuTexture_IsHandleValid(leaf->spans->texture)) {
            u32 copies = chain_count_copies(cmd);

            if (copies >= CHAIN_BATCH_MIN) {
                const PspChainSpan* span = leaf->spans;
                u32 handled;

                if (sRun.mode == RUNS_RECORD && cmd != start && !sRun.open) {
                    exitCount = chain_flush_exits(ctx, exits, exitCount);
                    if (lights) chain_flush_lights(ctx, lights);
                    lights = NULL;
                    runs_matrix(ctx, cmd, 0);
                }
                CHAIN_PREPARE();
                state.texture = span->texture;
                state.textureEnv = (PspGfxTextureEnv) span->textureEnv;
                state.textureEnvColor = span->textureEnv == PSP_GFX_TEX_BLEND ? envColor : 0;
                state.wrapS = (PspGfxTextureWrap) span->wrapS;
                state.wrapT = (PspGfxTextureWrap) span->wrapT;
                state.alphaTest = span->alphaTest;
                state.blend = span->blend;
                state.pointFilter = span->pointFilter;
                state.premultiplied = span->premultiplied;
                if (premultiply) {
                    color = psp_gfx_dl_pack_rgba_u8(ctx->primitiveR, ctx->primitiveG, ctx->primitiveB,
                                                    ctx->primitiveA, span->premultiplied);
                }
                handled = chain_draw_copies(ctx, leaf, cmd, copies, bias, color, &state, &storage[side], &call);
                if (handled) {
                    if (leaf->exit) exitCount = chain_queue_exit(ctx, exits, exitCount, leaf->exit);
                    ctx->stats.commandCount += handled * (leaf->commands + 2);
                    matrix = &storage[side];
                    side ^= 1;
                    cmd = chain_skip(call + 1);
                    continue;
                }
            }
        }
        if (!load) {
            loaded = (const Matrix*) ctx->modelview;
        } else if (PspFrameInterpolation_ResolveMatrix(source, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW, &storage[side])) {
            loaded = &storage[side];
        } else {
            loaded = (const Matrix*) source;
        }
        drawn = loaded;
        if (bias != 0.0f) {
            psp_gfx_dl_mtx_copy(biased.m, loaded->m);
            biased.m[3][2] += bias;
            drawn = &biased;
        }
        bounds = psp_gfx_dl_retained_classify_bounds(leaf->center, leaf->extent, (const n64psp_mat4f*) drawn,
                                                     (const n64psp_mat4f*) ctx->projection, 8.0f);
        if (bounds == RETAINED_FALLBACK) break;
        if (bounds == RETAINED_ADMIT) {
            for (i = 0; i < leaf->spanCount && PspGfxGuTexture_IsHandleValid(leaf->spans[i].texture); i++) {}
            if (i != leaf->spanCount) {
                leaf->list = NULL;
                break;
            }
            if (!PspGfxBackendGu_BeginStaticMesh(leaf->spanCount)) break;
        }
        // one region covers the chain once a run is open
        if (sRun.mode == RUNS_RECORD && cmd != start && !sRun.open) {
            // a new region may save the state so it has to be complete
            exitCount = chain_flush_exits(ctx, exits, exitCount);
            if (lights) chain_flush_lights(ctx, lights);
            lights = NULL;
            runs_matrix(ctx, cmd, 0);
        }
        sRun.matrix = source;
        if (bounds == RETAINED_ADMIT) {
            u32 before;

            CHAIN_PREPARE();
            if (PspGfxBackendGu_BeginMeshDraw(&state, &drawn->m[0][0], (geometry & G_CULL_FRONT) != 0,
                                              (geometry & G_CULL_BACK) != 0, lighting)) {
                before = gPspGfxGuDraws;
                if (sRun.mode == RUNS_RECORD) runs_patch(gPspGfxGuModelWords, source, bias, RUNS_MODEL_16);
                for (i = 0; i < leaf->spanCount; i++) {
                    const PspChainSpan* span = &leaf->spans[i];

                    state.texture = span->texture;
                    state.textureEnv = (PspGfxTextureEnv) span->textureEnv;
                    state.textureEnvColor = span->textureEnv == PSP_GFX_TEX_BLEND ? envColor : 0;
                    state.wrapS = (PspGfxTextureWrap) span->wrapS;
                    state.wrapT = (PspGfxTextureWrap) span->wrapT;
                    state.alphaTest = span->alphaTest;
                    state.blend = span->blend;
                    state.pointFilter = span->pointFilter;
                    state.premultiplied = span->premultiplied;
                    if (key.envBlend) {
                        color = (span->textureEnv == PSP_GFX_TEX_MODULATE ? 0xFFFFFFU : envRgb) |
                                (u32) ctx->primitiveA << 24;
                        state.textureEnvColor = span->textureEnv == PSP_GFX_TEX_BLEND ? primRgb : 0;
                    } else if (premultiply) {
                        color = psp_gfx_dl_pack_rgba_u8(ctx->primitiveR, ctx->primitiveG, ctx->primitiveB,
                                                        ctx->primitiveA, span->premultiplied);
                    }
                    if (callerTexgen) {
                        Matrix texture __attribute__((aligned(16)));
                        float origScaleS = span->uv.scaleS * (1.0f / 32768.0f);
                        float origScaleT = span->uv.scaleT * (1.0f / 32768.0f);
                        PspGfxGuMeshUv origUv = {
                            origScaleS, origScaleT,
                            span->uv.offsetS - (float) leaf->uvOrigin[0] * origScaleS,
                            span->uv.offsetT - (float) leaf->uvOrigin[1] * origScaleT,
                        };
                        PspReplayTexgen texgen = { origUv, texgenLinear };
                        u32* words;

                        runs_texgen_matrix(&texture, &texgen, drawn);
                        words = PspGfxBackendGu_BeginTexgen(&state, &texture.m[0][0]);
                        if (!words) continue;
                        if (sRun.mode == RUNS_RECORD) {
                            if (sRun.texgens < RUNS_TEXGENS) {
                                sReplayTexgens[sRun.texgens] = texgen;
                                runs_patch(words, source, 0.0f, RUNS_TEXGEN | sRun.texgens++);
                            } else {
                                sRun.mixed = 1;
                            }
                        }
                        PspGfxBackendGu_DrawMeshSpan(span->vertices, span->indices, span->count, flags, &state,
                                                     &origUv, 0, color);
                        PspGfxBackendGu_EndTexgen();
                        continue;
                    }
                    PspGfxBackendGu_DrawMeshSpan(span->vertices, span->indices, span->count, flags, &state, &span->uv,
                                                 key.kind == CHAIN_POS_UV, color);
                }
                sRun.meshDraws += gPspGfxGuDraws - before;
#if PROFILE_CENSUS
                if (ctx->clippedQuadrant) ctx->censusQuadrantChainDraws += gPspGfxGuDraws - before;
#endif
            }
        }
        if (leaf->exit) exitCount = chain_queue_exit(ctx, exits, exitCount, leaf->exit);
        ctx->stats.commandCount += leaf->commands + 1 + load;
        matrix = loaded;
        // keep the last matrix when the next pair is refused
        if (loaded == &storage[side]) side ^= 1;
        cmd = chain_skip(call + 1);
        if (cmd->words.w0 >> 24 == (u8) G_MOVEWORD) {
            const Lights7* next = chain_light_block(cmd);
            const Gfx* pair;

            if (!next || !chain_block_grouped(next)) break;
            pair = chain_skip(cmd + 9);
            if (!chain_is_pair(pair)) break;
            if (!chain_use_lights(ctx, next, block) && key.kind == CHAIN_LIT) {
                lighting = psp_gfx_dl_retained_lighting(ctx, 0);
                if (key.tinted) lighting = psp_gfx_dl_retained_tint(ctx, lighting);
            }
            lights = cmd;
            block = next;
            cmd = pair;
        }
    } while (chain_is_pair(cmd));

    if (cmd == start) return NULL;
    chain_flush_exits(ctx, exits, exitCount);
    if (lights) chain_flush_lights(ctx, lights);
    if (matrix != (const Matrix*) ctx->modelview) {
        psp_gfx_dl_mtx_copy(ctx->modelview, matrix->m);
        ctx->hasModelview = 1;
        psp_gfx_dl_note_matrix_changed(ctx, 0);
    }
    psp_gfx_dl_mark_effective_material_dirty(ctx);
    ctx->effectiveDepth.dirty = 1;
    ctx->effectiveFog.dirty = 1;
    return cmd;
}
