// a mesh that crosses the camera is split into groups of triangles so only the crossing ones need the cpu
// those are clipped in model space and keep the format of the mesh so the GE still lights and fogs them

enum {
    PARTIAL_GROUPS = 128,
    PARTIAL_TRIANGLES = 8,
    PARTIAL_PLANES = 5,
    // each plane can add one corner to a triangle
    PARTIAL_CORNERS = 3 + PARTIAL_PLANES,
    PARTIAL_WORDS = sizeof(PspGfxGuLitVertex) / sizeof(u32),
    PARTIAL_OUTPUT = PARTIAL_TRIANGLES * (PARTIAL_CORNERS - 2) * 3,
    // list space for the vertices of one clipped group in units of one draw
    PARTIAL_DRAWS = 1 + (PARTIAL_OUTPUT * sizeof(PspGfxGuLitVertex) + 1023) / 1024,
};

typedef struct {
    float center[3], extent[3];
    u16 first, count;
} PspPartialGroup;

typedef struct {
    u32 count;
    PspPartialGroup groups[];
} PspPartialMesh;

typedef struct {
    float clip[4];
    u32 data[PARTIAL_WORDS];
} __attribute__((aligned(16))) PspPartialVertex;

static PspPartialMesh* sPartialMeshes[PSP_RETAINED_CACHE_SLOTS];
static u8 sPartialFailed[PSP_RETAINED_CACHE_SLOTS];
static const PspPartialMesh* sPartialActive;
static u8 sPartialBounds[PARTIAL_GROUPS];
static u32 sPartialStride, sPartialPosition, sPartialCompactStride, sPartialKind;
static n64psp_mat4f sPartialClip __attribute__((aligned(16)));

static inline void partial_copy(u32* out, const u32* from) {
    u32 i;

    for (i = 0; i < sPartialStride; i++) out[i] = from[i];
}

static __attribute__((noinline)) const PspPartialMesh* partial_build(u32 slot, const PspGfxRetainedProgram* program) {
    PspPartialMesh* mesh;
    u32 i, first, count = 0;

    if (sPartialMeshes[slot] || sPartialFailed[slot]) return sPartialMeshes[slot];
    for (i = 0; i < program->count; i++) {
        count += (program->spans[i].count + PARTIAL_TRIANGLES * 3 - 1) / (PARTIAL_TRIANGLES * 3);
    }
    mesh = count && count <= PARTIAL_GROUPS
        ? PspGfxRetainedSource_Allocate(sizeof(*mesh) + count * sizeof(PspPartialGroup)) : NULL;
    if (!mesh) {
        sPartialFailed[slot] = 1;
        return NULL;
    }
    mesh->count = 0;
    for (i = 0; i < program->count; i++) {
        const n64psp_mesh_span* span = &program->spans[i];

        for (first = 0; first < span->count; first += PARTIAL_TRIANGLES * 3) {
            PspPartialGroup* group = &mesh->groups[mesh->count++];
            u32 j, axis;

            group->first = (u16) (span->first + first);
            group->count = (u16) (span->count - first < PARTIAL_TRIANGLES * 3 ? span->count - first : PARTIAL_TRIANGLES * 3);
            for (axis = 0; axis < 3; axis++) {
                float low = 0.0f, high = 0.0f;

                for (j = 0; j < group->count; j++) {
                    u32 index = span->vertex_first + sRetainedCache->mesh.indices[group->first + j];
                    float value = sRetainedCache->mesh.vertices[index].position[axis];

                    if (!j || value < low) low = value;
                    if (!j || value > high) high = value;
                }
                group->center[axis] = (low + high) * 0.5f;
                group->extent[axis] = (high - low) * 0.5f;
            }
        }
    }
    sPartialMeshes[slot] = mesh;
    return mesh;
}

// returns the list space needed in draws or zero when nothing is in view or less when the mesh cannot be split
static __attribute__((noinline)) int partial_begin(const PspGfxDlContext* ctx, u32 slot, const PspGfxRetainedProgram* program,
                                                   u32 kind, const n64psp_mat4f* modelview) {
    const PspPartialMesh* mesh;
    int draws = 0;
    u32 i;

    sPartialKind = kind;
    if (kind == 0) {
        sPartialStride = sizeof(PspGfxGuPosUvVertex) / sizeof(u32);
        sPartialCompactStride = sizeof(PspGfxGuCompactPosUvVertex);
    } else if (kind == 1) {
        sPartialStride = sizeof(PspGfxGuLitVertex) / sizeof(u32);
        sPartialCompactStride = sizeof(PspGfxGuCompactLitVertex);
    } else {
        sPartialStride = sizeof(PspGfxVertex) / sizeof(u32);
        sPartialCompactStride = sizeof(PspGfxGuCompactColorVertex);
    }
    sPartialPosition = sPartialStride - 3;
    mesh = partial_build(slot, program);
    if (!mesh) return -1;
    for (i = 0; i < mesh->count; i++) {
        int bounds = psp_gfx_dl_retained_classify_bounds(mesh->groups[i].center, mesh->groups[i].extent, modelview,
                                                         (const n64psp_mat4f*) ctx->projection, 8.0f);

        sPartialBounds[i] = (u8) bounds;
        draws += bounds == RETAINED_FALLBACK ? PARTIAL_DRAWS : bounds == RETAINED_ADMIT;
    }
    if (draws) {
        n64psp_mat4f_mul(&sPartialClip, (const n64psp_mat4f*) ctx->projection, modelview);
        sPartialActive = mesh;
    }
    return draws;
}

static void partial_mix(PspPartialVertex* out, const PspPartialVertex* a, const PspPartialVertex* b, float t) {
    const float* from = (const float*) a->data;
    const float* to = (const float*) b->data;
    float* mixed = (float*) out->data;
    u32 i, j;

    for (i = 0; i < 4; i++) out->clip[i] = a->clip[i] + (b->clip[i] - a->clip[i]) * t;
    for (i = 0; i < 2; i++) mixed[i] = from[i] + (to[i] - from[i]) * t;
    for (i = sPartialPosition; i < sPartialStride; i++) mixed[i] = from[i] + (to[i] - from[i]) * t;
    // the colour is unsigned and the normal after it is signed
    for (i = 2; i < sPartialPosition; i++) {
        for (j = 0; j < 4; j++) {
            if (i == 2) {
                int c = ((const u8*) &a->data[i])[j];
                ((u8*) &out->data[i])[j] = (u8) (c + (int) ((((const u8*) &b->data[i])[j] - c) * t));
            } else {
                int n = ((const s8*) &a->data[i])[j];
                ((s8*) &out->data[i])[j] = (s8) (n + (int) ((((const s8*) &b->data[i])[j] - n) * t));
            }
        }
    }
}

// the near plane and the four sides of the guard band
static inline float partial_distance(const float* clip, u32 plane) {
    if (plane == 0) return clip[2] + clip[3] * 0.999f;
    return clip[3] * 7.99f + (plane & 1 ? clip[(plane - 1) >> 1] : -clip[(plane - 1) >> 1]);
}

static inline u32 partial_outside(const float* clip) {
    float x = clip[0], y = clip[1], z = clip[2], w = clip[3];

    return (x < -w) | (x > w) << 1 | (y < -w) << 2 | (y > w) << 3 | (z < -w) << 4 | (z > w) << 5;
}

static u32 partial_clip(const PspPartialVertex* triangle, u32* out) {
    static PspPartialVertex mixed[PARTIAL_PLANES * 2];
    const PspPartialVertex* corners[2][PARTIAL_CORNERS + 1];
    u32 i, j, plane, count = 3, side = 0, used = 0, written = 0;

    for (i = 0; i < 3; i++) corners[0][i] = &triangle[i];
    for (plane = 0; plane < PARTIAL_PLANES; plane++) {
        const PspPartialVertex** in = corners[side];
        const PspPartialVertex** kept = corners[side ^ 1];
        const PspPartialVertex* a = in[count - 1];
        float from = partial_distance(a->clip, plane);
        u32 next = 0;

        for (i = 0; i < count; i++) {
            const PspPartialVertex* b = in[i];
            float to = partial_distance(b->clip, plane);

            if ((from < 0.0f) != (to < 0.0f)) {
                // the same edge always mixes from the same end so neighbours meet
                if (from < 0.0f) partial_mix(&mixed[used], b, a, to / (to - from));
                else partial_mix(&mixed[used], a, b, from / (from - to));
                kept[next++] = &mixed[used++];
            }
            if (to >= 0.0f) kept[next++] = b;
            a = b;
            from = to;
        }
        count = next;
        side ^= 1;
        if (count < 3) return 0;
    }
    for (i = 1; i + 1 < count; i++) {
        const PspPartialVertex* fan[3] = { corners[side][0], corners[side][i], corners[side][i + 1] };

        for (j = 0; j < 3; j++, written++) {
            partial_copy(out + written * sPartialStride, fan[j]->data);
        }
    }
    return written;
}

static __attribute__((noinline)) u32 partial_clip_group(const void* vertices, const u16* indices, u32 count, u32* out) {
    // the stack does not keep the alignment that quad stores need
    static PspPartialVertex triangle[3];
    static const float inv32768 = 1.0f / 32768.0f;
    u32 i, j, written = 0;

    for (i = 0; i < count; i += 3) {
        u32 outside = 63;

        for (j = 0; j < 3; j++) {
            const u8* source = (const u8*) vertices + indices[i + j] * sPartialCompactStride;
            float p[3];
            float* clip = triangle[j].clip;

            if (sPartialKind == 0) {
                const PspGfxGuCompactPosUvVertex* v = (const PspGfxGuCompactPosUvVertex*) source;
                PspGfxGuPosUvVertex* dst = (PspGfxGuPosUvVertex*) triangle[j].data;

                p[0] = (float) v->x;
                p[1] = (float) v->y;
                p[2] = (float) v->z;
                dst->u = (float) v->u * inv32768;
                dst->v = (float) v->v * inv32768;
                dst->x = p[0] * inv32768;
                dst->y = p[1] * inv32768;
                dst->z = p[2] * inv32768;
            } else if (sPartialKind == 1) {
                const PspGfxGuCompactLitVertex* v = (const PspGfxGuCompactLitVertex*) source;
                PspGfxGuLitVertex* dst = (PspGfxGuLitVertex*) triangle[j].data;

                p[0] = (float) v->x;
                p[1] = (float) v->y;
                p[2] = (float) v->z;
                dst->u = (float) v->u * inv32768;
                dst->v = (float) v->v * inv32768;
                dst->color = v->color;
                dst->nx = v->nx;
                dst->ny = v->ny;
                dst->nz = v->nz;
                dst->pad = 0;
                dst->x = p[0] * inv32768;
                dst->y = p[1] * inv32768;
                dst->z = p[2] * inv32768;
            } else {
                const PspGfxGuCompactColorVertex* v = (const PspGfxGuCompactColorVertex*) source;
                PspGfxVertex* dst = (PspGfxVertex*) triangle[j].data;

                p[0] = (float) v->x;
                p[1] = (float) v->y;
                p[2] = (float) v->z;
                dst->u = (float) v->u * inv32768;
                dst->v = (float) v->v * inv32768;
                dst->color = v->color;
                dst->x = p[0] * inv32768;
                dst->y = p[1] * inv32768;
                dst->z = p[2] * inv32768;
            }
            __asm__ volatile (
                "lv.q    C000.q, 0(%[m])\n\t"
                "lv.q    C010.q, 16(%[m])\n\t"
                "lv.q    C020.q, 32(%[m])\n\t"
                "lv.q    C030.q, 48(%[m])\n\t"
                "lv.s    S100, 0(%[p])\n\t"
                "lv.s    S101, 4(%[p])\n\t"
                "lv.s    S102, 8(%[p])\n\t"
                "vone.s  S103\n\t"
                "vtfm4.q C110.q, E000.q, C100.q\n\t"
                "sv.q    C110.q, 0(%[c])\n\t"
                :
                : [m] "r"(&sPartialClip), [p] "r"(p), [c] "r"(clip)
                : "memory");
            outside &= partial_outside(clip);
        }
        if (!outside) written += partial_clip(triangle, out + written * sPartialStride);
    }
    return written;
}

// groups keep their order because blended meshes depend on it
static __attribute__((noinline)) void partial_draw_span(const n64psp_mesh_span* span, const void* vertices, int flags,
                                                        const PspGfxDrawState* state, const PspGfxGuMeshUv* uv,
                                                        int hasColor, u32 color) {
    static u32 clipped[PARTIAL_OUTPUT * PARTIAL_WORDS] __attribute__((aligned(16)));
    const u16* indices = sRetainedCache->mesh.indices;
    int clipFlags = (flags & ~(GU_INDEX_16BIT | GU_TEXTURE_16BIT | GU_VERTEX_16BIT)) |
                    GU_TEXTURE_32BITF | GU_VERTEX_32BITF;
    u32 i, first = 0, count = 0;

    for (i = 0; i < sPartialActive->count; i++) {
        const PspPartialGroup* group = &sPartialActive->groups[i];

        if (group->first < span->first || group->first >= span->first + span->count) continue;
        if (sPartialBounds[i] == RETAINED_ADMIT) {
            if (!count) first = group->first;
            count += group->count;
            continue;
        }
        if (count) PspGfxBackendGu_DrawMeshSpan(vertices, indices + first, count, flags, state, uv, hasColor, color);
        count = 0;
        if (sPartialBounds[i] == RETAINED_FALLBACK) {
            u32 written = partial_clip_group(vertices, indices + group->first, group->count, clipped);
            void* copy = written ? PspGfxBackendGu_CopyVertices(clipped, written * sPartialStride * sizeof(u32)) : NULL;

            if (copy) {
                PspGfxBackendGu_DrawMeshSpan(copy, NULL, written, clipFlags, state, uv, hasColor, color);
            }
        }
    }
    if (count) PspGfxBackendGu_DrawMeshSpan(vertices, indices + first, count, flags, state, uv, hasColor, color);
}
