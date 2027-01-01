#include "experiments/native-bolse/world.h"
#include "src/psp/audio_mode.h"
#include "src/psp/audio_me.h"
#include <pspdisplay.h>
#include <psppower.h>
extern int Bench_SimulationFrame(void);
extern u32 sOps[256], sTargets[512], sTargetCount;
extern Gfx gRcpSetupDLs[][9];
int World_Gu(void) { return PspGfxBackend_IsGu(); }
void World_SaveAudit(void) {
    FILE* f = fopen("host0:/native-bolse/audit.txt","w");
    if (!f) return;
    fprintf(f,"base %08lx\n",(unsigned long)gRcpSetupDLs);
    for (unsigned i=0; i<256; i++) if (sOps[i]) fprintf(f,"op %02x %lu\n",i,sOps[i]);
    for (unsigned i=0; i<sTargetCount; i++) fprintf(f,"dl %08lx\n",sTargets[i]);
    fclose(f);
}

int gWorldMode;
WorldStats gWorldStats;
static int sArmed, sFirst = -1;
static unsigned sCount, sLast;
typedef struct { u32 tick, interval, front, sync, audio, me; WorldStats w; } Frame;
extern unsigned gBenchDraws,gBenchVertices,gBenchTriangles,gBenchTexBinds,gBenchFinish,gBenchWait,gBenchPublications;
extern void World_TextureBytes(unsigned* ram,unsigned* edram);
typedef struct { unsigned draws,vertices,triangles,binds,finish,wait,published,ram,edram,gameDraw,signature,tick; } DeviceSample;
static DeviceSample sDevice[1200];
static Frame sFrames[1200];
static u16 sImages[2][272][480];
static int sImageTicks[2] = {-1,-1};

void World_ResetStats(void) {
    gWorldStats.draws = gWorldStats.indices = gWorldStats.materials = gWorldStats.passes = 0;
    gWorldStats.objects = gWorldStats.interp = gWorldStats.worldUs = 0;
}
#include "experiments/native-bolse/isolate.inc.c"
int Bench_Scene(void) {
    FILE* f = fopen("host0:/native-bolse/mode.txt","r");
    gWorldMode = f ? fgetc(f) : 'n';
    if (f) fclose(f);
    return 'b';
}
void Bench_Arm(void) {
    PspFrameScheduler_SetPresentationHz(60);
    PspAudioMode_Request(gWorldMode == 'i' ? PSP_AUDIO_OFF : PSP_AUDIO_ASYNC);
    sArmed = 1;
}
static void Bench_Image(void) {
    int tick = Bench_SimulationFrame() - sFirst;
    if (!sArmed || sFirst < 0) return;
    int i = tick >= 440 ? 1 : 0;
    if (tick < 185 || sImageTicks[i] >= 0) return;
    int stride, format;
    u16* buf = PspGfxDevice_GetOverlayFrameBuffer(&stride, &format);
    if (!buf || stride < 480 || format != PSP_DISPLAY_PIXEL_FORMAT_565) return;
    buf = (u16*)((uintptr_t)buf | 0x40000000);
    for (int y=0; y<272; y++) __builtin_memcpy(sImages[i][y],buf+y*stride,960);
    sImageTicks[i]=tick;
}
static void Bench_Record(SPTask* task, unsigned front, unsigned sync) {
    if (!sArmed) return;
    int frame = Bench_SimulationFrame();
    if (frame < 0) return;
    unsigned now = sceKernelGetSystemTimeLow();
    if (sFirst < 0) sFirst = frame;
    int tick = frame - sFirst;
    if (tick >= 25 && sLast && sCount < 1200) {
        DeviceSample* d=sDevice+sCount;
        *d=(DeviceSample){gBenchDraws,gBenchVertices,gBenchTriangles,gBenchTexBinds,gBenchFinish,gBenchWait,gBenchPublications};
        World_TextureBytes(&d->ram,&d->edram);
        const WorldPacket* packet=&gWorldPackets[Graphics_GetTaskPool(task)];
        d->gameDraw=packet->gameDraw;
        d->signature=packet->signature;
        d->tick=packet->tick;
        gWorldStats.prep=packet->prep;
        gWorldStats.pack=packet->pack;
        sFrames[sCount++] = (Frame){tick,now-sLast,front,sync,PspAudioMode_GetActive(),PspAudioMe_IsActive(),gWorldStats};
    }
    sLast=now;
    if (tick < 480 && sCount < 1200) return;
    sArmed = 0;
    if (gWorldMode == 'a') World_SaveAudit();
    Bench_SaveIsolated();
    for (int i=0;i<2;i++) {
        char path[80];
        snprintf(path,sizeof(path),"host0:/native-bolse/view-%d.rgb565",sImageTicks[i]);
        FILE* f=fopen(path,"wb");
        if (f) { fwrite(sImages[i],1,sizeof(sImages[i]),f); fclose(f); }
    }
    FILE* f=fopen("host0:/native-bolse/frames.csv","w");
    if (!f) return;
    fprintf(f,"tick,interval,front,sync,audio,me,prep,pack,draws,indices,materials,passes,missed,objects,interp,world_us,cpu_mhz,all_draws,all_vertices,all_triangles,texture_binds,finish_us,ge_wait_us,publications,cache_ram,cache_edram,game_draw_us,signature,game_tick\n");
    int mhz=scePowerGetCpuClockFrequencyInt();
    for (unsigned i=0;i<sCount;i++) {
        Frame* r=sFrames+i;
        WorldStats* w=&r->w;
        DeviceSample* d=sDevice+i;
        fprintf(f,"%lu,%lu,%lu,%lu,%lu,%lu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%d,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",r->tick,r->interval,r->front,r->sync,r->audio,r->me,w->prep,w->pack,w->draws,w->indices,w->materials,w->passes,w->missed,w->objects,w->interp,w->worldUs,mhz,d->draws,d->vertices,d->triangles,d->binds,d->finish,d->wait,d->published,d->ram,d->edram,d->gameDraw,d->signature,d->tick);
    }
    fclose(f);
    f=fopen("host0:/native-bolse/done","w");
    if (f) { fprintf(f,"%u\n",sCount); fclose(f); }
}
