typedef struct {
    u32 tick, phase, interval, frontend, sync, world, interpolated, draws, vertices;
} IsolatedFrame;

static IsolatedFrame sIsolated[6 * 24];
static unsigned sIsolatedCount, sIsolatedWindow;
extern float World_SampleAlpha(float alpha);

static void Bench_Isolate(SPTask* task, unsigned taskIndex) {
    static const int ticks[] = {112,173,229,411,437,467};
    if (gWorldMode != 'i' || sFirst < 0 || sIsolatedWindow >= 6) return;
    int tick = Bench_SimulationFrame()-sFirst;
    if (tick < ticks[sIsolatedWindow]) return;
    float previous = World_SampleAlpha(0);
    if (previous < 0) return;
    sIsolatedWindow++;
    unsigned last = sceKernelGetSystemTimeLow();
    for (unsigned phase=0; phase<24; phase++) {
        World_SampleAlpha((phase+1)/25.0f);
        World_ResetStats();
        PspGfxDevice_BeginFrame();
        PspGfxDl_Run((const Gfx*)task->task.t.data_ptr,taskIndex,NULL);
        unsigned front=sceKernelGetSystemTimeLow();
        PspGfxDevice_Submit();
        unsigned submitted=sceKernelGetSystemTimeLow();
        PspGfxDevice_Present();
        unsigned end=sceKernelGetSystemTimeLow();
        sIsolated[sIsolatedCount++]=(IsolatedFrame){tick,phase,end-last,front-last,submitted-front,
            gWorldStats.worldUs,gWorldStats.interp,gBenchDraws,gBenchVertices};
        last=end;
    }
    World_SampleAlpha(previous);
}

static void Bench_SaveIsolated(void) {
    if (!sIsolatedCount) return;
    FILE* f=fopen("host0:/native-bolse/isolated.csv","w");
    if (!f) return;
    fprintf(f,"tick,phase,interval,front,sync,world_us,interp,all_draws,all_vertices\n");
    for (unsigned i=0;i<sIsolatedCount;i++) {
        const IsolatedFrame* r=sIsolated+i;
        fprintf(f,"%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu\n",r->tick,r->phase,r->interval,r->frontend,r->sync,
                r->world,r->interpolated,r->draws,r->vertices);
    }
    fclose(f);
}
