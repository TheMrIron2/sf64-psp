"""Compile the real synthesis producer, ABI macros and scalar interpreter with host storage."""
from decoder import here, prefix, mixer, compile_code, abi
from banks import samples, OUT
from pathlib import Path
import subprocess
import struct

audio = Path('include/sf64audio.h').read_text()
synth = Path('src/audio/audio_synthesis.c').read_text()


def section(source, a, b):
    return source[source.index(a):source.index(b,source.index(a))]


code = prefix[:prefix.index('typedef s16 ADPCM_STATE')] + '''
#undef __SSE2__
#define AVOID_UB 1
#define TARGET_PSP 1
#define ARRAY_COUNT(a) (sizeof(a)/sizeof((a)[0]))
#define _SHIFTL(v,s,w) (((u32)(v)&((1u<<(w))-1))<<(s))
#define ALIGN8(x) (((x)+7)&~7)
#define ALIGN16(x) (((x)+15)&~15)
#define ALIGN64(x) (((x)+63)&~63)
#define PspAudioProfile_RecordEnvMixer(...) ((void)0)
typedef struct PspAudioEnvelope PspAudioEnvelope;
typedef float f32;
''' + abi
code += section(audio,'#define SAMPLE_SIZE','#define AUDIO_RELOCATED_ADDRESS_START')
code += section(audio,'typedef enum SampleMedium','typedef enum SampleBank')
code += section(audio,'typedef struct AdpcmLoop','typedef struct TunedSample')
code += section(audio,'typedef struct UnkStruct_800097A8','typedef struct VibratoState')
code += section(audio,'typedef struct NoteSampleState','typedef struct Note {')
code += section(audio,'Acmd* AudioSynth_LoadWaveSamples','// audio_effects')
code += section(synth,'#define AUDIO_RAM_ADDRESS(ptr) (ptr)','#else')
code += section(synth,'#define DMEM_WET_SCRATCH','s32 D_80145D40')
code += mixer[mixer.index('static void* psp_audio_memset'):]
code += '''
#undef memcpy
#undef memset
#undef memmove
#include <assert.h>
typedef struct { NoteSampleState sampleState; } Note;
typedef struct { void* allocatedAddr; void* sampleAddr; int inUse, origMedium; } SampleCacheEntry;
typedef struct { SampleCacheEntry entries[64]; int numEntries; } AudioSampleCache;
static AudioSampleCache gPersistentSampleCache, gTemporarySampleCache;
static struct { struct { uintptr_t romAddr; } base; } table,*gSampleBankTable = &table;
static Note gNotes[2];
static s16 gInvalidAdpcmCodeBook[258];
static unsigned disabled[2];
static void AudioSynth_DisableSampleStates(int tick,int index) { ++disabled[index]; }
static void* AudioLoad_DmaSampleData(uintptr_t p,size_t size,int flags,u8* slot,int medium) { return (void*)p; }
static u8* func_800097A8(Sample* s,int n,unsigned flags,UnkStruct_800097A8* st) { abort(); }
static s16 prepared[400000];
static unsigned key, end;
static const s16* PspAudioPcm_Find(unsigned off, unsigned n) {
    return off==key && n==end ? prepared : NULL;
}
'''
code += synth[synth.index('#ifdef TARGET_PSP\nstatic const s16* AudioSynth_FindPcm'):]
code += (here/'producer.c').read_text()
path = compile_code('producer',code,False)
with (OUT/'cases.bin').open('wb') as fp:
    for line in (OUT/'offsets.txt').read_text().splitlines():
        k, offset, _, n = map(int,line.split())
        s = samples[k]
        assert n == ((s['end']+15)//16+1)*16
        book = bytes.fromhex(s['book'])
        fp.write(struct.pack('<6I',s['offset'],s['end'],s['start'],s['count'],s['predictors'],len(book)))
        fp.write(book+bytes.fromhex(s['history']).ljust(32,b'\0'))
subprocess.run([path,OUT/'cases.bin','baserom/audio_table.us.rev1.bin',OUT/'all.pcm'],check=True)
