#include "experiments/native-bolse/world.h"
#include <pspgu.h>
#include <pspkernel.h>
extern void World_GuEnter(void);
extern void World_GuLeave(void);

typedef struct { unsigned offset; u16 width,height; u8 alpha4,clampS,clampT; } WorldTexture;
typedef struct { unsigned vertices,indices; short material; u16 count,vertexCount; } WorldSpan;
typedef struct { const Gfx* source; u16 first,count; } WorldModel;
typedef struct { float u,v; u8 normal[4]; float x,y,z; } WorldVertex;
#include "build/experiments/native-bolse/gen/geometry.inc.c"
extern const u8 worldData[];
__asm__(".pushsection .rodata\n.balign 64\nworldData:\n.incbin \"build/experiments/native-bolse/gen/geometry.bin\"\n.popsection");

int World_Model(const Gfx* child) {
    static short table[128];
    static int ready;
    if (!ready) {
        for (unsigned i=0; i<MODEL_COUNT; i++) {
            unsigned k=((uintptr_t)sModels[i].source >> 3) & 127;
            while (table[k]) k=(k+1)&127;
            table[k]=i+1;
        }
        ready=1;
    }
    unsigned k=((uintptr_t)child >> 3) & 127;
    while (table[k]) {
        int id=table[k]-1;
        if (sModels[id].source == child) return id;
        k=(k+1)&127;
    }
    return -1;
}

static u32 World_Color(u32 rgba) {
    return __builtin_bswap32(rgba);
}

static void World_Light(const Light* light) {
    if (!light) return;
    const Ambient* amb=(const Ambient*)((const u8*)light-sizeof(Ambient));
    const u8* a=amb->l.col;
    sceGuAmbient(GU_RGBA(a[0],a[1],a[2],255));
    for (int i=0;i<2;i++) {
        const Light* l=light+i*4;
        ScePspFVector3 dir={l->l.dir[0],l->l.dir[1],l->l.dir[2]};
        u8* c=(u8*)l->l.col;
        sceGuLight(i,GU_DIRECTIONAL,GU_DIFFUSE,&dir);
        sceGuLightColor(i,GU_DIFFUSE,GU_RGBA(c[0],c[1],c[2],255));
        sceGuEnable(i ? GU_LIGHT1 : GU_LIGHT0);
    }
}

static void World_Render(PspGfxDlContext* ctx, u32 pool) {
    if (pool>=GFX_TASK_POOL_COUNT) return;
    const WorldPacket* packet=&gWorldPackets[pool];
    unsigned begin=sceKernelGetSystemTimeLow();
    World_GuEnter();
    const ScePspFMatrix4 identity={.x={1,0,0,0},.y={0,1,0,0},.z={0,0,1,0},.w={0,0,0,1}};
    sceGuSetMatrix(GU_PROJECTION,(const ScePspFMatrix4*)ctx->projection);
    sceGuSetMatrix(GU_VIEW,&identity);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuShadeModel(GU_SMOOTH);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexFilter(GU_LINEAR,GU_LINEAR);
    sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);
    sceGuTexOffset(0,0);
    sceGuBlendFunc(GU_ADD,GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,0,0);
    sceGuAlphaFunc(GU_GREATER,0,255);
    sceGuEnable(GU_ALPHA_TEST);
    sceGuColorMaterial(0);
    sceGuModelColor(0,0xffffffff,0xffffffff,0);
    sceGuLightMode(GU_SINGLE_COLOR);
    sceGuDisable(GU_LIGHT2);
    sceGuDisable(GU_LIGHT3);
    sceGuFrontFace(GU_CCW);
    sceGuFog(5500,12500,0xff000000);
    int material=-1;
    const Mtx* lastMtx=NULL;
    const Light* lastLight=NULL;
    const WorldVertex* arcs=NULL;
    for (int i=0; i<packet->count; i++) {
        const WorldInstance* inst=packet->instances+i;
        const WorldModel* model=sModels+inst->model;
        if (lastMtx!=inst->matrix) {
            Matrix interpolated __attribute__((aligned(16)));
            int lerp=PspFrameInterpolation_ResolveMatrix(inst->matrix,G_MTX_LOAD,&interpolated);
            sceGuSetMatrix(GU_MODEL,(const ScePspFMatrix4*)(lerp ? (const void*)&interpolated : (const void*)inst->matrix));
            gWorldStats.interp+=lerp;
            lastMtx=inst->matrix;
        }
        int lit=(inst->geometry&G_LIGHTING)!=0;
        int translucent=inst->setup==41 || inst->setup==49 || inst->setup==46 || inst->setup==64 ||
                        inst->setup==66 || inst->setup==67 || inst->setup==14 || inst->setup==43;
        if (lit && inst->light && lastLight!=inst->light) {
            World_Light(inst->light);
            lastLight=inst->light;
        }
        if (lit) sceGuEnable(GU_LIGHTING); else sceGuDisable(GU_LIGHTING);
        if (inst->geometry&G_CULL_BACK) sceGuEnable(GU_CULL_FACE); else sceGuDisable(GU_CULL_FACE);
        if (inst->geometry&G_FOG) sceGuEnable(GU_FOG); else sceGuDisable(GU_FOG);
        if (translucent) sceGuEnable(GU_BLEND); else sceGuDisable(GU_BLEND);
        sceGuDepthMask(translucent ? GU_TRUE : GU_FALSE);
        u32 color=(translucent || inst->setup==34) ? World_Color(inst->prim) : 0xffffffff;
        if (inst->setup==49 || inst->setup==67)
            color=(World_Color(inst->env)&0xffffff) | (color&0xff000000);
        sceGuColor(color);
        if (lit) sceGuAmbientColor(color);
        for (int j=0;j<model->count;j++) {
            const WorldSpan* span=sSpans+model->first+j;
            int m=span->material<0 ? sGroundMaterials[inst->ground] : span->material;
            const WorldTexture* tex=sTextures+m;
            if (m!=material) {
                sceGuTexMode(tex->alpha4 ? GU_PSM_4444 : GU_PSM_5551,0,0,1);
                sceGuTexImage(0,tex->width,tex->height,tex->width,worldData+tex->offset);
                sceGuTexWrap(tex->clampS ? GU_CLAMP : GU_REPEAT,tex->clampT ? GU_CLAMP : GU_REPEAT);
                sceGuTexScale(1.0f/tex->width,1.0f/tex->height);
                sceGuTexOffset(0,inst->model==MODEL_aBoBaseShieldDL ? (packet->tick%8)*2.0f/tex->height : 0);
                material=m;
                gWorldStats.materials++;
            }
            const WorldVertex* verts=(const WorldVertex*)(worldData+span->vertices);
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
            sceGuDrawArray(GU_TRIANGLES,GU_TEXTURE_32BITF|GU_NORMAL_8BIT|GU_VERTEX_32BITF|GU_INDEX_16BIT|GU_TRANSFORM_3D,
                           span->count,worldData+span->indices,verts);
            gWorldStats.draws++;
            gWorldStats.indices+=span->count;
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
