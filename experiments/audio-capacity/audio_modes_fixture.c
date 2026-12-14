#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#define TARGET_PSP 1
#define PSP_AUDIO 1
#define PSP_LOG_ENABLED 0
#define PSP_VME 0
#define ALIGN16_ALT(n) (((n)+15)&~15)
#define OS_MESG_NOBLOCK 0
#define SP_UCODE_SIZE 4096
#define MQ_GET_MESG(q,m) 0
#define ME_CORE_T2_IMG_TABLE 2
#define ME_CORE_IMG_TABLE 3
#define PSP_AUDIO_ME_TIMEOUT_US 250000
#define PSP_AUDIO_ME_INTERRUPT_TIMEOUT_US 10000
#define PSP_AUDIO_ME_POLL_US 100
#define PSP_AUDIO_PROFILE_WAIT_PUBLIC 0
#define PSP_AUDIO_PROFILE_WAIT_SUBMIT 1
#define PspAudioProfile_RecordCompletion(t) ((void)0)
#define PspAudioProfile_RecordFallback() ((void)0)
typedef int PspAudioProfileWaitReason;
typedef unsigned SceUInt;
typedef int32_t s32;
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint64_t u64;
typedef void* OSMesg;
typedef struct { int type, flags; void *ucode_boot; uintptr_t ucode_boot_size;
    void *ucode, *ucode_data; int ucode_size, ucode_data_size;
    void *dram_stack; int dram_stack_size; void *output_buff, *output_buff_size;
    u64* data_ptr; int data_size; void *yield_data_ptr; int yield_data_size; } OSTask_t;
typedef struct { void *mesgQueue, *msg; struct { OSTask_t t; } task; } SPTask;
typedef struct { u64 data; } Acmd;
static int sceKernelCpuSuspendIntr(void) { return 0; }
static void sceKernelCpuResumeIntr(int lock) { (void)lock; }
/* MODE */
static unsigned synths, cpus, mes, commits, reserves, loads;
/* MAILBOX */
static int cpuState, meState, ramState, held, rejectReserve, cpuError, silentCommands;
static int startupFault, cpuClock=333;
static int bootResult=2, boots, interrupts, ranges, sCompletionReady, sCompletionSema;
static u32 now=UINT32_MAX-1000;
#define meRunning (sMeState == PSP_AUDIO_ME_RUN && !sMeExit)
static u16* destination;
static u16 output[2048];
static int outputReserved;
static void* PspAudioMixer_GetStateAddress(void) { return &cpuState; }
static u32 PspAudioMixer_GetStateSize(void) { return sizeof(cpuState); }
static void psp_audio_me_writeback_range_cpu(void* p,u32 size) {
    assert(p==&cpuState && size==sizeof(cpuState) && !meRunning);ramState=cpuState;
}
static void psp_audio_me_invalidate_range_cpu(void* p,u32 size) {
    assert(p==&cpuState && size==sizeof(cpuState) && !meRunning);cpuState=ramState;
}
static void meLibSync(void) {}
static int meLibDefaultInit(void) {boots++;return bootResult;}
static void psp_audio_me_enable_completion(void) {}
static void psp_audio_me_drain_completion(void) {}
static void meLibEmitSoftwareInterrupt(void) {interrupts++;}
static u32 sceKernelGetSystemTimeLow(void) {return now;}
static int sceKernelDevkitVersion(void) {return 0x06060110;}
static int scePowerGetCpuClockFrequencyInt(void) {return cpuClock;}
static int scePowerGetBusClockFrequencyInt(void) {return 166;}
static void sceKernelDelayThread(u32 delay) {
    now+=delay;
    if(held)return;
    if(sMeState==PSP_AUDIO_ME_RELEASE) {
        if(startupFault)sMeExit=PSP_AUDIO_ME_FAULT;
        else sMeState=PSP_AUDIO_ME_IDLE;
    }
    if(meRunning) {
        if(sMeInvalidateMixer) {meState=ramState;sMeInvalidateMixer=0;}
        meState++;ramState=meState;destination[0]=meState;sMeState=PSP_AUDIO_ME_IDLE;
    }
}
static void sceKernelWaitSema(int id,int n,SceUInt* timeout) {
    (void)id;(void)n;sceKernelDelayThread(*timeout);
}
static void psp_audio_me_collect_ranges(const Acmd* list,s32 count) {
    assert(list && count==1 && !ranges && sMixerOnMe && !meRunning);
    ranges=1;mes++;
}
static void psp_audio_me_writeback_inputs(void) {assert(ranges);}
static void psp_audio_me_invalidate_writes(void) {assert(ranges && !meRunning);ranges=0;}
static int PspAudioMixer_ValidateState(void) {return 1;}
static s32 PspAudioMixer_ExecuteCommandList(const Acmd* list,s32 count) {
    (void)list;assert(count==1 && !meRunning && !sMixerOnMe && !ranges);cpus++;
    cpuState++;destination[0]=cpuState;return cpuError?-1:0;
}
/* HANDOVER */
static void* PspAudioOutput_Reserve(unsigned size) {
    assert(!meRunning && !outputReserved && size<=sizeof(output));reserves++;
    if(rejectReserve)return NULL;
    outputReserved=1;return output;
}
static int PspAudioOutput_Commit(void* p,unsigned size) {
    assert(!meRunning && outputReserved && p==output && size>0);outputReserved=0;commits++;return 0;
}
static int PspAudioOutput_Submit(void* p,unsigned size) {
    assert(!meRunning && !outputReserved && p && size);commits++;return 0;
}
static int osSendMesg(void* q,OSMesg msg,int flags) {(void)q;(void)msg;(void)flags;return 0;}
static u32 osAiGetLength(void) { return 0; }
static u32 osGetCount(void) { return 1; }
static void AudioLoad_DecreaseSampleDmaTtls(void) { assert(!meRunning);loads++; }
static void AudioLoad_ProcessLoads(int step) { (void)step;assert(!meRunning); }
static void AudioThread_ValidateSpecQueue(void) {}
static int AudioHeap_ResetStep(void) { return 1; }
static void AudioThread_ProcessCmds(u32 msg) { (void)msg; }
static Acmd* AudioSynth_Update(Acmd* p,s32* count,u16* samples,int size) {
    assert(!meRunning && size>0);synths++;destination=samples;*count=!silentCommands;return p+*count;
}
static struct {int numBuffers,samplesPerFrameTarget,minAiBufferLength,maxAiBufferLength;} gAudioBufferParams={1,128,128,128};
static int gAudioTaskCountQ,gAudioTaskIndexQ,gCurAiBuffIndex,gAiBuffLengths[3],gAudioResetTimer;
static int gCurAudioFrameDmaCount,gAudioResetStep,gAudioSpecId;
static u32 gAudioRandom;
static u16 gAiBuffers[3][2048];
static SPTask gAudioRspTasks[2], *gAudioCurTask;
static Acmd lists[2][16], *gAbiCmdBuffs[2]={lists[0],lists[1]}, *gCurAbiCmdBuffer;
static void *gAudioTaskStartQueue,*gThreadCmdProcQueue,*gAudioSpecQueue,*gAudioResetQueue;
static char rspbootTextStart[1],rspbootTextEnd[1],aspMainTextStart[1],aspMainDataStart[1],aspMainDataEnd[1];
/* TASK */
static void tick(int mode) {PspAudioMode_Request(mode);AudioThread_CreateTask();}
int main(int argc, char** argv) {
    (void)argv;
    assert(PspAudioMe_Boot()==2 && !PspAudioMe_IsActive());
    assert(PspAudioMe_Init()==0 && PspAudioMe_Init()==0 && boots==1);
    tick(PSP_AUDIO_OFF);assert(!synths && !commits && !reserves);
    for(int repeat=0;repeat<100;repeat++) {
        int base=cpuState;
        tick(PSP_AUDIO_SYNC);assert(cpuState==base+1 && !meRunning && !outputReserved);
        tick(PSP_AUDIO_ASYNC);assert(meRunning && outputReserved);
        tick(PSP_AUDIO_SYNC);assert(cpuState==base+3 && !meRunning && !outputReserved);
        tick(PSP_AUDIO_ASYNC);assert(meRunning);
        tick(PSP_AUDIO_OFF);assert(cpuState==base+4 && !meRunning && !outputReserved);
    }
    cpuClock=222;
    tick(PSP_AUDIO_ASYNC);
    assert(meRunning && !PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_ENVELOPE]);
    tick(PSP_AUDIO_OFF);
    cpuClock=333;
    for(int test=0;test<7;++test) {
        if(test==0 && argc!=2)continue;
        if(test==3 && argc!=3)continue;
        sWorker=ME_COLD;
        sCompletionReady=test&1;
        assert(!PspAudioMe_Init());
        now=UINT32_MAX-1000;
        tick(PSP_AUDIO_ASYNC);
        assert(PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_ENVELOPE]);
        assert(meRunning && outputReserved && ranges && sPending);
        unsigned oldLoads=loads,oldSynth=synths,oldCommit=commits,oldCpus=cpus;
        int oldInterrupts=interrupts, oldBoots=boots;
        destination[0]=123;
        ramState=999;
        if(test<3) {
            held=1;
            tick(PSP_AUDIO_SYNC);tick(PSP_AUDIO_OFF);tick(PSP_AUDIO_ASYNC);
            assert(loads==oldLoads && synths==oldSynth && commits==oldCommit && outputReserved);
            assert(ranges && sPending && sMixerOnMe && destination[0]==123);
            assert(interrupts==oldInterrupts+1 && !PspAudioMe_IsActive());
            assert(PspAudioMe_Init()<0 && meRunning && PspAudioMode_GetActive()==PSP_AUDIO_ASYNC);
            held=0;
        }
        if(test==0 || test==3) {
            sMeExit=PSP_AUDIO_ME_FAULT;
            tick(PSP_AUDIO_OFF);tick(PSP_AUDIO_SYNC);tick(PSP_AUDIO_ASYNC);
            assert(sPending && ranges && sMixerOnMe && outputReserved && destination[0]==123);
            assert(loads==oldLoads && synths==oldSynth && commits==oldCommit && cpus==oldCpus);
            assert(PspAudioMe_Init()<0 && PspAudioMe_Boot()<0 && boots==oldBoots);
            puts("Unpublished fault pins pending storage PASS");
            return 0;
        }
        if(test==1 || test==4) sMeExit=PSP_AUDIO_ME_HALTED;
        if(test==2 || test==5) sMeState=PSP_AUDIO_ME_IDLE;
        if(test==5) sMeResult=(u32)-3;
        if(test==6) {
            sMeState=PSP_AUDIO_ME_IDLE;
            sMeExit=PSP_AUDIO_ME_FAULT;
        }
        tick(PSP_AUDIO_OFF);
        assert(!sPending && !outputReserved && !ranges && !sMixerOnMe);
        assert(cpuState==999 && cpus==oldCpus && destination[0]==0 && commits==oldCommit+1);
        assert(PspAudioMe_Init()<0 && PspAudioMe_Boot()<0 && boots==oldBoots);
        tick(PSP_AUDIO_ASYNC);assert(cpus==oldCpus+1 && cpuState==1000 && !meRunning);
        tick(PSP_AUDIO_SYNC);assert(!outputReserved);
    }
    for(bootResult=-1;bootResult<=2;bootResult++) {
        sWorker=ME_COLD;
        held=1;
        assert(PspAudioMe_Init()<0);
        int oldBoots=boots;
        sMeState=PSP_AUDIO_ME_IDLE;
        assert(PspAudioMe_Init()<0 && boots==oldBoots && !PspAudioMe_IsActive());
        held=0;
        tick(PSP_AUDIO_ASYNC);assert(!sMixerOnMe && outputReserved);
        tick(PSP_AUDIO_OFF);
    }
    sWorker=ME_COLD;
    startupFault=1;
    assert(PspAudioMe_Init()<0 && !PspAudioMe_IsActive());
    startupFault=0;
    tick(PSP_AUDIO_ASYNC);assert(!sMixerOnMe && outputReserved);
    tick(PSP_AUDIO_OFF);
    sWorker=ME_COLD;
    assert(bootResult==ME_CORE_IMG_TABLE && !PspAudioMe_Init());
    tick(PSP_AUDIO_ASYNC);
    assert(meRunning && !PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_ENVELOPE]);
    tick(PSP_AUDIO_OFF);
    sMeExit=PSP_AUDIO_ME_FAULT;
    assert(PspAudioMe_Init()<0 && !PspAudioMe_IsActive());
    tick(PSP_AUDIO_ASYNC);assert(!sMixerOnMe && outputReserved);
    tick(PSP_AUDIO_SYNC);
    rejectReserve=1;tick(PSP_AUDIO_SYNC);assert(!outputReserved);
    cpuError=1;tick(PSP_AUDIO_SYNC);assert(destination[0]==0);cpuError=0;
    silentCommands=1;tick(PSP_AUDIO_SYNC);assert(destination[0]==0);
    tick(PSP_AUDIO_OFF);assert(!outputReserved);
    PspAudioMode_Request(PSP_AUDIO_MODE_COUNT);assert(PspAudioMode_GetRequested()==PSP_AUDIO_OFF);
    PspAudioMode_Request(-1);assert(PspAudioMode_GetRequested()==PSP_AUDIO_OFF);
    printf("100 Off/Sync/Async cycles, mixer cache ownership, pending PCM, late completion, exit, boot failure and scalar fallback PASS\n");
}
