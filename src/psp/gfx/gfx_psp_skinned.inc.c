#include "src/psp/gfx/gfx_psp_skinned.h"


#include "src/psp/gfx/gfx_psp_skinned_models.inc.c"

enum {
    SKINNED_CELLS = 40,
    SKINNED_FLAGS = GU_WEIGHT_8BIT | GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_NORMAL_8BIT | GU_VERTEX_32BITF |
                    GU_INDEX_16BIT | GU_TRANSFORM_3D,
    SKINNED_WHEEL_PHASES = 18,
    SKINNED_TREAD_PHASES = 8,
};

// a cell holds the texels a wrapped texture covers so the atlas needs no wrapping
typedef struct {
    const void* pixels;
    const u16* palette;
    n64psp_mesh_material material;
    int phase;
    float min[2], max[2];
    int origin[2];
    int size[2];
    int x, y;
} PspSkinnedCell;

typedef struct {
    PspSkinnedCell cells[SKINNED_CELLS];
    u32 count;
    int emit;
    u16 filled[256];
} PspSkinnedBuild;

int PspSkinned_Available(PspSkinnedModelId model) {
    return PspGfxBackend_IsGu() && PspSettings_UseFastGraphics() && !sSkinnedAtlases[sSkinnedModels[model].atlas].failed;
}

static int skinned_wrap(int value, int mask, int mode, int size) {
    int period = mask ? 1 << mask : size;

    if (!mask || (mode & G_TX_CLAMP)) {
        value = value < 0 ? 0 : value >= size ? size - 1 : value;
    }
    if ((mode & G_TX_MIRROR) && mask && (value & period)) value = ~value;
    return value & (period - 1);
}

static u16 skinned_texel(const PspSkinnedCell* cell, int x, int y) {
    const n64psp_mesh_material* material = &cell->material;
    const u8* pixels = cell->pixels;
    int index;
    int i;
    u16 color;
    u16 result;

    x = skinned_wrap(x, material->mask_s, material->cms, material->width);
    y = skinned_wrap(y, material->mask_t, material->cmt, material->height);
    // the outer half of the tread scrolls two rows each tick
    if (cell->phase >= 0 && x < 8) y = (y + cell->phase * 2) & 15;
    index = y * material->width + x;
    if (material->format == G_IM_FMT_RGBA) {
        color = ((const u16*) pixels)[index];
    } else if (material->size == G_IM_SIZ_8b) {
        color = cell->palette[pixels[index]];
    } else {
        color = cell->palette[(pixels[index >> 1] >> ((index & 1) ? 0 : 4)) & 15];
    }
    result = (color & 1) << 15;
    for (i = 0; i < 3; i++) {
        u32 level = psp_gfx_color_transfer_u8(((color >> (11 - i * 5)) & 31) * 255 / 31);

        result |= ((level * 31 + 127) / 255) << (i * 5);
    }
    return result;
}

static float skinned_texel_coord(const n64psp_mesh_vertex* vertex, const n64psp_mesh_material* material, int axis) {
    return vertex->uv[axis] * (65535.0f / 65536.0f / 32.0f) - (axis ? material->ult : material->uls) * 0.25f;
}

// a span only carries the material fields that changed
static void skinned_apply_material(PspGfxDlContext* ctx, PspSkinnedCell* cell, const n64psp_mesh_material* material) {
    n64psp_mesh_material* current = &cell->material;

    if (material->flags & N64PSP_MESH_LOAD_PALETTE) {
        cell->palette = psp_gfx_dl_resolve_ptr(ctx, material->palette_image);
    }
    if (material->flags & N64PSP_MESH_IMAGE) {
        cell->pixels = psp_gfx_dl_resolve_ptr(ctx, material->image);
    }
    if (material->flags & (N64PSP_MESH_IMAGE | N64PSP_MESH_TILE)) {
        current->format = material->format;
        current->size = material->size;
    }
    if (material->flags & N64PSP_MESH_TILE) {
        current->cms = material->cms;
        current->cmt = material->cmt;
        current->mask_s = material->mask_s;
        current->mask_t = material->mask_t;
    }
    if (material->flags & N64PSP_MESH_SIZE) {
        current->width = material->width;
        current->height = material->height;
        current->uls = material->uls;
        current->ult = material->ult;
    }
}

static PspSkinnedCell* skinned_find_cell(PspSkinnedBuild* build, const PspSkinnedCell* wanted) {
    PspSkinnedCell* cell = build->cells;
    u32 i;

    for (i = 0; i < build->count; i++, cell++) {
        if (cell->pixels == wanted->pixels && cell->palette == wanted->palette && cell->phase == wanted->phase &&
            cell->material.uls == wanted->material.uls && cell->material.ult == wanted->material.ult &&
            cell->material.cms == wanted->material.cms && cell->material.cmt == wanted->material.cmt) {
            return cell;
        }
    }
    if (build->count == SKINNED_CELLS || build->emit) return NULL;
    build->count++;
    *cell = *wanted;
    for (i = 0; i < 2; i++) {
        cell->min[i] = 1e6f;
        cell->max[i] = -1e6f;
    }
    return cell;
}

static int skinned_build_atlas(PspSkinnedAtlas* atlas, PspSkinnedBuild* build) {
    int row, col, axis, x;
    u32 i, placed;

    for (i = 0; i < build->count; i++) {
        PspSkinnedCell* cell = &build->cells[i];

        cell->y = -1;
        for (axis = 0; axis < 2; axis++) {
            cell->origin[axis] = (int) floorf(cell->min[axis]) - 1;
            cell->size[axis] = (int) floorf(cell->max[axis]) + 2 - cell->origin[axis];
        }
    }
    // drop each cell in the highest gap starting with the tallest
    for (placed = 0; placed < build->count; placed++) {
        PspSkinnedCell* cell = NULL;

        for (i = 0; i < build->count; i++) {
            if (build->cells[i].y < 0 && (!cell || build->cells[i].size[1] > cell->size[1])) cell = &build->cells[i];
        }
        for (x = 0; x + cell->size[0] <= atlas->size; x++) {
            int y = 0;

            for (col = 0; col < cell->size[0]; col++) {
                if (build->filled[x + col] > y) y = build->filled[x + col];
            }
            if (cell->y < 0 || y < cell->y) {
                cell->x = x;
                cell->y = y;
            }
        }
        if (cell->y < 0 || cell->y + cell->size[1] > atlas->size) return 0;
        for (col = 0; col < cell->size[0]; col++) build->filled[cell->x + col] = cell->y + cell->size[1];
        for (row = 0; row < cell->size[1]; row++) {
            for (col = 0; col < cell->size[0]; col++) {
                int ax = cell->x + col, ay = cell->y + row;

                // ge swizzled blocks hold eight texels by eight rows
                atlas->pixels[((ay >> 3) * (atlas->size / 8) + (ax >> 3)) * 64 + (ay & 7) * 8 + (ax & 7)] =
                    skinned_texel(cell, cell->origin[0] + col, cell->origin[1] + row);
            }
        }
    }
    return 1;
}

static u32 skinned_stride(const PspSkinnedModel* model) {
    return (model->boneCount <= 4 ? 4 : 8) + sizeof(PspGfxGuLitVertex);
}

static u32 skinned_index_count(const PspSkinnedModel* model) {
    return model->movingFirst + PSP_SKINNED_PHASES * model->movingCount;
}

static void skinned_extend(PspSkinnedModel* model, const PspSkinnedPart* part, const n64psp_mesh_vertex* source) {
    const PspSkinnedBone* bone = &model->bones[part->bone];
    float length = 0.0f;
    u32 axis;

    for (axis = 0; axis < 3; axis++) {
        float value = source->position[axis] + part->offset[axis];

        length += value * value;
    }
    length = sqrtf(length);
    for (axis = 0; axis < 3; axis++) {
        float value = bone->spins ? 0.0f : source->position[axis] + part->offset[axis];
        float slack = bone->slack + (bone->spins ? length : 0.0f);

        value += bone->home[axis];
        if (value - slack < model->min[axis]) model->min[axis] = value - slack;
        if (value + slack > model->max[axis]) model->max[axis] = value + slack;
    }
}

static int skinned_span(PspSkinnedModel* model, const PspSkinnedPart* part, PspSkinnedBuild* build,
                        const PspSkinnedCell* current, const n64psp_mesh_vertex* source, u32 count, u32 first,
                        float angle) {
    PspSkinnedCell* cell = skinned_find_cell(build, current);
    u32 stride = skinned_stride(model);
    float sn = sinf(angle), cs = cosf(angle);
    u32 i, axis;

    if (!cell) return 0;
    for (i = 0; i < count; i++, source++) {
        float uv[2];

        for (axis = 0; axis < 2; axis++) uv[axis] = skinned_texel_coord(source, &current->material, axis);
        if (angle != 0.0f) {
            float u = uv[0] - 16.0f, v = uv[1] - 16.0f;

            uv[0] = u * cs + v * sn + 16.0f;
            uv[1] = v * cs - u * sn + 16.0f;
        }
        for (axis = 0; axis < 2; axis++) {
            if (uv[axis] < cell->min[axis]) cell->min[axis] = uv[axis];
            if (uv[axis] > cell->max[axis]) cell->max[axis] = uv[axis];
        }
        skinned_extend(model, part, source);
        if (build->emit) {
            float size = sSkinnedAtlases[model->atlas].size;
            u8* out = model->vertices + (first + i) * stride;

            __builtin_memset(out, 0, stride);
            out[part->bone] = 0x80;
            *(PspGfxGuLitVertex*) (out + stride - sizeof(PspGfxGuLitVertex)) = (PspGfxGuLitVertex) {
                (cell->x + uv[0] - cell->origin[0]) / size, (cell->y + uv[1] - cell->origin[1]) / size,
                0xFFFFFFFFu,
                (s8) source->color[0], (s8) source->color[1], (s8) source->color[2], 0,
                source->position[0] + part->offset[0], source->position[1] + part->offset[1],
                source->position[2] + part->offset[2],
            };
        }
    }
    return 1;
}

static void skinned_indices(const PspSkinnedModel* model, const PspSkinnedBuild* build, const u16* source, u32 count,
                            u32 output, u32 vertex) {
    u32 i;

    for (i = 0; build->emit && i < count; i++) model->indices[output + i] = source[i] + vertex;
}

static int skinned_visit(PspGfxDlContext* ctx, PspSkinnedModel* model, PspSkinnedBuild* build) {
    u32 vertices = 0, indices = 0, moving = 0;
    u32 pass, part, i, phase;

    for (i = 0; i < 3; i++) {
        model->min[i] = 1e6f;
        model->max[i] = -1e6f;
    }
    for (pass = 0; pass < SKINNED_PASSES; pass++) {
        for (part = 0; part < model->partCount; part++) {
            u32 commands, slot = PspGfxRetainedSource_Find(model->parts[part].list, &commands);
            PspGfxDlRetainedCache* cache = slot < PSP_RETAINED_CACHE_SLOTS ? PspGfxRetainedSource_Get(slot) : NULL;
            const PspGfxRetainedProgram* program = cache ? sRetainedPrograms[slot] : NULL;
            PspSkinnedCell current = { 0 };

            if (!program || program->hasZeroNormal) return 0;
            current.phase = -1;
            for (i = 0; model->parts[part].pass == pass && i < program->count; i++) {
                const n64psp_mesh_span* span = &program->spans[i];
                const n64psp_mesh_vertex* source = &cache->mesh.vertices[span->vertex_first];
                const u16* triangles = &cache->mesh.indices[span->first];

                skinned_apply_material(ctx, &current, &span->material);
                if (!span->count) continue;
                if (!current.pixels || !(current.material.format == G_IM_FMT_RGBA
                                             ? current.material.size == G_IM_SIZ_16b
                                             : current.material.format == G_IM_FMT_CI && current.palette)) {
                    return 0;
                }
                if (model->parts[part].moving && (current.material.cms & (G_TX_CLAMP | G_TX_MIRROR))) {
                    int wheel = (current.material.cms & G_TX_CLAMP) != 0;
                    u32 phases = wheel ? SKINNED_WHEEL_PHASES : SKINNED_TREAD_PHASES;
                    PspSkinnedCell cell = current;

                    if (wheel) cell.pixels = D_Tex_800DB4B8;
                    for (phase = 0; phase < phases; phase++) {
                        cell.phase = wheel ? -1 : (int) phase;
                        if (!skinned_span(model, &model->parts[part], build, &cell, source, span->vertex_count,
                                          vertices + phase * span->vertex_count,
                                          wheel ? phase * (-20.0f * (float) M_PI / 180.0f) : 0.0f)) {
                            return 0;
                        }
                    }
                    for (phase = 0; phase < PSP_SKINNED_PHASES; phase++) {
                        skinned_indices(model, build, triangles, span->count,
                                        model->movingFirst + phase * model->movingCount + moving,
                                        vertices + (phase % phases) * span->vertex_count);
                    }
                    vertices += phases * span->vertex_count;
                    moving += span->count;
                } else {
                    if (!skinned_span(model, &model->parts[part], build, &current, source, span->vertex_count,
                                      vertices, 0.0f)) {
                        return 0;
                    }
                    skinned_indices(model, build, triangles, span->count, indices, vertices);
                    vertices += span->vertex_count;
                    indices += span->count;
                }
            }
        }
        model->passEnd[pass] = indices;
    }
    model->movingFirst = indices;
    model->movingCount = moving;
    model->vertexCount = vertices;
    return vertices <= 65535;
}

static int skinned_build(PspGfxDlContext* ctx, PspSkinnedAtlas* atlas, PspSkinnedBuild* build) {
    u32 atlasBytes = atlas->size * atlas->size * sizeof(u16);
    u32 i;

    for (i = 0; i < PSP_SKINNED_MODELS; i++) {
        PspSkinnedModel* model = &sSkinnedModels[i];

        if (&sSkinnedAtlases[model->atlas] != atlas) continue;
        if (!skinned_visit(ctx, model, build)) return 0;
        model->vertices = memalign(64, model->vertexCount * skinned_stride(model));
        model->indices = memalign(64, skinned_index_count(model) * sizeof(u16));
        if (!model->vertices || !model->indices) return 0;
    }
    atlas->pixels = memalign(64, atlasBytes);
    if (!atlas->pixels) return 0;
    __builtin_memset(atlas->pixels, 0, atlasBytes);
    if (!skinned_build_atlas(atlas, build)) return 0;
    build->emit = 1;
    for (i = 0; i < PSP_SKINNED_MODELS; i++) {
        PspSkinnedModel* model = &sSkinnedModels[i];

        if (&sSkinnedAtlases[model->atlas] != atlas) continue;
        if (!skinned_visit(ctx, model, build)) return 0;
        PspGfxBackendGu_SealMeshData(model->vertices, model->vertexCount * skinned_stride(model));
        PspGfxBackendGu_SealMeshData(model->indices, skinned_index_count(model) * sizeof(u16));
    }
    PspGfxBackendGu_SealMeshData(atlas->pixels, atlasBytes);
    return 1;
}

static __attribute__((noinline)) int skinned_prepare(PspGfxDlContext* ctx, PspSkinnedAtlas* atlas) {
    PspSkinnedBuild* build;
    u32 i;

    if (atlas->failed) return 0;
    atlas->failed = 1;
    build = memalign(16, sizeof(*build));
    if (!build) return 0;
    __builtin_memset(build, 0, sizeof(*build));
    if (skinned_build(ctx, atlas, build)) {
        atlas->ready = 1;
        atlas->failed = 0;
    } else {
        for (i = 0; i < PSP_SKINNED_MODELS; i++) {
            PspSkinnedModel* model = &sSkinnedModels[i];

            if (&sSkinnedAtlases[model->atlas] != atlas) continue;
            free(model->vertices);
            free(model->indices);
            model->vertices = NULL;
            model->indices = NULL;
        }
        free(atlas->pixels);
        atlas->pixels = NULL;
    }
    free(build);
    return atlas->ready;
}

static const Matrix* skinned_resolve(const Mtx* matrix, Matrix* storage) {
    if (PspFrameInterpolation_ResolveMatrix(matrix, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW, storage)) {
        return storage;
    }
    return (const Matrix*) matrix;
}

// draw the original limbs when the model or its lighting is unsupported
static __attribute__((noinline)) void skinned_restore(PspGfxDlContext* ctx, const PspSkinnedModel* model,
                                                      const Mtx* matrices, u32 depth) {
    Gfx list[5];
    Matrix matrix __attribute__((aligned(16)));
    Matrix storage __attribute__((aligned(16)));
    u32 pass = SKINNED_LIT;
    u32 part, i;

    for (part = 0; part < model->partCount; part++) {
        const PspSkinnedPart* source = &model->parts[part];
        Gfx* out = list;

        matrix = *skinned_resolve(&matrices[source->bone], &storage);
        for (i = 0; i < 3; i++) {
            matrix.m[3][i] += source->offset[0] * matrix.m[0][i] + source->offset[1] * matrix.m[1][i] +
                              source->offset[2] * matrix.m[2][i];
        }
        if (source->pass != pass) {
            pass = source->pass;
            if (pass == SKINNED_LIT_OPEN) {
                gSPClearGeometryMode(out++, G_CULL_BACK);
            } else {
                gSPDisplayList(out++, gRcpSetupDLs[SETUPDL_60]);
            }
        }
        PSP_RENDERER_DL_MTXF(out++, &matrix, G_MTX_NOPUSH | G_MTX_LOAD | G_MTX_MODELVIEW);
        gSPDisplayList(out++, source->list);
        if (part + 1 == model->partCount && pass == SKINNED_LIT_OPEN) gSPSetGeometryMode(out++, G_CULL_BACK);
        gSPEndDisplayList(out++);
        psp_gfx_dl_run_internal(ctx, list, depth + 1);
    }
}

static int skinned_bounds(const PspGfxDlContext* ctx, const PspSkinnedModel* model, const Matrix* matrix, float side) {
    float center[3], extent[3];
    u32 i;

    for (i = 0; i < 3; i++) {
        center[i] = (model->min[i] + model->max[i]) * 0.5f;
        extent[i] = (model->max[i] - model->min[i]) * 0.5f;
    }
    return psp_gfx_dl_retained_classify_bounds_exact(center, extent, (const n64psp_mat4f*) matrix,
                                                     (const n64psp_mat4f*) ctx->projection, side);
}

static __attribute__((noinline)) void psp_gfx_dl_submit_skinned(PspGfxDlContext* ctx, const Gfx* record, u32 depth) {
    static const float identity[16] __attribute__((aligned(16))) = {
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
    };
    u32 id = record->words.w0 & 255;
    u32 phase = (record->words.w0 >> 8) & 255;
    const Mtx* matrices = (const Mtx*) (uintptr_t) record->words.w1;
    PspSkinnedModel* model;
    PspSkinnedAtlas* atlas;
    Matrix bone __attribute__((aligned(16)));
    const PspGfxGuMeshLighting* lighting = NULL;
    PspGfxDrawState state = { 0 };
    const Matrix* root;
    float side;
    u32 pass, first, i, flags, drawsBefore;

    if (id >= PSP_SKINNED_MODELS || phase >= PSP_SKINNED_PHASES) return;
    model = &sSkinnedModels[id];
    atlas = &sSkinnedAtlases[model->atlas];
    state.viewport = psp_gfx_dl_resolve_viewport(ctx, NULL, 0, &ctx->projection[0][0]);
    side = PspGfxBackendGu_MeshSideClipSupported(state.viewport) ? 8.0f : 1.0f;
    if ((atlas->ready || skinned_prepare(ctx, atlas)) && ctx->hasProjection && !psp_gfx_dl_has_subviewport(ctx) &&
        ctx->hudCanvasScaleX == 1.0f) {
        int bounds;

        root = skinned_resolve(&matrices[0], &bone);
        bounds = skinned_bounds(ctx, model, root, side);
        if (bounds == RETAINED_CULL) return;
        if (bounds == RETAINED_ADMIT) {
            if (ctx->lightingStateDirty) psp_gfx_dl_prepare_effective_lights(ctx);
            lighting = psp_gfx_dl_retained_lighting(ctx, 0);
        }
    }
    if (!lighting || !PspGfxBackendGu_BeginStaticMesh(4)) {
        skinned_restore(ctx, model, matrices, depth);
        return;
    }

    psp_gfx_dl_pool_drain(ctx, PSP_PROFILE_FLUSH_OTHER);
    psp_gfx_dl_retained_update_fog_cache(ctx, (ctx->otherModeL >> 30) == G_BL_CLR_FOG);
    state.depthTest = 1;
    state.depthWrite = 1;
    state.fog = sRetainedFogCache.enabled;
    state.fogColor = sRetainedFogCache.color;
    state.fogStart = sRetainedFogCache.start;
    state.fogEnd = sRetainedFogCache.end;
    state.projectionMatrix = &ctx->projection[0][0];
    state.projectionSerial = ctx->projectionSerial;
    atlas->texture = PspGfxGuTexture_Place(atlas->texture, atlas->pixels, atlas->size, atlas->size);
    state.texture = atlas->texture;
    state.textureEnv = PSP_GFX_TEX_MODULATE;
    state.wrapS = state.wrapT = PSP_GFX_WRAP_CLAMP;
    state.alphaTest = psp_gfx_dl_alpha_test_enabled(ctx);
    flags = SKINNED_FLAGS | GU_WEIGHTS(model->boneCount);

    drawsBefore = gPspGfxGuDraws;
    for (i = 0; i < model->boneCount; i++) {
        u32* words = PspGfxBackendGu_SetBone(i, &(i ? skinned_resolve(&matrices[i], &bone) : root)->m[0][0]);

        if (sRun.mode == RUNS_RECORD) runs_patch(words, &matrices[i], 0.0f, RUNS_BONE);
    }
    for (pass = 0, first = 0; pass < SKINNED_PASSES; first = model->passEnd[pass++]) {
        u32 moving = pass == SKINNED_LIT ? model->movingCount : 0;

        if (model->passEnd[pass] == first && !moving) continue;
        if (!PspGfxBackendGu_BeginMeshDraw(&state, identity, 0, pass == SKINNED_LIT,
                                           pass == SKINNED_UNLIT ? NULL : lighting)) {
            break;
        }
        if (model->passEnd[pass] != first) {
            PspGfxBackendGu_DrawMeshSpan(model->vertices, model->indices + first, model->passEnd[pass] - first, flags,
                                         &state, NULL, 0, 0);
        }
        if (moving) {
            PspGfxBackendGu_DrawMeshSpan(model->vertices, model->indices + model->movingFirst + phase * moving, moving,
                                         flags, &state, NULL, 0, 0);
        }
    }
    sRun.meshDraws += gPspGfxGuDraws - drawsBefore;
    psp_gfx_dl_mark_effective_material_dirty(ctx);
    ctx->effectiveDepth.dirty = 1;
    ctx->effectiveFog.dirty = 1;
}
