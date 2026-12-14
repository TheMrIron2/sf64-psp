static u8 bank[7587200+512] __attribute__((aligned(64)));
static u8 replacement[102400] __attribute__((aligned(64)));
static u8 copied[102400] __attribute__((aligned(64)));
static struct { int32_t order, count; s16 data[128]; } book;
static AdpcmLoop loop;
static Sample sample, other;
static Sample* current;
static s16 wave[64];
static PspAudioMixerState mixers[2];
static NoteSynthesisState notes[2];
static NoteSynthesisBuffers buffers[2];
static NoteSampleState voices[2];
static s16 stereo[2][384];
static unsigned comparisons, finishes, loops, restores, hits, zero, parts, starts, partial;

static int step(int init, unsigned pitch, int two, int alt, int synthetic) {
    for (int j=0; j<2; ++j) {
        Acmd list[256], *p = list;
        NoteSampleState* v = voices+j;
        v->bitField0.needsInit = init;
        v->bitField0.enabled = 1;
        v->bitField1.hasTwoParts = two;
        v->bitField1.bookOffset = alt;
        v->bitField1.isSyntheticWave = synthetic;
        v->waveSampleAddr = synthetic ? wave : (s16*)&current;
        v->resampleRate = pitch;
        v->panVolLeft = 1041;
        v->panVolRight = 1745;
        v->reverb = 62;
        if (init) v->bitField0.finished = 0;
        notes[j].synthesisBuffers = buffers+j;
        unsigned orig = key;
        if (!j) key = ~0u;
        aClearBuffer(p++, DMEM_LEFT_CH, 0x600);
        p = AudioSynth_ProcessSample(j, v, notes+j, NULL, 176, p, 0);
        key = orig;
        aSetBuffer(p++, 0, 0, DMEM_TEMP, 352);
        aInterleave(p++, DMEM_LEFT_CH, DMEM_RIGHT_CH);
        aSaveBuffer(p++, DMEM_TEMP, stereo[j], 704);
        for (Acmd* q=list; q<p; ++q) {
            unsigned op = q->words.w0>>24;
            if (op==A_ADPCM && !j) {
                unsigned flags = q->words.w0>>16 & 255;
                loops += flags==A_LOOP;
                zero += !(q[-1].words.w1&65535);
                partial += (q[-1].words.w1&31)!=0;
            }
            if (j && op==A_LOADBUFF && q->words.w1 >= (uintptr_t)prepared &&
                q->words.w1 < (uintptr_t)(prepared+ARRAY_COUNT(prepared))) {
                assert(q->words.w1 + ((q->words.w0>>16&255)<<4) <=
                       (uintptr_t)prepared + 32*((end+15)/16+1));
                ++hits;
            }
            if (j && op==A_SAVEBUFF && q->words.w1==(uintptr_t)buffers[j].adpcmdecState) ++restores;
        }
        assert(p-list<256);
        assert(PspAudioMixer_ExecuteCommandListState(mixers+j,list,p-list)==0);
        assert(mixers[j].guard_before==DMEM_GUARD_VALUE && mixers[j].guard_after==DMEM_GUARD_VALUE);
    }
    ++comparisons;
    parts += two;
    starts += init;
    assert(notes[0].samplePosInt==notes[1].samplePosInt && notes[0].samplePosFrac==notes[1].samplePosFrac);
    assert(notes[0].restart==notes[1].restart && disabled[0]==disabled[1]);
    assert(voices[0].bitField0.finished==voices[1].bitField0.finished);
    const s16* history = notes[1].asset.history ? notes[1].asset.history : buffers[1].adpcmdecState;
    if (memcmp(buffers[0].adpcmdecState, history, 32) ||
        memcmp(stereo[0],stereo[1],704) ||
        memcmp(buffers[0].finalResampleState,buffers[1].finalResampleState,32) ||
        memcmp(mixers[0].buf+0x990-0x450,mixers[1].buf+0x990-0x450,0x600)) {
        fprintf(stderr,"mismatch %x end %u pos %d at %u init %d pitch %u two %d alt %d\n",
                key,end,notes->samplePosInt,comparisons,init,pitch,two,alt);
        abort();
    }
    finishes += voices[0].bitField0.finished;
    return voices[0].bitField0.finished;
}

int main(int argc,char** argv) {
    FILE* fp = fopen(argv[1],"rb");
    FILE* reference = fopen(argv[3],"rb");
    static s16 expected[400000];
    FILE* raw = fopen(argv[2],"rb");
    assert(fread(bank,1,7587200,raw)==7587200);
    fclose(raw);
    table.base.romAddr = (uintptr_t)bank;
    for (int k=0;k<64;++k) wave[k]=(s16)(k*3057);
    for (int k=35;k<64;k+=8) gInvalidAdpcmCodeBook[k]=500;
    for (int j=0;j<2;++j) mixers[j]=sRspaStorage;
    unsigned row[6], count=0;
    while (fread(row,sizeof(row),1,fp)) {
        key=row[0];
        end=row[1];
        ++count;
        book.order=__builtin_bswap32(2);
        book.count=__builtin_bswap32(row[4]);
        assert(fread(book.data,1,row[5],fp)==row[5]);
        loop.start=__builtin_bswap32(row[2]);
        loop.end=__builtin_bswap32(end);
        loop.count=row[3];
        assert(fread(loop.predictorState,1,32,fp)==32);
        current=&sample;
        sample.sampleAddr=bank+key;
        sample.book=(AdpcmBook*)&book;
        sample.loop=&loop;
        sample.medium=MEDIUM_CART;
        PspAudioMixer_Predecode(prepared,sample.sampleAddr,(end+15)/16,book.data,row[5]);
        unsigned size=32*((end+15)/16+1);
        assert(fread(expected,1,size,reference)==size && !memcmp(prepared,expected,size));
        assert(sRspa==&sRspaStorage);
        for (int k=0;k<2048;k++) {
            if (step(k==0,0x84a5,0,0,0)) break;
            if (row[3] && k*176 > end*4) break;
        }
        for (int k=0;k<24;k++) {
            if (step(!k,k%4==0 ? 0x4821 : 0xb181,(k/3)%2,0,0)) break;
        }
        if (row[3]) {
            unsigned first = end%176 ? end%176 : 176;
            step(1,(first*32768+175)/176,0,0,0);
            for (unsigned k=first;k<end;k+=176) step(0,0x8000,0,0,0);
            assert(notes->restart && notes->samplePosInt==row[2]);
            step(0,0x8000,0,1,0);
            step(0,0x8000,0,0,0);
        }
        if (end<1800) continue;
        memcpy(copied,bank+key,9*((end+15)/16)+32);
        sample.medium=MEDIUM_RAM;
        sample.sampleAddr=copied;
        AudioSampleCache* cache = count&1 ? &gPersistentSampleCache : &gTemporarySampleCache;
        gPersistentSampleCache.numEntries=gTemporarySampleCache.numEntries=0;
        cache->entries[0]=(SampleCacheEntry){copied,bank+key,1,MEDIUM_CART};
        cache->entries[1]=(SampleCacheEntry){copied,bank+key+16,1,MEDIUM_CART};
        assert(!AudioSynth_FindPcm(&sample,end));
        cache->numEntries=2;
        assert(!AudioSynth_FindPcm(&sample,end));
        cache->entries[1].inUse=0;
        assert(AudioSynth_FindPcm(&sample,end)==prepared);
        cache->entries[0].origMedium=MEDIUM_DISK;
        assert(!AudioSynth_FindPcm(&sample,end));
        cache->entries[0].origMedium=MEDIUM_CART;
        step(1,1,0,0,0);
        step(0,0x8000,0,0,0);
        step(1,0x8021,0,0,0);
        step(0,1,0,0,0);
        step(0,0x8080,0,1,0);
        for (int alt=1;alt<=3;alt++) {
            step(1,0x8123,0,0,0);
            step(0,0x100,0,0,0);
            step(0,0x8080,0,alt,0);
            step(0,0x8080,0,0,0);
        }
        step(1,0x8123,0,0,0);
        other=sample;
        memcpy(replacement,copied,9*((end+15)/16)+32);
        for (int k=1;k<9*32;k+=9) replacement[k]^=0x5a;
        other.sampleAddr=replacement;
        current=&other;
        step(0,0x9111,0,0,0);
        step(0,0x8101,0,0,0);
        current=&sample;
        step(1,0x8001,0,0,0);
        step(1,0x8000,0,0,1);
        step(0,0x8123,0,0,1);
    }
    assert(fgetc(reference)==EOF);
    printf("%u samples %u ticks %u starts %u PCM loads %u loops %u finishes %u zero frame %u partial %u split %u restores\n",
           count,comparisons,starts,hits,loops,finishes,zero,partial,parts,restores);
    assert(count==1132 && hits && restores && zero && partial && parts && loops && finishes);
}
