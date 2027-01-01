extern unsigned fxDraws, fxTriangles, fxSprites;
extern unsigned FxListPos(void);
unsigned fxFinds, fxHits, fxCreates;
static unsigned fxLit, fxKept, fxCulled, frames[2], phase, scope, lastPos;
enum { FX_FIELDS = 14, FX_SCOPES = 640 };
typedef struct {
    unsigned visits, delta[FX_FIELDS], listBytes, switches;
} FxRow;
static FxRow census[2][FX_SCOPES];
static unsigned prior[FX_FIELDS], producer[FX_SCOPES][3];

void FxRecorded(unsigned key, unsigned commands, unsigned us) {
    if (key >= FX_SCOPES) return;
    producer[key][0]++;
    producer[key][1] += commands;
    producer[key][2] += us;
}

static __attribute__((noinline)) void census_mark(PspGfxDlContext* ctx, unsigned next) {
    unsigned now[] = {sceKernelGetSystemTimeLow(), ctx->stats.commandCount, ctx->stats.mtxCount,
        ctx->stats.vertexCount, fxLit, ctx->stats.clippedTriangleCount, fxKept, fxCulled,
        fxDraws, fxTriangles, fxSprites, fxFinds, fxHits, fxCreates};
    unsigned pos = FxListPos();
    if (scope < FX_SCOPES) {
        FxRow* row = &census[phase][scope];
        row->visits++;
        for (unsigned i = 0; i < FX_FIELDS; i++) row->delta[i] += now[i] - prior[i];
        if (pos - lastPos < 0x200000u) row->listBytes += pos - lastPos;
        else row->switches++;
    }
    __builtin_memcpy(prior, now, sizeof(now));
    lastPos = pos;
    scope = next;
}

static void census_begin(PspGfxDlContext* ctx) {
    phase = !!Pace_GeReplay();
    frames[phase]++;
    scope = FX_SCOPES;
    census_mark(ctx, 0);
}

void Census_Save(void) {
    FILE* file = fopen("host0:/census.csv", "w");
    if (!file) return;
    fprintf(file, "phase,frames,scope,runs,us,commands,matrices,loaded,lit,clipped,kept,culled,draws,triangles,sprites,finds,hits,creates,listBytes,switches,instances,generated,producerUs\n");
    for (unsigned p = 0; p < 2; p++) {
        for (unsigned i = 0; i < FX_SCOPES; i++) {
            FxRow* r = &census[p][i];
            if (!r->visits && (p || !producer[i][0])) continue;
            fprintf(file, "%u,%u,%u,%u", p, frames[p], i, r->visits);
            for (unsigned j = 0; j < FX_FIELDS; j++) fprintf(file, ",%u", r->delta[j]);
            fprintf(file, ",%u,%u", r->listBytes, r->switches);
            for (unsigned j = 0; j < 3; j++) fprintf(file, ",%u", p ? 0 : producer[i][j]);
            fputc('\n', file);
        }
    }
    fclose(file);
}
