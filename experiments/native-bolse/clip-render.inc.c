enum { WORLD_CLIP_FALLBACK, WORLD_CLIP_INSIDE, WORLD_CLIP_OUTSIDE };
enum { WORLD_CLIP_W = 1, WORLD_CLIP_NEAR = 2, WORLD_CLIP_FAR = 4, WORLD_CLIP_SIDE = 8 };
enum { WORLD_CLIP_RUNS = 40, WORLD_CLIP_VERTICES = 288, WORLD_CLIP_SPAN_VERTICES = 256 };

typedef struct {
    u16 span, start, count;
    u8 dynamic;
} WorldClipRun;

typedef struct {
    WorldClipRun runs[WORLD_CLIP_RUNS];
    WorldVertex vertices[WORLD_CLIP_VERTICES];
    unsigned runCount, vertexCount;
} WorldClipPlan;

typedef struct {
    WorldVertex vertex;
    float clip[4];
} WorldClipVertex;

static int World_ClassifyBounds(const float* position, const float* extent, const n64psp_mat4f* clip,
                                float side, unsigned* failed) {
    float center[4], wMin;
    unsigned axis, component;
    *failed = 0;
    for (component = 0; component < 4; component++) {
        center[component] = clip->m[3][component] + position[0] * clip->m[0][component] +
            position[1] * clip->m[1][component] + position[2] * clip->m[2][component];
    }
    wMin = center[3] - (__builtin_fabsf(clip->m[0][3]) * extent[0] +
                        __builtin_fabsf(clip->m[1][3]) * extent[1] +
                        __builtin_fabsf(clip->m[2][3]) * extent[2]);
    if (!(wMin > 0.001f)) *failed |= WORLD_CLIP_W;
    for (component = 0; component < 3; component++) {
        float span = (component == 2 ? 1.0f : side) - 0.0005f;
        for (int sign = -1; sign <= 1; sign += 2) {
            float coord = center[component] * sign;
            float radius = 0.0f;
            for (axis = 0; axis < 3; axis++)
                radius += __builtin_fabsf(clip->m[axis][3] * span + clip->m[axis][component] * sign) * extent[axis];
            if (!(center[3] * span + coord - radius > 0.0f))
                *failed |= component != 2 ? WORLD_CLIP_SIDE : sign > 0 ? WORLD_CLIP_NEAR : WORLD_CLIP_FAR;
            if (center[3] + coord < 0.0f) {
                radius = 0.0f;
                for (axis = 0; axis < 3; axis++)
                    radius += __builtin_fabsf(clip->m[axis][3] + clip->m[axis][component] * sign) * extent[axis];
                if (center[3] + coord + radius < -0.001f) return WORLD_CLIP_OUTSIDE;
            }
        }
    }
    return *failed ? WORLD_CLIP_FALLBACK : WORLD_CLIP_INSIDE;
}

static void World_ProjectVertex(float out[4], const WorldVertex* v, const n64psp_mat4f* transform) {
    for (unsigned i = 0; i < 4; i++)
        out[i] = transform->m[3][i] + v->x * transform->m[0][i] + v->y * transform->m[1][i] +
                 v->z * transform->m[2][i];
}

static int World_ClipAddRun(WorldClipPlan* plan, unsigned span, unsigned start, unsigned count, int dynamic) {
    if (!count) return 1;
    if (plan->runCount) {
        WorldClipRun* last = &plan->runs[plan->runCount - 1];
        if (last->span == span && last->dynamic == dynamic && last->start + last->count == start) {
            last->count += count;
            return 1;
        }
    }
    if (plan->runCount == WORLD_CLIP_RUNS) return 0;
    plan->runs[plan->runCount++] = (WorldClipRun){span, start, count, dynamic};
    return 1;
}

static float World_ClipDistance(const float* v, unsigned plane) {
    if (!plane) return v[3] - 0.01f;
    unsigned axis = (plane - 1) >> 1;
    return v[3] * (axis == 2 ? 0.9999f : 1.0f) + ((plane & 1) ? v[axis] : -v[axis]);
}

static WorldClipVertex World_ClipInterpolate(const WorldClipVertex* a, const WorldClipVertex* b, float t) {
    WorldClipVertex out = *a;
    for (unsigned i = 0; i < 4; i++) out.clip[i] += (b->clip[i] - a->clip[i]) * t;
    out.vertex.x += (b->vertex.x - a->vertex.x) * t;
    out.vertex.y += (b->vertex.y - a->vertex.y) * t;
    out.vertex.z += (b->vertex.z - a->vertex.z) * t;
    out.vertex.u += (b->vertex.u - a->vertex.u) * t;
    out.vertex.v += (b->vertex.v - a->vertex.v) * t;
    for (unsigned i = 0; i < 3; i++) {
        int n = (s8)a->vertex.normal[i];
        out.vertex.normal[i] = (u8)(s8)(n + ((s8)b->vertex.normal[i] - n) * t);
    }
    return out;
}

static int World_ClipPolygon(WorldClipPlan* plan, unsigned span, const WorldClipVertex* input,
                             unsigned count, unsigned planes) {
    WorldClipVertex buffers[2][12];
    unsigned current = 0;
    for (unsigned plane = 0; plane < 7 && count; plane++) {
        if (!(planes & (1u << plane))) continue;
        WorldClipVertex* out = buffers[current];
        unsigned written = 0;
        const WorldClipVertex* previous = &input[count - 1];
        float near = World_ClipDistance(previous->clip, plane);
        for (unsigned i = 0; i < count; i++) {
            const WorldClipVertex* next = &input[i];
            float far = World_ClipDistance(next->clip, plane);
            if (near >= 0.0f && far < 0.0f)
                out[written++] = World_ClipInterpolate(previous, next, near / (near - far));
            else if (near < 0.0f && far >= 0.0f)
                out[written++] = World_ClipInterpolate(next, previous, far / (far - near));
            if (far >= 0.0f) out[written++] = *next;
            previous = next;
            near = far;
        }
        input = out;
        count = written;
        current ^= 1;
    }
    if (count < 3) return 1;
    unsigned vertices = (count - 2) * 3;
    if (vertices > WORLD_CLIP_VERTICES - plan->vertexCount ||
        !World_ClipAddRun(plan, span, plan->vertexCount, vertices, 1)) return 0;
    for (unsigned i = 1; i + 1 < count; i++) {
        plan->vertices[plan->vertexCount++] = input[0].vertex;
        plan->vertices[plan->vertexCount++] = input[i].vertex;
        plan->vertices[plan->vertexCount++] = input[i + 1].vertex;
    }
    return 1;
}

static unsigned World_VertexGuardCode(const float* c, float side) {
    float guard = c[3] * (side - 0.0005f);
    float depth = c[3] * 0.9995f;
    return (c[3] <= 0.01f) | ((c[0] < -guard) << 1) | ((c[0] > guard) << 2) |
        ((c[1] < -guard) << 3) | ((c[1] > guard) << 4) | ((c[2] < -depth) << 5) | ((c[2] > depth) << 6);
}

static int World_ClipSpan(WorldClipPlan* plan, unsigned modelSpan, const WorldSpan* span,
                          const n64psp_mat4f* transform, float side) {
    const WorldVertex* vertices = (const WorldVertex*)World_Resource(span->vertices);
    const u16* indices = (const u16*)World_Resource(span->indices);
    const WorldClipSection* section = World_Resource(sWorldClipSectionRefs[modelSpan]);
    float projected[WORLD_CLIP_SPAN_VERTICES][4];
    u8 reject[WORLD_CLIP_SPAN_VERTICES], guard[WORLD_CLIP_SPAN_VERTICES];
    u8 projectedValid[WORLD_CLIP_SPAN_VERTICES] = {0};
    if (span->vertexCount > WORLD_CLIP_SPAN_VERTICES) return 0;
    for (unsigned start = 0; start < span->count;) {
        unsigned end = section ? start + section->count : span->count;
        unsigned failed;
        int bounds = section ? World_ClassifyBounds(section->center, section->extent, transform, side, &failed)
                             : WORLD_CLIP_FALLBACK;
        if (bounds == WORLD_CLIP_INSIDE) {
            if (!World_ClipAddRun(plan, modelSpan, start, end - start, 0)) return 0;
        } else if (bounds != WORLD_CLIP_OUTSIDE) {
            for (unsigned i = start; i < end; i += 3) {
                unsigned code = 0, shared = 0xff;
                for (unsigned j = 0; j < 3; j++) {
                    unsigned slot = indices[i + j];
                    if (!projectedValid[slot]) {
                        float* c = projected[slot];
                        World_ProjectVertex(c, &vertices[slot], transform);
                        reject[slot] = psp_gfx_dl_clip_code(c[0], c[1], c[2], c[3]);
                        guard[slot] = World_VertexGuardCode(c, side);
                        projectedValid[slot] = 1;
                    }
                    code |= guard[slot];
                    shared &= reject[slot];
                }
                if (shared) continue;
                // Near-only crossings stay inside the GE guard planes after clipping
                if (!(code & ~(1u << 5))) {
                    if (!World_ClipAddRun(plan, modelSpan, i, 3, 0)) return 0;
                    continue;
                }
                WorldClipVertex tri[3];
                for (unsigned j = 0; j < 3; j++) {
                    unsigned slot = indices[i + j];
                    tri[j].vertex = vertices[slot];
                    __builtin_memcpy(tri[j].clip, projected[slot], sizeof(tri[j].clip));
                }
                if (!World_ClipPolygon(plan, modelSpan, tri, 3, code)) return 0;
            }
        }
        start = end;
        if (section) section++;
    }
    return 1;
}

static int World_ClipGround(WorldClipPlan* plan, unsigned span, const n64psp_mat4f* transform) {
    for (unsigned tile = 0; tile < 4; tile++) {
        WorldClipVertex quad[4];
        unsigned masked = 0, rejected = 0xff;
        for (unsigned i = 0; i < 4; i++) {
            quad[i].vertex = ((const WorldVertex*)World_Resource(WORLD_GROUND_QUADS))[tile * 4 + i];
            World_ProjectVertex(quad[i].clip, &quad[i].vertex, transform);
            const float* c = quad[i].clip;
            masked |= World_VertexGuardCode(c, 1.0f);
            rejected &= psp_gfx_dl_clip_code(c[0], c[1], c[2], c[3]);
        }
        if (!rejected && !World_ClipPolygon(plan, span, quad, 4, masked)) return 0;
    }
    return 1;
}

static int World_BuildClipPlan(WorldClipPlan* plan, const WorldModel* model, const n64psp_mat4f* transform,
                               float side, int ground) {
    plan->runCount = plan->vertexCount = 0;
    if (ground) return model->count == 1 && World_ClipGround(plan, model->first, transform);
    for (unsigned i = 0; i < model->count; i++) {
        unsigned span = model->first + i;
        if (!World_ClipSpan(plan, span, World_Span(span), transform, side)) return 0;
    }
    return 1;
}
