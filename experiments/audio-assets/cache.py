"""Run production allocation, publication and lookup with a bounded host heap."""
from pathlib import Path
import csv
import subprocess
from decoder import compile_code, mixer, prefix
from banks import OUT
from audio_banks import plan

src = Path('src/psp/audio_pcm.c').read_text()
code = prefix + mixer[mixer.index('static void* psp_audio_memset'):mixer.index('void aADPCMdecImpl')]
code += '''
#endif
#include <assert.h>
static unsigned char audio_table_ROM_START[7587200] __attribute__((aligned(64)));
static unsigned char audio_bank_ROM_START[1048576] __attribute__((aligned(64)));
static unsigned char heap[6144*1024+64] __attribute__((aligned(64)));
static unsigned available, allocated, publications, reject;
static void* test_alloc(unsigned alignment,unsigned n) {
    assert(!allocated && alignment==64 && !(n%64));
    if (reject) { --reject; return NULL; }
    if (n>available) return NULL;
    allocated=n;
    return heap;
}
static void* test_reserve(unsigned n) {
    assert(allocated);
    return n+allocated<=available ? heap+allocated : NULL;
}
static void release(void* ptr) {
    if (ptr==heap) allocated=0;
    else assert(ptr==heap+allocated);
}
static void sceKernelDcacheWritebackRange(void* ptr,unsigned n) {
    assert(ptr==heap && n==allocated && !publications);
    ++publications;
}
#define malloc test_reserve
#define memalign test_alloc
#define free release
'''
code += src[src.index('typedef struct'):].replace('#include "audio_pcm.inc"',plan())
code += '''
int main(int argc,char** argv) {
    FILE* raw=fopen("baserom/audio_table.us.rev1.bin","rb");
    FILE* font=fopen("baserom/audio_bank.us.rev1.bin","rb");
    assert(fread(audio_table_ROM_START,1,sizeof(audio_table_ROM_START),raw)==sizeof(audio_table_ROM_START));
    assert(fread(audio_bank_ROM_START,1,sizeof(audio_bank_ROM_START),font)<sizeof(audio_bank_ROM_START));
    available=atoi(argv[1]);
    reject=atoi(argv[2]);
    assert(!PspAudioPcm_Find(entries[0].offset,entries[0].end));
    PspAudioPcm_Init();
    if (publications) PspAudioPcm_Init();
    unsigned hash=2166136261u, ids=hash, used=0, n=0;
    for (unsigned i=0;entries[i].end;++i) {
        const PcmEntry* e=&entries[i];
        assert(!PspAudioPcm_Find(e->offset,e->end+1));
        assert(!PspAudioPcm_Find(e->offset+1,e->end));
        const short* p=PspAudioPcm_Find(e->offset,e->end);
        if (!p) continue;
        assert((const void*)p==heap+used);
        ids=(ids^e->offset)*16777619u;
        for (unsigned j=0;j<pcm_bytes(e)/4;++j) hash=(hash^((const unsigned*)p)[j])*16777619u;
        used+=pcm_bytes(e);
        ++n;
    }
    assert(publications==!!n && allocated==((used+63)&~63u));
    for (unsigned j=used;j<used+64;++j) assert(!heap[j]);
    printf("%u %u %08x %08x",n,used,ids,hash);
}
'''
exe = compile_code('cache-test',code,False)
with (OUT/'coverage.csv').open() as fp:
    tiers = list(csv.DictReader(fp))
expected = ['0 0 811c9dc5 811c9dc5']+[' '.join(row[k] for k in ('count','bytes','id_hash','pool_hash')) for row in tiers]


def check(heap,fail,index):
    result = subprocess.check_output([exe,str(heap),str(fail)],text=True)
    assert result==expected[index], (heap,fail,index,result,expected[index])


for i,row in enumerate(tiers,1):
    reserve = (4 if int(row['KiB'])<=1024 else 12)*1024*1024
    minimum = reserve+((int(row['bytes'])+63)&~63)
    check(minimum,0,i)
    check(minimum-1,0,i-1)
    check(32<<20,7-i,i)
check(32<<20,7,0)
print('All 7 tiers matched reference IDs and PCM including alignment, reserve limits, allocation failures and no cache')
