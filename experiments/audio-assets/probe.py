"""Instrument generated copies of the corrected forced-entry fixture."""
from pathlib import Path
import sys

gen = Path('build/experiments/native-bolse/manual-gen')
here = Path(__file__).parent
census = sys.argv[1] in ('census', 'campaign')


def edit(src, old, new):
    assert src.count(old) == 1, old
    return src.replace(old, new)


path = gen/'audio_synthesis.c'
src = path.read_text()
if census:
    src = edit(src, 'static unsigned noteCount[4];', '''static unsigned noteCount[4];
unsigned decodeInfo[256][4], decodeCount;
static unsigned sample_id(Sample* s) {
    void* ptr = s->sampleAddr;
    if (s->medium == MEDIUM_RAM) {
        AudioSampleCache* caches[] = { &gPersistentSampleCache, &gTemporarySampleCache };
        int c, i;
        for (c = 0; c < 2; c++) {
            for (i = 0; i < caches[c]->numEntries; i++) {
                SampleCacheEntry* e = &caches[c]->entries[i];
                if (ptr == e->allocatedAddr) ptr = e->sampleAddr;
            }
        }
    }
    return (unsigned)ptr - gSampleBankTable->base.romAddr;
}''')
    src = edit(src, '    aCmdPtr = aList;', '    decodeCount = 0;\n    aCmdPtr = aList;')
    src = edit(src, '                // Decompress the raw sample chunks', '''                if (bookSample->codec == CODEC_ADPCM && decodeCount < 256) {
                    unsigned* info = decodeInfo[decodeCount++];
                    info[0] = sample_id(bookSample);
                    info[1] = synthState->samplePosInt;
                    info[2] = numSamplesToDecode | (flags << 16) | (sampleState->bitField1.bookOffset << 24);
                    info[3] = noteIndex;
                }
                // Decompress the raw sample chunks''')
path.write_text(src)

path = gen/'audio_mixer.c'
src = path.read_text()
src = edit(src, 'ProbeOp* op) {\n    PspAudioEnvelope* env = NULL;', '''ProbeOp* op, PspAudioEnvelope* env, volatile unsigned* costs) {
    unsigned decodes = 0;''')
src = edit(src, '        op[opcode].ticks += probe_count() - stamp;', '''        unsigned ticks = probe_count() - stamp;
        if (opcode == A_ADPCM && decodes < 256) costs[decodes++] = ticks;
        op[opcode].ticks += ticks;''')
path.write_text(src)

path = gen/'audio_me.c'
src = path.read_text()
src = edit(src, 'ProbeOp*);', '''ProbeOp*, PspAudioEnvelope*, volatile unsigned*);
static unsigned costs[256] __attribute__((aligned(64), section(".uncached")));
#define COSTS ((volatile unsigned*)(0x40000000 | (unsigned)costs))''')
src = edit(src, '            sMeResult = PspAudioMixer_ExecuteCommandListMe(commands, commandCount, JOB[7] ? envelope : NULL);',
           '''            if (sampled) {
                ProbeOp op[32];
                for (int k = 0; k < 32; ++k) op[k].calls = op[k].work = op[k].ticks = 0;
                sMeResult = probe_execute(commands, commandCount, op, envelope, COSTS);
                for (int k = 0; k < 32; ++k) OPS[k] = op[k];
            } else sMeResult = PspAudioMixer_ExecuteCommandListMe(commands, commandCount, envelope);''')
src = edit(src, '            storage.check = JOB[7] == 2;', '            storage.check = 0;')
a = src.index('        JOB[7] = 0;')
b = src.index('        JOB[11]',a)
src = src[:a]+'''        JOB[7] = 1;
        JOB[0] = gPaceActive && (++windowJob % PERIOD == 0);
'''.replace('PERIOD', '1' if census else '11')+src[b:]
if census:
    src = edit(src, 'static unsigned serial, windowJob;', 'static unsigned serial, windowJob;\n'+(here/'capture.h').read_text())
    src = edit(src, '        JOB[11] =', '''        if (JOB[0] && windowJob % 37 == 1) capture_inputs(commands, commandCount);
        JOB[11] =''')
    src = edit(src, '        PACE_EVENT(39,', '''        if (JOB[0] && gPaceActive) capture_costs(OPS[1].calls);
        PACE_EVENT(39,''')
else:
    src = edit(src, '        PACE_EVENT(39,', '''        if (JOB[0] && gPaceActive) {
            for (i = 0; i < 31; i++) {
                if (OPS[i].calls) PACE_EVENT(33, i, OPS[i].calls, OPS[i].work, OPS[i].ticks, serial);
            }
        }
        PACE_EVENT(39,''')
path.write_text(src)

path = gen/'renderer_bridge.c'
src = path.read_text()
src = edit(src, 'static void Pace_Save(void) {', '''#include <malloc.h>
static unsigned peakHeap, bootTime, startTime;
static void Pace_Save(void) {
    struct mallinfo info = mallinfo();
    unsigned max = 0;
    for (unsigned step = 32<<20; step >= 65536; step >>= 1) {
        void* p = malloc(max+step);
        if (p) { max += step; free(p); }
    }''')
src = edit(src, '    sPaceMode = mode;', '    sPaceMode = mode;\n    bootTime = sceKernelGetSystemTimeLow();')
src = src.replace('#include <malloc.h>\nstatic unsigned peakHeap, bootTime, startTime;', '')
src = edit(src, 'int Pace_BootLevel(void) {', '''#include <malloc.h>
static unsigned peakHeap, bootTime, startTime;
int Pace_BootLevel(void) {''')
src = edit(src, '    if (sPaceSaved ||', '''    if (!sPaceSaved && !(gGameFrameCount & 31)) {
        struct mallinfo info = mallinfo();
        if (peakHeap < info.uordblks) peakHeap = info.uordblks;
    }
    if (sPaceSaved ||''')
src = edit(src, '        sPaceAudioAtStart =', '        startTime = sceKernelGetSystemTimeLow();\n        sPaceAudioAtStart =')
src = edit(src, '    file = fopen("host0:/frame-pacing.done"', ('''    extern void capture_save(void);
    capture_save();
''' if census else '')+'''    file = fopen("host0:/frame-pacing.done"''')
src = edit(src, '    fprintf(file, "quality=', r'''    fprintf(file, "peak=%u\nused=%u\nfree=%u\nchunks=%u\nmax=%u\nsysfree=%u\nsysmax=%u\nlead=%u\n",
            peakHeap, info.uordblks, info.fordblks, info.ordblks, max, sceKernelTotalFreeMemSize(),
            sceKernelMaxFreeMemSize(), startTime-bootTime);
    fprintf(file, "quality=''')
path.write_text(src)

if sys.argv[1] in ('fixed', 'final'):
    from fixed import generate
    generate(gen, edit)
    sys.exit()

if not census:
    from trial import generate
    generate(gen, edit)

pcm = Path('src/psp/audio_pcm.c').read_text()
if census:
    pcm = edit(pcm,'    if (count || !entries[0].end) return;', '    return;')
elif sys.argv[1] == 'trial':
    pcm = (here/'external.c').read_text()
    path = gen/'main.c'
    path.write_text(edit(path.read_text(),'    PspAudioPcm_Init();',
                         '    extern void PspAudioPcm_External(const char*); PspAudioPcm_External(argc > 0 ? argv[0] : NULL);'))
else:
    pcm = edit(pcm, 'static unsigned count;', 'static unsigned count;\nunsigned assetHash, assetBytes;')
    pcm += '''
void verify_assets(void) {
    unsigned hash = 2166136261u;
    unsigned i, j;
    for (i = 0; i < count; ++i) {
        if (!samples[i]) continue;
        const unsigned* p = (const unsigned*)samples[i];
        for (j = 0; j < pcm_bytes(&entries[i])/4; ++j) hash = (hash ^ p[j])*16777619u;
        assetBytes += pcm_bytes(&entries[i]);
    }
    assetHash = hash;
}
'''
    path = gen/'main.c'
    path.write_text(edit(path.read_text(), '    (void) PspAudioMe_Boot();', '''    extern void verify_assets(void);
    verify_assets();
    (void) PspAudioMe_Boot();'''))
    path = gen/'renderer_bridge.c'
    path.write_text(edit(path.read_text(),'    extern unsigned loadUs;',r'''    extern unsigned assetHash, assetBytes;
    fprintf(file, "asset_bytes=%u\nasset_hash=%08x\n",assetBytes,assetHash);
    extern unsigned loadUs;'''))
(gen/'audio_pcm.c').write_text(pcm)

if sys.argv[1] == 'campaign':
    from scenes import scenes
    scenes(gen, edit)
