typedef struct {
    unsigned visits, us, commands, matrices, loaded, empty;
} Census;
static Census census[2][256], prior;
static unsigned frames[2], phase, scope;

static void census_begin(PspGfxDlContext* ctx) {
    phase = !!Pace_GeReplay();
    frames[phase]++;
    scope = 0;
    prior = (Census){0, sceKernelGetSystemTimeLow(), ctx->stats.commandCount, ctx->stats.mtxCount, ctx->stats.vertexCount};
}

static __attribute__((noinline)) void census_mark(PspGfxDlContext* ctx, unsigned next) {
    Census* row = &census[phase][scope];
    unsigned now = sceKernelGetSystemTimeLow();
    row->visits++;
    row->us += now - prior.us;
    row->commands += ctx->stats.commandCount - prior.commands;
    row->empty += ctx->stats.commandCount == prior.commands;
    row->matrices += ctx->stats.mtxCount - prior.matrices;
    row->loaded += ctx->stats.vertexCount - prior.loaded;
    scope = next;
    prior = (Census){0, now, ctx->stats.commandCount, ctx->stats.mtxCount, ctx->stats.vertexCount};
}

void Census_Save(void) {
    FILE* file = fopen("host0:/census.csv", "w");
    if (!file) return;
    fprintf(file, "phase,frames,scope,visits,us,commands,matrices,loaded,empty\n");
    for (unsigned p = 0; p < 2; p++) {
        for (unsigned i = 0; i < 256; i++) {
            Census* r = &census[p][i];
            if (r->visits) fprintf(file, "%u,%u,%u,%u,%u,%u,%u,%u,%u\n", p, frames[p], i,
                r->visits, r->us, r->commands, r->matrices, r->loaded, r->empty);
        }
    }
    fclose(file);
}
