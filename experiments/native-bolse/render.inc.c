#include "experiments/native-bolse/world.h"
#include <pspgu.h>
#include <pspkernel.h>
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
#include "sf64level.h"
#include "src/psp/gfx/gfx_psp_gu_texture.h"
#include "src/psp/gfx/native_world/package.inc.c"
#endif
extern void World_GuEnter(void);
extern void World_GuLeave(void);

enum { WORLD_ALPHA_DEFAULT, WORLD_ALPHA_RGBA16, WORLD_ALPHA_RGBA32, WORLD_ALPHA_IA16 };
typedef struct { unsigned offset; u16 width,height; u8 psm,clampS,clampT,alpha; } WorldTexture;
typedef struct { unsigned vertices,indices; short material; u16 count,vertexCount; } WorldSpan;
typedef struct { const Gfx* source; u16 first,count; } WorldModel;
typedef struct { float u,v; u8 normal[4]; float x,y,z; } WorldVertex;
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
typedef struct {
    const u16* image;
    const u16* tail;
    u32 ref;
    u16 width, height, headWords;
} WorldTextureBank;
typedef struct {
    const u16* pixels;
    u16 width, height;
    u8 mirrorS, clampS, mirrorT, clampT;
} WorldCacheTexture;
typedef struct { float center[3], extent[3]; u16 count; } WorldClipSection;
enum { WORLD_SHARED_NONE, WORLD_SHARED_PALETTE, WORLD_SHARED_GLOW, WORLD_SHARED_ARC,
       WORLD_SHARED_LASER, WORLD_SHARED_SHADOW, WORLD_SHARED_PARTICLE };
typedef struct {
    u32 outputs;
    u16 image, tile, size, lutEnabled;
    float center[3], extent[3];
    u16 slots[32];
    u8 expanded, coverage, automatic, shared;
    u16 palette;
    u16 sharedMaterial;
    u8 inherited, cached;
} WorldMeshInfo;
#endif
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
#include "build/experiments/native-bolse/manual-gen/geometry.inc.c"
_Static_assert(sizeof(WorldMeshInfo) == 112 && sizeof(WorldTexture) == 12 &&
               sizeof(WorldSpan) == 16 && sizeof(WorldClipSection) == 28 && sizeof(WorldVertex) == 24,
               "native world package layout");
#include "experiments/native-bolse/residency.inc.c"
#else
#include "build/experiments/native-bolse/gen/geometry.inc.c"
#define WORLD_DATA_PATH "build/experiments/native-bolse/gen/geometry.bin"
extern const u8 worldData[];
__asm__(".pushsection .rodata\n.balign 64\nworldData:\n.incbin \"" WORLD_DATA_PATH "\"\n.popsection");

static inline const void* World_Resource(unsigned offset) { return worldData + offset; }
static inline const WorldTexture* World_Texture(unsigned material) { return &sTextures[material]; }
static inline const WorldSpan* World_Span(unsigned span) { return &sSpans[span]; }
#endif

#ifdef PSP_NATIVE_WORLD_EXPERIMENT
static const void* World_RadioAtlas(void) { return World_Resource(WORLD_RADIO_ATLAS); }

static const void* World_TextureBank(const void* image, unsigned width, unsigned height) {
    for (const WorldTextureBank* bank = sWorldBanks; bank->image; bank++) {
        if (bank->image == image && bank->width == width && bank->height == height) {
            const void* pixels = World_Resource(bank->ref);
            if (pixels) return pixels;
            // Reconstruct the compatibility load when the package is unavailable
            static u16 sWorldBankFallback[WORLD_BANK_FALLBACK_WORDS] __attribute__((aligned(16)));
            static const WorldTextureBank* last;
            if (last != bank) {
                if (last) PspGfxGuTexture_InvalidateRgba16(sWorldBankFallback);
                __builtin_memcpy(sWorldBankFallback, image, bank->headWords * sizeof(u16));
                __builtin_memcpy(sWorldBankFallback + bank->headWords, bank->tail,
                                 (width * height - bank->headWords) * sizeof(u16));
                last = bank;
            }
            return sWorldBankFallback;
        }
    }
    return image;
}
#endif

int World_Model(const Gfx* child) {
    static short table[MODEL_COUNT < 128 ? 256 : MODEL_COUNT < 256 ? 512 :
                       MODEL_COUNT < 512 ? 1024 : MODEL_COUNT < 1024 ? 2048 : 4096];
    const unsigned mask = ARRAY_COUNT(table) - 1;
    _Static_assert(MODEL_COUNT * 2 < ARRAY_COUNT(table), "world model table capacity");
    static int ready;
    if (!ready) {
        for (unsigned i=0; i<MODEL_COUNT; i++) {
            unsigned k=((uintptr_t)sModels[i].source >> 3) & mask;
            while (table[k] && sModels[table[k]-1].source != sModels[i].source) k=(k+1)&mask;
            if (!table[k]) table[k]=i+1;
        }
        ready=1;
    }
    unsigned k=((uintptr_t)child >> 3) & mask;
    while (table[k]) {
        int id=table[k]-1;
        if (sModels[id].source == child) return id;
        k=(k+1)&mask;
    }
    return -1;
}

int World_BolseModel(const Gfx* child) {
    int model = World_Model(child);
#ifdef PSP_NATIVE_WORLD_EXPERIMENT
    if (model >= 0) {
        unsigned package = sWorldModelPackages[model];
        if ((sWorldModelFlags[model] & 1) ||
            (package != 1 && package != World_PackageForLevel(LEVEL_BOLSE))) return -1;
    }
#endif
    return model;
}

static u32 World_Color(u32 rgba) {
    return GU_RGBA(gPspGfxColorTransferLut[rgba >> 24], gPspGfxColorTransferLut[(rgba >> 16) & 255],
                   gPspGfxColorTransferLut[(rgba >> 8) & 255], rgba & 255);
}

static void World_BindTexture(int material) {
    const WorldTexture* tex = World_Texture(material);
    sceGuTexMode(tex->psm, 0, 0, 1);
    sceGuTexImage(0, tex->width, tex->height, tex->width, World_Resource(tex->offset));
    sceGuTexWrap(tex->clampS ? GU_CLAMP : GU_REPEAT, tex->clampT ? GU_CLAMP : GU_REPEAT);
}

typedef struct {
    int material;
    u32 scale;
} WorldTextureBinding;

static void World_BindSpan(WorldTextureBinding* binding, int material, u32 scale) {
    const WorldTexture* tex = World_Texture(material);
    int changed = binding->material != material;

    if (changed) {
        World_BindTexture(material);
        binding->material = material;
        gWorldStats.materials++;
    }
    if (changed || binding->scale != scale) {
        sceGuTexScale((float)(scale >> 16) / (65536.0f * tex->width),
                      (float)(scale & 0xffff) / (65536.0f * tex->height));
        binding->scale = scale;
    }
}

static void World_SetProjection(const PspGfxDlContext* ctx) {
    static const ScePspFMatrix4 identity = {.x={1,0,0,0},.y={0,1,0,0},.z={0,0,1,0},.w={0,0,0,1}};
    World_GuEnter();
    sceGuSetMatrix(GU_PROJECTION, (const ScePspFMatrix4*)ctx->projection);
    sceGuSetMatrix(GU_VIEW, &identity);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuShadeModel(GU_SMOOTH);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexOffset(0, 0);
}

static void World_SetTint(u32 color, int lit, int tintDiffuse) {
    sceGuColor(color);
    if (lit) sceGuModelColor(0, color, tintDiffuse ? color & 0x00ffffff : 0x00ffffff, 0);
}

static void World_DrawSpan(const WorldSpan* span, const WorldVertex* vertices) {
    sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_NORMAL_8BIT | GU_VERTEX_32BITF |
        GU_INDEX_16BIT | GU_TRANSFORM_3D, span->count, World_Resource(span->indices), vertices);
    gWorldStats.draws++;
    gWorldStats.indices += span->count;
}

static void World_GenerateUv(WorldVertex* dst, const WorldVertex* src, unsigned count,
                             const n64psp_mat4f* modelview, u32 geometry) {
    n64psp_packed_vertex input[32] __attribute__((aligned(16)));
    n64psp_texcoord_s10_5 uv[32] __attribute__((aligned(16)));
    for (unsigned first = 0; first < count; first += 32) {
        unsigned size = count - first < 32 ? count - first : 32;
        __builtin_memset(input, 0, sizeof(input));
        for (unsigned i = 0; i < size; i++) {
            for (unsigned axis = 0; axis < 3; axis++) input[i].attribute[axis] = (s8)src[first + i].normal[axis];
        }
        n64psp_texgen_snorm8_batch(uv, modelview, input,
            (geometry & G_TEXTURE_GEN_LINEAR) ? N64PSP_TEXGEN_LINEAR : N64PSP_TEXGEN_SPHERICAL, size);
        for (unsigned i = 0; i < size; i++) {
            dst[first + i] = src[first + i];
            dst[first + i].u = (float)uv[i].s / 32.0f;
            dst[first + i].v = (float)uv[i].t / 32.0f;
        }
    }
}

static int World_ResolveModelview(const Mtx* matrix, Matrix* output) {
    if (PspFrameInterpolation_ResolveMatrix(matrix, G_MTX_LOAD, output)) return 1;
    __builtin_memcpy(output, matrix, sizeof(*output));
    return 0;
}

static void World_Light(const Light* light) {
    if (!light) return;
    const Ambient* amb=(const Ambient*)((const u8*)light-sizeof(Ambient));
    const u8* a=amb->l.col;
    sceGuAmbient(GU_RGBA(gPspGfxColorTransferLut[a[0]],gPspGfxColorTransferLut[a[1]],gPspGfxColorTransferLut[a[2]],255));
    sceGuSpecular(0.5f);
    for (int i=0;i<2;i++) {
        const Light* l=light+i*4;
        ScePspFVector3 dir={l->l.dir[0],l->l.dir[1],l->l.dir[2]};
        const u8* c=l->l.col;
        u8 diffuse[3];
        for (int channel = 0; channel < 3; channel++) {
            float peak = psp_gfx_dl_remap_lighting(a[channel] + c[channel] * (i ? 1.5f : 2.0f));
            float response = (peak - gPspGfxColorTransferLut[a[channel]]) * 1.41421356f;
            diffuse[channel] = response >= 255 ? 255 : (u8)response;
        }
        sceGuLight(i,GU_DIRECTIONAL,GU_POWERED_DIFFUSE,&dir);
        sceGuLightColor(i,GU_DIFFUSE,GU_RGBA(diffuse[0],diffuse[1],diffuse[2],255));
        sceGuEnable(i ? GU_LIGHT1 : GU_LIGHT0);
    }
}

#ifdef NATIVE_WORLD_CENSUS
static void World_CensusBolse(const WorldInstance* instance, const Gfx* asset);
#endif

static __attribute__((noinline)) void World_Render(PspGfxDlContext* ctx, u32 pool) {
    if (pool>=GFX_TASK_POOL_COUNT) return;
    const WorldPacket* packet=&gWorldPackets[pool];
    unsigned begin=sceKernelGetSystemTimeLow();
    World_SetProjection(ctx);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuTexFilter(GU_LINEAR,GU_LINEAR);
    sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);
    sceGuBlendFunc(GU_ADD,GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,0,0);
    sceGuAlphaFunc(GU_GREATER,0,255);
    sceGuEnable(GU_ALPHA_TEST);
    sceGuColorMaterial(0);
    sceGuModelColor(0,0xffffffff,0xffffffff,0);
    sceGuLightMode(GU_SINGLE_COLOR);
    sceGuDisable(GU_LIGHT2);
    sceGuDisable(GU_LIGHT3);
    sceGuFrontFace(GU_CCW);
    PspGfxDlFogProjection fogProjection;
    float fogColor[4], fogStart, fogEnd;
    if (packet->hasFog) {
        ctx->fogMul=(s16)(packet->fog >> 16);
        ctx->fogOffset=(s16)packet->fog;
    }
    psp_gfx_dl_get_fog_projection(ctx->fogProjection,&fogProjection);
    psp_gfx_dl_resolve_fog_values(ctx,1,&fogProjection,fogColor,&fogStart,&fogEnd);
    if (fogEnd > fogStart) sceGuFog(fogStart,fogEnd,0xff000000);
    WorldTextureBinding binding = {-1, 0};
    const Mtx* lastMtx=NULL;
    Matrix modelview __attribute__((aligned(16)));
    const Light* lastLight=NULL;
    const WorldVertex* arcs=NULL;
    for (int i=0; i<packet->count; i++) {
        const WorldInstance* inst=packet->instances+i;
        const WorldModel* model=sModels+inst->model;
#ifdef NATIVE_WORLD_CENSUS
        World_CensusBolse(inst, model->source);
#endif
        if (lastMtx!=inst->matrix) {
            int lerp=World_ResolveModelview(inst->matrix, &modelview);
            sceGuSetMatrix(GU_MODEL,(const ScePspFMatrix4*)&modelview);
            gWorldStats.interp+=lerp;
            lastMtx=inst->matrix;
        }
        int lit=(inst->geometry&G_LIGHTING)!=0;
        int translucent=inst->setup==38 || inst->setup==40 || inst->setup==41 || inst->setup==49 || inst->setup==46 || inst->setup==64 ||
                        inst->setup==66 || inst->setup==67 || inst->setup==14 || inst->setup==43;
        if (lit && inst->light && lastLight!=inst->light) {
            World_Light(inst->light);
            lastLight=inst->light;
        }
        if (lit) sceGuEnable(GU_LIGHTING); else sceGuDisable(GU_LIGHTING);
        if (inst->geometry&G_CULL_BACK) sceGuEnable(GU_CULL_FACE); else sceGuDisable(GU_CULL_FACE);
        if ((inst->geometry&G_FOG) && fogEnd > fogStart) sceGuEnable(GU_FOG); else sceGuDisable(GU_FOG);
        if (inst->setup==38) sceGuDisable(GU_DEPTH_TEST); else sceGuEnable(GU_DEPTH_TEST);
        if (translucent) sceGuEnable(GU_BLEND); else sceGuDisable(GU_BLEND);
        sceGuDepthMask(translucent ? GU_TRUE : GU_FALSE);
        u32 color=(translucent || inst->setup==27 || inst->setup==34) ? World_Color(inst->prim) : 0xffffffff;
        if (inst->setup==40) {
            sceGuTexFunc(GU_TFX_REPLACE,GU_TCC_RGBA);
        } else if (inst->setup==38 || inst->setup==49 || inst->setup==67) {
            sceGuTexFunc(GU_TFX_BLEND,GU_TCC_RGBA);
            sceGuTexEnvColor(color & 0xffffff);
            color=(World_Color(inst->env)&0xffffff) | (color&0xff000000);
        } else {
            sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);
        }
        World_SetTint(color, lit, inst->setup == 27);
        for (int j=0;j<model->count;j++) {
            const WorldSpan* span=World_Span(model->first+j);
            int m=span->material<0 ? sGroundMaterials[inst->ground] : span->material;
            if (inst->model==MODEL_aBoBaseShieldDL) m=sShieldMaterials[packet->shieldPhase];
            World_BindSpan(&binding, m, inst->textureScale);
            const WorldVertex* verts=(const WorldVertex*)(World_Resource(span->vertices));
            if ((inst->geometry & (G_LIGHTING | G_TEXTURE_GEN)) == (G_LIGHTING | G_TEXTURE_GEN)) {
                WorldVertex* generated = sceGuGetMemory(sizeof(*generated) * span->vertexCount);
                World_GenerateUv(generated, verts, span->vertexCount, (const n64psp_mat4f*)&modelview, inst->geometry);
                verts = generated;
            }
            if (inst->model==MODEL_aBoBaseElectricArcDL) {
                if (!arcs) {
                    WorldVertex* live=sceGuGetMemory(sizeof(*live)*span->vertexCount);
                    for (int n=0;n<span->vertexCount;n++) {
                        live[n]=verts[n];
                        const s16* p=packet->arc[sArcMap[n]];
                        live[n].x=p[0]; live[n].y=p[1]; live[n].z=p[2];
                    }
                    arcs=live;
                }
                verts=arcs;
            }
            World_DrawSpan(span, verts);
        }
    }
    sceGuTexScale(1,1);
    sceGuTexOffset(0,0);
    sceGuColor(0xffffffff);
    World_GuLeave();
    gWorldStats.passes++;
    gWorldStats.objects=packet->count;
    gWorldStats.prep=packet->prep;
    gWorldStats.pack=packet->pack;
    gWorldStats.worldUs=sceKernelGetSystemTimeLow()-begin;
}
