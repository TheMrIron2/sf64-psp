/*
    This code is heavily based on work by mcidclan researching
    and implementing VME on the PSP, as well as his work and
    Daedalus's for Media Engine audio control.

    Samples used as reference: https://github.com/mcidclan/psp-virtual-mobile-engine-ext
    ME Custom Core: https://github.com/mcidclan/psp-media-engine-custom-core
    DaedalusX64 ME Code: https://github.com/DaedalusX64/daedalus/tree/master/Source/SysPSP/PRX/MediaEngine
*/

#include <pspkernel.h>
#include <pspintrman.h>
#include <pspthreadman.h>

#include "src/psp/audio_me.h"
#include "src/psp/audio_mixer.h"
#include "src/psp/audio_profile.h"

#if PSP_AUDIO_VME_BENCH
void PspPlatform_ReportAudioVmeEnvRuns(void);
#endif

#ifndef PSP_AUDIO
#define PSP_AUDIO 0
#endif
#ifndef PSP_AUDIO_VME
#define PSP_AUDIO_VME 0
#endif
#ifndef PSP_AUDIO_VME_VALIDATE
#define PSP_AUDIO_VME_VALIDATE 0
#endif
#ifndef PSP_AUDIO_VME_BENCH
#define PSP_AUDIO_VME_BENCH 0
#endif
#ifndef PSP_VME
#define PSP_VME 0
#endif
#if PSP_VME
#define PSP_VME_ONLY
#else
#define PSP_VME_ONLY __attribute__((unused))
#endif

#if PSP_AUDIO && PSP_AUDIO_ME_ENABLED
#if PSP_AUDIO_ME_MIST
#include <me-core-mapper/me-lib.h>
#include <me-mist.h>
#include <me-mist-kcall.h>
#if PSP_LOG_ENABLED
void PspPlatform_LogLine(const char* line);
#endif

#define PSP_AUDIO_MIST_SYSCALL 13
#define PSP_AUDIO_MIST_STATUS_ADDR 0xbfc00700
#define PSP_AUDIO_MIST_FINISHED (-567)
#define PSP_AUDIO_MIST_FIRMWARE_IDLE (-2)
#else
#include <me-core-mapper/me-core.h>
#include <me-core-mapper/vme-lib.h>
#endif

#define PSP_AUDIO_ME_TIMEOUT_US 250000
#define PSP_AUDIO_ME_INTERRUPT_TIMEOUT_US 10000
#define PSP_AUDIO_ME_POLL_US 100
#define PSP_AUDIO_ME_UNCACHED 0x40000000
#define PSP_AUDIO_ME_CACHE_LINE_SIZE 64
#define PSP_AUDIO_ME_MAX_INPUT_RANGES 16
#define PSP_AUDIO_ME_MAX_WRITE_RANGES 512
#define PSP_AUDIO_VME_SMOKE_SAMPLES 16
#define PSP_AUDIO_VME_SMOKE_PROLOGUE 16
#define PSP_AUDIO_VME_SMOKE_FACTOR -7
#define PSP_AUDIO_VME_SMOKE_REPEATS 4
#define PSP_AUDIO_VME_MIX_MAX_SAMPLES 1024
#define PSP_AUDIO_VME_BUFFER_WORDS 2048
#define PSP_AUDIO_VME_FILTER_TAPS 8
#define PSP_AUDIO_VME_FILTER_OUTPUTS 4
#define PSP_AUDIO_VME_FILTER_COEFF_OFFSET 32
#define PSP_AUDIO_VME_ADPCM_AUDIT_CASES 16
#define PSP_AUDIO_VME_ADPCM_AUDIT_TERMS 10
#define PSP_AUDIO_VME_ADPCM_HANDOFF_COMMANDS 256
#define PSP_AUDIO_VME_ADPCM_HANDOFF_MAX_SAMPLES 2048
#define PSP_AUDIO_VME_RESAMPLE_LANES 4
#define PSP_AUDIO_VME_RESAMPLE_WORDS 1024
#define PSP_AUDIO_VME_RESAMPLE_COEFF_OFFSET 1024
#define PSP_AUDIO_VME_RESAMPLE_BATCH_SAMPLES 2048
#define PSP_AUDIO_VME_RESAMPLE_BATCH_REPEATS 4
#define PSP_AUDIO_VME_RESAMPLE_BATCH_STRIDE \
    (PSP_AUDIO_VME_RESAMPLE_BATCH_SAMPLES + 32)
#define PSP_AUDIO_VME_ENV_BENCH_REPEATS 4
#define PSP_AUDIO_VME_ENV_MIN_VOICES 16
#define PSP_AUDIO_VME_ENV_CAPTURE_RUNS 32
#define PSP_AUDIO_VME_ENV_RESTORE_INTERVAL 2
#define PSP_AUDIO_VME_ENV_FULL_RESTORE_INTERVAL 8
#define PSP_AUDIO_VME_ENV_TRANSFER_LIFETIME 0
#define PSP_AUDIO_VME_ENV_TRANSFER_LIFETIME_TRANSACTIONS 128
#define PSP_AUDIO_VME_ENV_TRANSFER_LIFETIME_VOICES 17
#define PSP_AUDIO_VME_ENV_FULL_RESTORE_PROBE_STEP 0
#define PSP_AUDIO_VME_ENV_WET_OFFSET 256
#define PSP_AUDIO_VME_ENV_WET_PRODUCT_OFFSET 512
#define PSP_AUDIO_VME_RESIDENT_DRY_OFFSET 512
#define PSP_AUDIO_VME_TRANSPORT_BENCH_REPEATS 4
#define PSP_AUDIO_VME_BASE_WORD_OFFSET 0
#define PSP_AUDIO_VME_TOP_WORD_OFFSET 0x8000
#define PSP_AUDIO_VME_LANE_WORDS 0x800
#define PSP_AUDIO_ROUND_UP_32(v) (((v) + 31) & ~31)
#define PSP_AUDIO_ROUND_DOWN_16(v) ((v) & ~15)

typedef enum {
    PSP_AUDIO_ME_BOOTING,
    PSP_AUDIO_ME_RELEASE,
    PSP_AUDIO_ME_IDLE,
    PSP_AUDIO_ME_RUN,
    PSP_AUDIO_ME_VME_SMOKE,
    PSP_AUDIO_ME_STOP,
    PSP_AUDIO_ME_HALTED,
    PSP_AUDIO_ME_FAULT,
} PspAudioMeState;

enum {
    PSP_AUDIO_ME_SHARED_STATE,
    PSP_AUDIO_ME_SHARED_COMMANDS,
    PSP_AUDIO_ME_SHARED_COMMAND_COUNT,
    PSP_AUDIO_ME_SHARED_RESULT,
    PSP_AUDIO_ME_SHARED_EXIT,
#if PSP_AUDIO_ME_MIST
    PSP_AUDIO_ME_SHARED_MIST_COMPLETED,
    PSP_AUDIO_ME_SHARED_MIST_VME,
#endif
    PSP_AUDIO_ME_SHARED_COMPLETION_ENABLED,
    PSP_AUDIO_ME_SHARED_INVALIDATE_MIXER,
#if PSP_AUDIO_VME
    PSP_AUDIO_ME_SHARED_VME_STATE,
    PSP_AUDIO_ME_SHARED_VME_CHECKPOINT,
    PSP_AUDIO_ME_SHARED_VME_RUNS,
    PSP_AUDIO_ME_SHARED_VME_SAMPLES,
    PSP_AUDIO_ME_SHARED_VME_MISMATCHES,
    PSP_AUDIO_ME_SHARED_VME_FIRST_INDEX,
    PSP_AUDIO_ME_SHARED_VME_INPUT,
    PSP_AUDIO_ME_SHARED_VME_FACTOR,
    PSP_AUDIO_ME_SHARED_VME_EXPECTED,
    PSP_AUDIO_ME_SHARED_VME_ACTUAL,
#if PSP_AUDIO_VME_VALIDATE
    PSP_AUDIO_ME_SHARED_VME_MIX_CALLS,
    PSP_AUDIO_ME_SHARED_VME_MIX_SAMPLES,
    PSP_AUDIO_ME_SHARED_VME_MIX_MISMATCHES,
    PSP_AUDIO_ME_SHARED_VME_MIX_FIRST_INDEX,
    PSP_AUDIO_ME_SHARED_VME_MIX_INPUT,
    PSP_AUDIO_ME_SHARED_VME_MIX_OLD_OUTPUT,
    PSP_AUDIO_ME_SHARED_VME_MIX_GAIN,
    PSP_AUDIO_ME_SHARED_VME_MIX_EXPECTED,
    PSP_AUDIO_ME_SHARED_VME_MIX_ACTUAL,
    PSP_AUDIO_ME_SHARED_VME_FILTER_RUNS,
    PSP_AUDIO_ME_SHARED_VME_FILTER_OUTPUTS,
    PSP_AUDIO_ME_SHARED_VME_FILTER_MISMATCHES,
    PSP_AUDIO_ME_SHARED_VME_FILTER_FIRST_CASE,
    PSP_AUDIO_ME_SHARED_VME_FILTER_FIRST_INDEX,
    PSP_AUDIO_ME_SHARED_VME_FILTER_EXPECTED,
    PSP_AUDIO_ME_SHARED_VME_FILTER_ACTUAL,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_RUNS,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_PRODUCTS,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_MISMATCHES,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_FIRST_LANE,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_FIRST_INDEX,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_INPUT,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_COEFFICIENT,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_EXPECTED,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_ACTUAL,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_COMMANDS,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_OUTPUTS,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_PAIR_MISMATCHES,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_OUTPUT_MISMATCHES,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_STATE_MISMATCHES,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_SKIPPED,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_FIRST_OUTPUT_INDEX,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_OUTPUT_EXPECTED,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_OUTPUT_ACTUAL,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_FIRST_PAIR_INDEX,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_PAIR01_EXPECTED,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_PAIR01_ACTUAL,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_PAIR23_EXPECTED,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_PAIR23_ACTUAL,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_FIRST_STATE_INDEX,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_STATE_EXPECTED,
    PSP_AUDIO_ME_SHARED_VME_RESAMPLE_STATE_ACTUAL,
#endif
#endif
    PSP_AUDIO_ME_SHARED_COUNT,
};

static volatile u32 sSharedStorage[(PSP_AUDIO_ME_SHARED_COUNT + 15) & ~15]
    __attribute__((aligned(64), section(".uncached")));

#define PSP_AUDIO_ME_SHARED \
    ((volatile u32*) (PSP_AUDIO_ME_UNCACHED | (u32) (uintptr_t) sSharedStorage))
static int sMixerOnMe;
#define sMeInvalidateMixer PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_INVALIDATE_MIXER]
#define sMeState PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_STATE]
#define sMeCommands PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_COMMANDS]
#define sMeCommandCount PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_COMMAND_COUNT]
#define sMeResult PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_RESULT]
#define sMeExit PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_EXIT]
#if PSP_AUDIO_ME_MIST
#define sMistCompleted PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_MIST_COMPLETED]
#define sMistVme PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_MIST_VME]
#endif
#define sMeCompletionEnabled PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_COMPLETION_ENABLED]
#if PSP_AUDIO_VME
#define sVmeState PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_STATE]
#define sVmeCheckpoint PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_CHECKPOINT]
#define sVmeRuns PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RUNS]
#define sVmeSamples PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_SAMPLES]
#define sVmeMismatches PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_MISMATCHES]
#define sVmeFirstIndex PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_FIRST_INDEX]
#define sVmeInput PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_INPUT]
#define sVmeFactor PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_FACTOR]
#define sVmeExpected PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_EXPECTED]
#define sVmeActual PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_ACTUAL]
#if PSP_AUDIO_VME_VALIDATE
#define sVmeMixCalls PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_MIX_CALLS]
#define sVmeMixSamples PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_MIX_SAMPLES]
#define sVmeMixMismatches PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_MIX_MISMATCHES]
#define sVmeMixFirstIndex PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_MIX_FIRST_INDEX]
#define sVmeMixInput PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_MIX_INPUT]
#define sVmeMixOldOutput PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_MIX_OLD_OUTPUT]
#define sVmeMixGain PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_MIX_GAIN]
#define sVmeMixExpected PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_MIX_EXPECTED]
#define sVmeMixActual PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_MIX_ACTUAL]
#define sVmeFilterRuns PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_FILTER_RUNS]
#define sVmeFilterOutputs PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_FILTER_OUTPUTS]
#define sVmeFilterMismatches PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_FILTER_MISMATCHES]
#define sVmeFilterFirstCase PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_FILTER_FIRST_CASE]
#define sVmeFilterFirstIndex PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_FILTER_FIRST_INDEX]
#define sVmeFilterExpected PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_FILTER_EXPECTED]
#define sVmeFilterActual PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_FILTER_ACTUAL]
#define sVmeResampleRuns PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_RUNS]
#define sVmeResampleProducts PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_PRODUCTS]
#define sVmeResampleMismatches PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_MISMATCHES]
#define sVmeResampleFirstLane PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_FIRST_LANE]
#define sVmeResampleFirstIndex PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_FIRST_INDEX]
#define sVmeResampleInput PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_INPUT]
#define sVmeResampleCoefficient PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_COEFFICIENT]
#define sVmeResampleExpected PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_EXPECTED]
#define sVmeResampleActual PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_ACTUAL]
#define sVmeResampleCommands PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_COMMANDS]
#define sVmeResampleOutputs PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_OUTPUTS]
#define sVmeResamplePairMismatches PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_PAIR_MISMATCHES]
#define sVmeResampleOutputMismatches PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_OUTPUT_MISMATCHES]
#define sVmeResampleStateMismatches PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_STATE_MISMATCHES]
#define sVmeResampleSkipped PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_SKIPPED]
#define sVmeResampleFirstOutputIndex PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_FIRST_OUTPUT_INDEX]
#define sVmeResampleOutputExpected PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_OUTPUT_EXPECTED]
#define sVmeResampleOutputActual PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_OUTPUT_ACTUAL]
#define sVmeResampleFirstPairIndex PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_FIRST_PAIR_INDEX]
#define sVmeResamplePair01Expected PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_PAIR01_EXPECTED]
#define sVmeResamplePair01Actual PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_PAIR01_ACTUAL]
#define sVmeResamplePair23Expected PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_PAIR23_EXPECTED]
#define sVmeResamplePair23Actual PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_PAIR23_ACTUAL]
#define sVmeResampleFirstStateIndex PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_FIRST_STATE_INDEX]
#define sVmeResampleStateExpected PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_STATE_EXPECTED]
#define sVmeResampleStateActual PSP_AUDIO_ME_SHARED[PSP_AUDIO_ME_SHARED_VME_RESAMPLE_STATE_ACTUAL]
static s32 sVmeResamplePair01[PSP_AUDIO_VME_RESAMPLE_MAX_SAMPLES]
    __attribute__((aligned(64)));
static s32 sVmeResamplePair23[PSP_AUDIO_VME_RESAMPLE_MAX_SAMPLES]
    __attribute__((aligned(64)));
static s16 sVmeResampleOutput[PSP_AUDIO_VME_RESAMPLE_MAX_SAMPLES]
    __attribute__((aligned(64)));
static volatile PspAudioVmeAdpcmAuditResult sVmeAdpcmAuditStorage
    __attribute__((aligned(64), section(".uncached")));
#define PSP_AUDIO_VME_ADPCM_AUDIT_STATS \
    ((volatile PspAudioVmeAdpcmAuditResult*) \
        (PSP_AUDIO_ME_UNCACHED | \
         (u32) (uintptr_t) &sVmeAdpcmAuditStorage))
#if PSP_AUDIO_VME_BENCH
static s16 sVmeResampleBatchInputs
    [PSP_AUDIO_VME_RESAMPLE_LANES][PSP_AUDIO_VME_RESAMPLE_BATCH_STRIDE]
    __attribute__((aligned(64)));
static s16 sVmeResampleBatchCoefficients
    [PSP_AUDIO_VME_RESAMPLE_LANES][PSP_AUDIO_VME_RESAMPLE_BATCH_STRIDE]
    __attribute__((aligned(64)));
static s16 sVmeResampleBatchExpected[PSP_AUDIO_VME_RESAMPLE_BATCH_SAMPLES]
    __attribute__((aligned(64)));
static s16 sVmeResampleBatchActual[PSP_AUDIO_VME_RESAMPLE_BATCH_SAMPLES]
    __attribute__((aligned(64)));
typedef struct {
    s16 input;
    u16 volLeft;
    u16 volRight;
    u16 volWet;
    s16 accumulator[4];
    s16 expected[4];
} PspAudioVmeEnvSample;

static PspAudioVmeEnvSample
    sVmeEnvSamples[PSP_AUDIO_VME_ENV_MAX_SAMPLES]
    __attribute__((aligned(64)));
static s16 sVmeTransportMain[PSP_AUDIO_VME_ENV_MAX_SAMPLES]
    __attribute__((aligned(64)));
static s16 sVmeAdpcmHandoffMain[PSP_AUDIO_VME_ADPCM_HANDOFF_MAX_SAMPLES]
    __attribute__((aligned(64)));
static s16 sVmeEnvBoundaryOutput[4][192]
    __attribute__((aligned(64)));
static s16 sVmeEnvRampOutput[4][192]
    __attribute__((aligned(64)));
static u8 sMixerStateBaseline[8192] __attribute__((aligned(64)));
static u8 sMixerStateClone[8192] __attribute__((aligned(64)));
#define PSP_AUDIO_VME_ENV_CAPTURE_MAX_VOICES 32
static s16 sEnvCaptureInputs[PSP_AUDIO_VME_ENV_CAPTURE_MAX_VOICES][192]
    __attribute__((aligned(64)));
static s16 sEnvCaptureAccumulators[4][192] __attribute__((aligned(64)));
static s16 sEnvShadowOutput[4][192] __attribute__((aligned(64)));
static u16 sEnvCaptureVolumes[PSP_AUDIO_VME_ENV_CAPTURE_MAX_VOICES][3]
    __attribute__((aligned(64)));
static u16 sEnvCaptureRates[PSP_AUDIO_VME_ENV_CAPTURE_MAX_VOICES][3]
    __attribute__((aligned(64)));
static s16* sEnvCaptureDestinations[4];
static u32 sEnvCaptureExpected;
static u32 sEnvCaptureCount;
static u32 sEnvCaptureSamples;
static u32 sEnvCaptureMode;
typedef enum {
    PSP_AUDIO_VME_SCRATCH_NONE,
    PSP_AUDIO_VME_SCRATCH_ENV_CAPTURE,
} PspAudioVmeScratchOwner;
static PspAudioVmeScratchOwner sVmeScratchOwner;
static PspAudioVmeScratchOwner sVmeLiveOwner;
#endif
#endif
#endif

#if PSP_AUDIO_VME_BENCH
static volatile PspAudioVmeBenchRow
    sVmeBenchStorage[PSP_AUDIO_VME_BENCH_ROWS]
    __attribute__((aligned(64), section(".uncached")));
static volatile PspAudioVmeResampleBenchResult sVmeResampleBenchStorage
    __attribute__((aligned(64), section(".uncached")));
static volatile PspAudioVmeResampleBenchResult sVmeResampleBatchBenchStorage
    __attribute__((aligned(64), section(".uncached")));
static volatile PspAudioVmeResampleBenchResult sVmeResampleDmacBenchStorage
    __attribute__((aligned(64), section(".uncached")));
static volatile PspAudioVmeAdpcmHandoffResult
    sVmeAdpcmHandoffStorage
    __attribute__((aligned(64), section(".uncached")));
static volatile PspAudioVmeEnvBenchResult
    sVmeEnvBenchStorage[PSP_AUDIO_VME_ENV_BENCH_CASES]
    __attribute__((aligned(64), section(".uncached")));
static volatile PspAudioVmeTransportBenchResult
    sVmeTransportBenchStorage[PSP_AUDIO_VME_TRANSPORT_BENCH_CASES]
    __attribute__((aligned(64), section(".uncached")));
static volatile PspAudioVmeEnvBoundaryBenchResult
    sVmeEnvBoundaryBenchStorage
    __attribute__((aligned(64), section(".uncached")));
static volatile PspAudioVmeEnvPipelineResult
    sVmeEnvPipelineStorage
    __attribute__((aligned(64), section(".uncached")));
static volatile PspAudioVmeEnvRampResult
    sVmeEnvRampStorage
    __attribute__((aligned(64), section(".uncached")));
static volatile PspAudioVmeResidentTailResult
    sVmeResidentTailStorage
    __attribute__((aligned(64), section(".uncached")));
static volatile PspAudioVmeEnvRunResult
    sVmeEnvRunStorage
    __attribute__((aligned(64), section(".uncached")));
#define PSP_AUDIO_VME_BENCH_STATS \
    ((volatile PspAudioVmeBenchRow*) \
        (PSP_AUDIO_ME_UNCACHED | (u32) (uintptr_t) sVmeBenchStorage))
#define PSP_AUDIO_VME_RESAMPLE_BENCH_STATS \
    ((volatile PspAudioVmeResampleBenchResult*) \
        (PSP_AUDIO_ME_UNCACHED | \
         (u32) (uintptr_t) &sVmeResampleBenchStorage))
#define PSP_AUDIO_VME_RESAMPLE_BATCH_BENCH_STATS \
    ((volatile PspAudioVmeResampleBenchResult*) \
        (PSP_AUDIO_ME_UNCACHED | \
         (u32) (uintptr_t) &sVmeResampleBatchBenchStorage))
#define PSP_AUDIO_VME_RESAMPLE_DMAC_BENCH_STATS \
    ((volatile PspAudioVmeResampleBenchResult*) \
        (PSP_AUDIO_ME_UNCACHED | \
         (u32) (uintptr_t) &sVmeResampleDmacBenchStorage))
#define PSP_AUDIO_VME_ADPCM_HANDOFF_STATS \
    ((volatile PspAudioVmeAdpcmHandoffResult*) \
        (PSP_AUDIO_ME_UNCACHED | \
         (u32) (uintptr_t) &sVmeAdpcmHandoffStorage))
#define PSP_AUDIO_VME_ENV_BENCH_STATS \
    ((volatile PspAudioVmeEnvBenchResult*) \
        (PSP_AUDIO_ME_UNCACHED | \
         (u32) (uintptr_t) sVmeEnvBenchStorage))
#define PSP_AUDIO_VME_TRANSPORT_BENCH_STATS \
    ((volatile PspAudioVmeTransportBenchResult*) \
        (PSP_AUDIO_ME_UNCACHED | \
         (u32) (uintptr_t) sVmeTransportBenchStorage))
#define PSP_AUDIO_VME_ENV_BOUNDARY_BENCH_STATS \
    ((volatile PspAudioVmeEnvBoundaryBenchResult*) \
        (PSP_AUDIO_ME_UNCACHED | \
         (u32) (uintptr_t) &sVmeEnvBoundaryBenchStorage))
#define PSP_AUDIO_VME_ENV_PIPELINE_STATS \
    ((volatile PspAudioVmeEnvPipelineResult*) \
        (PSP_AUDIO_ME_UNCACHED | \
         (u32) (uintptr_t) &sVmeEnvPipelineStorage))
#define PSP_AUDIO_VME_ENV_RAMP_STATS \
    ((volatile PspAudioVmeEnvRampResult*) \
        (PSP_AUDIO_ME_UNCACHED | \
         (u32) (uintptr_t) &sVmeEnvRampStorage))
#define PSP_AUDIO_VME_RESIDENT_TAIL_STATS \
    ((volatile PspAudioVmeResidentTailResult*) \
        (PSP_AUDIO_ME_UNCACHED | \
         (u32) (uintptr_t) &sVmeResidentTailStorage))
#define PSP_AUDIO_VME_ENV_RUN_STATS \
    ((volatile PspAudioVmeEnvRunResult*) \
        (PSP_AUDIO_ME_UNCACHED | \
         (u32) (uintptr_t) &sVmeEnvRunStorage))
#endif

#if PSP_AUDIO_VME && PSP_AUDIO_VME_VALIDATE && PSP_AUDIO_VME_BENCH
typedef struct {
    u32 count;
} PspAudioVmeEnvContextParam;

typedef struct {
    u32 count;
    s32 gain;
    u32 secondaryMask;
} PspAudioVmeEnvPipelineContextParam;

typedef struct {
    u32 count;
    s32 gainLeft;
    s32 gainRight;
} PspAudioVmeEnvDryContextParam;

typedef struct {
    u32 count;
} PspAudioVmeEnvRampContextParam;

VME_LIB_CONTEXT_BUILDER(psp_audio_me_vme_env_pipeline_context, value, {
    PspAudioVmeEnvPipelineContextParam* param = value;
    u32 count = param->count - 1;
    u32 multiply = VME_FU_OPCODE_MUL_CONST_RSHIFT_0;
    u32 add = VME_FU_OPCODE_ADD_IBUF_RSHIFT;
    u32 clamp = VME_FU_OPCODE_CLAMP_BACK;

    vme_set(ENABLE, FU_1, param->secondaryMask << 28);
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, VME_DEF_MAPPER);
    vme_icn(AGU_WRITE, VME_DEF_MAPPER);
    vme_pe0(vme_fu(PRIMARY), vme_mux(TOP_0), multiply, 16);
    vme_pe0(fu_reg(PRIMARY, B), (u32) param->gain);
    vme_pe0(agu_top(MODE), VME_DEF_MODE);
    vme_pe0(agu_top(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_base(MODE), VME_DEF_MODE, vme_cyc(8));
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe2(vme_fu(PRIMARY), vme_mux(BASE_2, BASE_0), add, 0);
    vme_pe2(vme_fu(SECONDARY), vme_mux(NONE, STAGING_2), clamp);
    vme_pe2(fu_reg(SECONDARY, A), 32767);
    vme_pe2(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe2(agu_base(MODE), VME_DEF_MODE, vme_cyc(8));
    vme_pe2(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe2(agu_write(MODE), VME_DEF_MODE, vme_cyc(17));
    vme_pe2(agu_write(COUNT), VME_DEF_STEP, count);
});

VME_LIB_CONTEXT_BUILDER(psp_audio_me_vme_env_dry_context, value, {
    PspAudioVmeEnvDryContextParam* param = value;
    u32 count = param->count - 1;
    u32 multiply = VME_FU_OPCODE_MUL_CONST_RSHIFT_0;
    u32 add = VME_FU_OPCODE_ADD_IBUF_RSHIFT;
    u32 clamp = VME_FU_OPCODE_CLAMP_BACK;

    vme_set(ENABLE, FU_1, 0x0f << 28);
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, VME_DEF_MAPPER);
    vme_icn(AGU_WRITE, VME_DEF_MAPPER);
    vme_pe0(vme_fu(PRIMARY), vme_mux(TOP_0), multiply, 16);
    vme_pe0(fu_reg(PRIMARY, B), (u32) param->gainLeft);
    vme_pe0(vme_fu(SECONDARY), vme_mux(NONE, STAGING_0), clamp);
    vme_pe0(fu_reg(SECONDARY, A), 32767);
    vme_pe0(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe0(agu_top(MODE), VME_DEF_MODE);
    vme_pe0(agu_top(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_9);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_base(MODE), VME_DEF_MODE, vme_cyc(11));
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count);

    vme_pe1(vme_fu(PRIMARY), vme_mux(TOP_0), multiply, 16);
    vme_pe1(fu_reg(PRIMARY, B), (u32) param->gainRight);
    vme_pe1(vme_fu(SECONDARY), vme_mux(NONE, STAGING_1), clamp);
    vme_pe1(fu_reg(SECONDARY, A), 32767);
    vme_pe1(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe1(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_9);
    vme_pe1(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe1(agu_base(MODE), VME_DEF_MODE, vme_cyc(11));
    vme_pe1(agu_base(COUNT), VME_DEF_STEP, count);

    vme_pe2(vme_fu(PRIMARY), vme_mux(BASE_2, BASE_0), add, 0);
    vme_pe2(vme_fu(SECONDARY), vme_mux(NONE, STAGING_2), clamp);
    vme_pe2(fu_reg(SECONDARY, A), 32767);
    vme_pe2(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe2(agu_base(MODE), VME_DEF_MODE, vme_cyc(11));
    vme_pe2(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe2(agu_write(MODE), VME_DEF_MODE, vme_cyc(20));
    vme_pe2(agu_write(COUNT), VME_DEF_STEP, count);

    vme_pe3(vme_fu(PRIMARY), vme_mux(BASE_3, BASE_1), add, 0);
    vme_pe3(vme_fu(SECONDARY), vme_mux(NONE, STAGING_3), clamp);
    vme_pe3(fu_reg(SECONDARY, A), 32767);
    vme_pe3(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe3(agu_base(MODE), VME_DEF_MODE, vme_cyc(11));
    vme_pe3(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe3(agu_write(MODE), VME_DEF_MODE, vme_cyc(20));
    vme_pe3(agu_write(COUNT), VME_DEF_STEP, count);
});

VME_LIB_CONTEXT_BUILDER(psp_audio_me_vme_env_ramp_dry_context, value, {
    PspAudioVmeEnvRampContextParam* param = value;
    u32 count = param->count - 1;
    u32 multiply = VME_FU_OPCODE_MUL_VEC_RSHIFT;
    u32 add = VME_FU_OPCODE_ADD_IBUF_RSHIFT;
    u32 clamp = VME_FU_OPCODE_CLAMP_BACK;

    vme_set(ENABLE, FU_1, 0x0f << 28);
    vme_icn(AGU_TOP, VME_DEF_MAPPER);
    vme_icn(AGU_BASE, VME_DEF_MAPPER);
    vme_icn(AGU_WRITE, VME_DEF_MAPPER);
    vme_pe0(vme_fu(PRIMARY), vme_mux(TOP_0, TOP_1), multiply, 16);
    vme_pe0(vme_fu(SECONDARY), vme_mux(NONE, STAGING_0), clamp);
    vme_pe0(fu_reg(SECONDARY, A), 32767);
    vme_pe0(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe0(agu_top(MODE), VME_DEF_MODE);
    vme_pe0(agu_top(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_9);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_base(MODE), VME_DEF_MODE, vme_cyc(11));
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count);

    vme_pe1(vme_fu(PRIMARY), vme_mux(TOP_0, TOP_2), multiply, 16);
    vme_pe1(vme_fu(SECONDARY), vme_mux(NONE, STAGING_1), clamp);
    vme_pe1(fu_reg(SECONDARY, A), 32767);
    vme_pe1(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe1(agu_top(MODE), VME_DEF_MODE);
    vme_pe1(agu_top(COUNT), VME_DEF_STEP, count);
    vme_pe1(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_9);
    vme_pe1(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe1(agu_base(MODE), VME_DEF_MODE, vme_cyc(11));
    vme_pe1(agu_base(COUNT), VME_DEF_STEP, count);

    vme_pe2(vme_fu(PRIMARY), vme_mux(BASE_2, BASE_0), add, 0);
    vme_pe2(vme_fu(SECONDARY), vme_mux(NONE, STAGING_2), clamp);
    vme_pe2(fu_reg(SECONDARY, A), 32767);
    vme_pe2(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe2(agu_top(MODE), VME_DEF_MODE);
    vme_pe2(agu_top(COUNT), VME_DEF_STEP, count);
    vme_pe2(agu_base(MODE), VME_DEF_MODE, vme_cyc(11));
    vme_pe2(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe2(agu_write(MODE), VME_DEF_MODE, vme_cyc(20));
    vme_pe2(agu_write(COUNT), VME_DEF_STEP, count);

    vme_pe3(vme_fu(PRIMARY), vme_mux(BASE_3, BASE_1), add, 0);
    vme_pe3(vme_fu(SECONDARY), vme_mux(NONE, STAGING_3), clamp);
    vme_pe3(fu_reg(SECONDARY, A), 32767);
    vme_pe3(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe3(agu_top(MODE), VME_DEF_MODE);
    vme_pe3(agu_top(COUNT), VME_DEF_STEP, count);
    vme_pe3(agu_base(MODE), VME_DEF_MODE, vme_cyc(11));
    vme_pe3(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe3(agu_write(MODE), VME_DEF_MODE, vme_cyc(20));
    vme_pe3(agu_write(COUNT), VME_DEF_STEP, count);
});

VME_LIB_CONTEXT_BUILDER(psp_audio_me_vme_resident_dry_context, value, {
    PspAudioVmeEnvRampContextParam* param = value;
    u32 count = param->count - 1;
    u32 multiply = VME_FU_OPCODE_MUL_VEC_RSHIFT;

    vme_set(ENABLE, FU_1, 0);
    vme_icn(AGU_TOP, VME_DEF_MAPPER);
    vme_icn(AGU_BASE, VME_DEF_MAPPER);
    vme_icn(AGU_WRITE, VME_DEF_MAPPER);
    vme_pe0(vme_fu(PRIMARY), vme_mux(TOP_1, BASE_0), multiply, 16);
    vme_pe0(agu_top(MODE), VME_DEF_MODE);
    vme_pe0(agu_top(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_base(MODE), VME_DEF_MODE);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe1(vme_fu(PRIMARY), vme_mux(TOP_2, BASE_1), multiply, 16);
    vme_pe1(agu_top(MODE), VME_DEF_MODE);
    vme_pe1(agu_top(COUNT), VME_DEF_STEP, count);
    vme_pe1(agu_base(MODE), VME_DEF_MODE);
    vme_pe1(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe1(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6);
    vme_pe1(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe2(agu_top(MODE), VME_DEF_MODE);
    vme_pe2(agu_top(COUNT), VME_DEF_STEP, count);
});

VME_LIB_CONTEXT_BUILDER(psp_audio_me_vme_resident_dry_add_context, value, {
    PspAudioVmeEnvContextParam* param = value;
    u32 count = param->count - 1;
    u32 add = VME_FU_OPCODE_ADD_IBUF_RSHIFT;
    u32 clamp = VME_FU_OPCODE_CLAMP_BACK;

    vme_set(ENABLE, FU_1, 0x0f << 28);
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, VME_DEF_MAPPER);
    vme_icn(AGU_WRITE, VME_DEF_MAPPER);
    vme_pe0(vme_fu(PRIMARY), vme_mux(NONE, BASE_0), add, 0);
    vme_pe0(vme_fu(SECONDARY), vme_mux(NONE, STAGING_0), clamp);
    vme_pe0(fu_reg(SECONDARY, A), 32767);
    vme_pe0(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe0(agu_base(MODE), VME_DEF_MODE);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_9);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe1(vme_fu(PRIMARY), vme_mux(NONE, BASE_1), add, 0);
    vme_pe1(vme_fu(SECONDARY), vme_mux(NONE, STAGING_1), clamp);
    vme_pe1(fu_reg(SECONDARY, A), 32767);
    vme_pe1(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe1(agu_base(MODE), VME_DEF_MODE);
    vme_pe1(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe1(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_9);
    vme_pe1(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe2(vme_fu(PRIMARY), vme_mux(BASE_2, BASE_0), add, 0);
    vme_pe2(vme_fu(SECONDARY), vme_mux(NONE, STAGING_2), clamp);
    vme_pe2(fu_reg(SECONDARY, A), 32767);
    vme_pe2(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe2(agu_base(MODE), VME_DEF_MODE, 0,
            PSP_AUDIO_VME_RESIDENT_DRY_OFFSET);
    vme_pe2(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe2(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_9,
            PSP_AUDIO_VME_RESIDENT_DRY_OFFSET);
    vme_pe2(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe3(vme_fu(PRIMARY), vme_mux(BASE_3, BASE_1), add, 0);
    vme_pe3(vme_fu(SECONDARY), vme_mux(NONE, STAGING_3), clamp);
    vme_pe3(fu_reg(SECONDARY, A), 32767);
    vme_pe3(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe3(agu_base(MODE), VME_DEF_MODE, 0,
            PSP_AUDIO_VME_RESIDENT_DRY_OFFSET);
    vme_pe3(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe3(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_9,
            PSP_AUDIO_VME_RESIDENT_DRY_OFFSET);
    vme_pe3(agu_write(COUNT), VME_DEF_STEP, count);
});

VME_LIB_CONTEXT_BUILDER(psp_audio_me_vme_env_ramp_wet_context, value, {
    PspAudioVmeEnvRampContextParam* param = value;
    u32 count = param->count - 1;
    u32 multiply = VME_FU_OPCODE_MUL_VEC_RSHIFT;

    vme_set(ENABLE, FU_1, 0);
    vme_icn(AGU_TOP, VME_DEF_MAPPER);
    vme_icn(AGU_BASE, VME_DEF_MAPPER);
    vme_icn(AGU_WRITE, VME_DEF_MAPPER);
    vme_pe0(vme_fu(PRIMARY), vme_mux(TOP_3, BASE_0), multiply, 16);
    vme_pe0(agu_base(MODE), VME_DEF_MODE);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6,
            PSP_AUDIO_VME_ENV_WET_PRODUCT_OFFSET);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe1(vme_fu(PRIMARY), vme_mux(TOP_3, BASE_1), multiply, 16);
    vme_pe1(agu_base(MODE), VME_DEF_MODE);
    vme_pe1(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe1(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6,
            PSP_AUDIO_VME_ENV_WET_PRODUCT_OFFSET);
    vme_pe1(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe3(agu_top(MODE), VME_DEF_MODE);
    vme_pe3(agu_top(COUNT), VME_DEF_STEP, count);
});

VME_LIB_CONTEXT_BUILDER(psp_audio_me_vme_env_wet_multiply_context, value, {
    PspAudioVmeEnvPipelineContextParam* param = value;
    u32 count = param->count - 1;
    u32 multiply = VME_FU_OPCODE_MUL_CONST_RSHIFT_0;

    vme_set(ENABLE, FU_1, 0);
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, VME_DEF_MAPPER);
    vme_icn(AGU_WRITE, VME_DEF_MAPPER);
    vme_pe0(vme_fu(PRIMARY), vme_mux(NONE, BASE_0), multiply, 16);
    vme_pe0(fu_reg(PRIMARY, B), (u32) param->gain);
    vme_pe0(agu_base(MODE), VME_DEF_MODE);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6,
            PSP_AUDIO_VME_ENV_WET_PRODUCT_OFFSET);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe1(vme_fu(PRIMARY), vme_mux(NONE, BASE_1), multiply, 16);
    vme_pe1(fu_reg(PRIMARY, B), (u32) param->gain);
    vme_pe1(agu_base(MODE), VME_DEF_MODE);
    vme_pe1(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe1(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6,
            PSP_AUDIO_VME_ENV_WET_PRODUCT_OFFSET);
    vme_pe1(agu_write(COUNT), VME_DEF_STEP, count);
});

VME_LIB_CONTEXT_BUILDER(psp_audio_me_vme_env_wet_add_context, value, {
    PspAudioVmeEnvContextParam* param = value;
    u32 count = param->count - 1;
    u32 add = VME_FU_OPCODE_ADD_IBUF_RSHIFT;
    u32 clamp = VME_FU_OPCODE_CLAMP_BACK;

    vme_set(ENABLE, FU_1, 0x0f << 28);
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, VME_DEF_MAPPER);
    vme_icn(AGU_WRITE, VME_DEF_MAPPER);
    vme_pe0(vme_fu(PRIMARY), vme_mux(NONE, BASE_0), add, 0);
    vme_pe0(vme_fu(SECONDARY), vme_mux(NONE, STAGING_0), clamp);
    vme_pe0(fu_reg(SECONDARY, A), 32767);
    vme_pe0(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe0(agu_base(MODE), VME_DEF_MODE, 0,
            PSP_AUDIO_VME_ENV_WET_PRODUCT_OFFSET);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_9);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe1(vme_fu(PRIMARY), vme_mux(NONE, BASE_1), add, 0);
    vme_pe1(vme_fu(SECONDARY), vme_mux(NONE, STAGING_1), clamp);
    vme_pe1(fu_reg(SECONDARY, A), 32767);
    vme_pe1(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe1(agu_base(MODE), VME_DEF_MODE, 0,
            PSP_AUDIO_VME_ENV_WET_PRODUCT_OFFSET);
    vme_pe1(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe1(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_9);
    vme_pe1(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe2(vme_fu(PRIMARY), vme_mux(BASE_2, BASE_0), add, 0);
    vme_pe2(vme_fu(SECONDARY), vme_mux(NONE, STAGING_2), clamp);
    vme_pe2(fu_reg(SECONDARY, A), 32767);
    vme_pe2(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe2(agu_base(MODE), VME_DEF_MODE, 0,
            PSP_AUDIO_VME_ENV_WET_OFFSET);
    vme_pe2(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe2(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_9,
            PSP_AUDIO_VME_ENV_WET_OFFSET);
    vme_pe2(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe3(vme_fu(PRIMARY), vme_mux(BASE_3, BASE_1), add, 0);
    vme_pe3(vme_fu(SECONDARY), vme_mux(NONE, STAGING_3), clamp);
    vme_pe3(fu_reg(SECONDARY, A), 32767);
    vme_pe3(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe3(agu_base(MODE), VME_DEF_MODE, 0,
            PSP_AUDIO_VME_ENV_WET_OFFSET);
    vme_pe3(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe3(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_9,
            PSP_AUDIO_VME_ENV_WET_OFFSET);
    vme_pe3(agu_write(COUNT), VME_DEF_STEP, count);
});

VME_LIB_CONTEXT_BUILDER(psp_audio_me_vme_env_clamp_context, value, {
    PspAudioVmeEnvPipelineContextParam* param = value;
    u32 count = param->count - 1;
    u32 multiply = VME_FU_OPCODE_MUL_CONST_RSHIFT_0;
    u32 add = VME_FU_OPCODE_ADD_IBUF_RSHIFT;
    u32 clamp = VME_FU_OPCODE_CLAMP_BACK;

    vme_set(ENABLE, FU_1, param->secondaryMask << 28);
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, VME_DEF_MAPPER);
    vme_icn(AGU_WRITE, VME_DEF_MAPPER);
    vme_pe0(vme_fu(PRIMARY), vme_mux(TOP_0), multiply, 16);
    vme_pe0(fu_reg(PRIMARY, B), (u32) param->gain);
    vme_pe0(agu_top(MODE), VME_DEF_MODE);
    vme_pe0(agu_top(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_base(MODE), VME_DEF_MODE, vme_cyc(8));
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe1(agu_base(MODE), VME_DEF_MODE, vme_cyc(8));
    vme_pe1(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe2(vme_fu(PRIMARY), vme_mux(BASE_1, BASE_0), add, 0);
    vme_pe2(vme_fu(SECONDARY), vme_mux(NONE, STAGING_2), clamp);
    vme_pe2(fu_reg(SECONDARY, A), 32767);
    vme_pe2(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe2(agu_write(MODE), VME_DEF_MODE, vme_cyc(17));
    vme_pe2(agu_write(COUNT), VME_DEF_STEP, count);
});

VME_LIB_CONTEXT_BUILDER(psp_audio_me_vme_env_multiply_context, value, {
    PspAudioVmeEnvContextParam* param = value;
    u32 count = param->count - 1;
    u32 multiply = VME_FU_OPCODE_MUL_VEC_RSHIFT;

    vme_set(ENABLE, FU_1, 0);
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, 0);
    vme_icn(AGU_WRITE, 0);
    vme_pe0(vme_fu(PRIMARY), vme_mux(TOP_0, BASE_0), multiply, 16);
    vme_pe0(agu_top(MODE), VME_DEF_MODE);
    vme_pe0(agu_top(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_base(MODE), VME_DEF_MODE);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe1(vme_fu(PRIMARY), vme_mux(TOP_1, BASE_1), multiply, 16);
    vme_pe2(vme_fu(PRIMARY), vme_mux(TOP_2, BASE_2), multiply, 16);
    vme_pe3(vme_fu(PRIMARY), vme_mux(TOP_3, BASE_3), multiply, 16);
});

VME_LIB_CONTEXT_BUILDER(psp_audio_me_vme_env_add_context, value, {
    PspAudioVmeEnvContextParam* param = value;
    u32 count = param->count - 1;
    u32 add = VME_FU_OPCODE_ADD_IBUF_RSHIFT;
    u32 clamp = VME_FU_OPCODE_CLAMP_BACK;

    vme_set(ENABLE, FU_1, 0xf << 28);
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, 0);
    vme_icn(AGU_WRITE, 0);
    vme_pe0(vme_fu(PRIMARY), vme_mux(TOP_0, BASE_0), add, 0);
    vme_pe0(vme_fu(SECONDARY), vme_mux(NONE, STAGING_0), clamp);
    vme_pe0(fu_reg(SECONDARY, A), 32767);
    vme_pe0(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe0(agu_top(MODE), VME_DEF_MODE);
    vme_pe0(agu_top(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_base(MODE), VME_DEF_MODE);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_9);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count);
    vme_pe1(vme_fu(PRIMARY), vme_mux(TOP_1, BASE_1), add, 0);
    vme_pe1(vme_fu(SECONDARY), vme_mux(NONE, STAGING_1), clamp);
    vme_pe1(fu_reg(SECONDARY, A), 32767);
    vme_pe1(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe2(vme_fu(PRIMARY), vme_mux(TOP_2, BASE_2), add, 0);
    vme_pe2(vme_fu(SECONDARY), vme_mux(NONE, STAGING_2), clamp);
    vme_pe2(fu_reg(SECONDARY, A), 32767);
    vme_pe2(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe3(vme_fu(PRIMARY), vme_mux(TOP_3, BASE_3), add, 0);
    vme_pe3(vme_fu(SECONDARY), vme_mux(NONE, STAGING_3), clamp);
    vme_pe3(fu_reg(SECONDARY, A), 32767);
    vme_pe3(fu_reg(SECONDARY, B), (u32) (s32) -32768);
});
#endif

typedef struct {
    void* address;
    u32 size;
} PspAudioMeCacheRange;

static s32 sPendingCommandCount;
static u32 sPendingStart;
static s32 sBootResult;
static enum {
    ME_COLD,
    ME_STARTING,
    ME_AVAILABLE,
    ME_RETIRED,
} sWorker;
static s32 sWorkerError;
static s32 sPending;
static s32 sLastError;
#if PSP_AUDIO_VME
static s32 sVmeTimedOut;
#endif
#if PSP_AUDIO_ME_MIST
static volatile int sMistPowerCallbackReady;
static volatile int sMistSuspending;
static volatile u32 sMistResumeGeneration;
static u32 sMistValidatedResume;
static int sMistFirmwareTable;
static int sMistPowerLocked;
static SceUID sMistSubmitGate = -1;
static volatile int sMistExiting;
#else
static SceUID sCompletionSema = -1;
static s32 sCompletionReady;
#endif
static PspAudioMeCacheRange sInputRanges[PSP_AUDIO_ME_MAX_INPUT_RANGES];
static u32 sInputRangeCount;
static s32 sInputRangeOverflow;
static PspAudioMeCacheRange sWriteRanges[PSP_AUDIO_ME_MAX_WRITE_RANGES];
static u32 sWriteRangeCount;
static s32 sWriteRangeOverflow;

#if !PSP_AUDIO_ME_MIST
static void psp_audio_me_completion_interrupt(int subIntr, void* arg) {
    (void) subIntr;
    (void) arg;
    if (sCompletionSema > 0) {
        sceKernelSignalSema(sCompletionSema, 1);
    }
}

static void psp_audio_me_drain_completion(void) {
    if (!sCompletionReady) {
        return;
    }
    while (sceKernelPollSema(sCompletionSema, 1) == 0) {
    }
}

static void psp_audio_me_enable_completion(void) {
    int result;

    if (sCompletionReady) {
        return;
    }
    sCompletionSema = sceKernelCreateSema("sf64_audio_me_done", 0, 0, 1, NULL);
    if (sCompletionSema <= 0) {
        sCompletionSema = -1;
        return;
    }
    result = sceKernelRegisterSubIntrHandler(PSP_MECODEC_INT, 0, psp_audio_me_completion_interrupt, NULL);
    if (result < 0) {
        sceKernelDeleteSema(sCompletionSema);
        sCompletionSema = -1;
        return;
    }
    result = sceKernelEnableSubIntr(PSP_MECODEC_INT, 0);
    if (result < 0) {
        sceKernelReleaseSubIntrHandler(PSP_MECODEC_INT, 0);
        sceKernelDeleteSema(sCompletionSema);
        sCompletionSema = -1;
        return;
    }
    sMeCompletionEnabled = 1;
    meLibSync();
    sCompletionReady = 1;
}

#endif

static u32 psp_audio_me_command_dma_size(u32 w0) {
    return ((w0 >> 16) & 0xFF) << 4;
}

static void psp_audio_me_reset_ranges(void) {
    sInputRangeCount = 0;
    sInputRangeOverflow = false;
    sWriteRangeCount = 0;
    sWriteRangeOverflow = false;
}

static void psp_audio_me_record_range(PspAudioMeCacheRange* ranges, u32* count, s32* overflow,
                                      u32 capacity, void* address, u32 size) {
    uintptr_t start;
    uintptr_t end;
    u32 i;

    if ((address == NULL) || (size == 0) || *overflow) {
        return;
    }
    start = (uintptr_t) address & ~(PSP_AUDIO_ME_CACHE_LINE_SIZE - 1);
    end = ((uintptr_t) address + size + PSP_AUDIO_ME_CACHE_LINE_SIZE - 1) &
          ~(PSP_AUDIO_ME_CACHE_LINE_SIZE - 1);
    for (i = 0; i < *count; i++) {
        uintptr_t rangeStart = (uintptr_t) ranges[i].address;
        uintptr_t rangeEnd = rangeStart + ranges[i].size;

        if ((start <= rangeEnd) && (end >= rangeStart)) {
            if (start < rangeStart) {
                rangeStart = start;
            }
            if (end < rangeEnd) {
                end = rangeEnd;
            }
            ranges[i].address = (void*) rangeStart;
            ranges[i].size = end - rangeStart;
            return;
        }
    }
    if (*count >= capacity) {
        *overflow = true;
        return;
    }
    ranges[*count].address = (void*) start;
    ranges[*count].size = end - start;
    (*count)++;
}

static void psp_audio_me_record_input(const void* address, u32 size) {
    psp_audio_me_record_range(sInputRanges, &sInputRangeCount, &sInputRangeOverflow,
                              PSP_AUDIO_ME_MAX_INPUT_RANGES, (void*) address, size);
}

static void psp_audio_me_record_write(void* address, u32 size) {
    psp_audio_me_record_range(sWriteRanges, &sWriteRangeCount, &sWriteRangeOverflow,
                              PSP_AUDIO_ME_MAX_WRITE_RANGES, address, size);
}

static void psp_audio_me_collect_ranges(const Acmd* commands, s32 commandCount) {
    u32 seen[128] = { 0 };
    s32 i;

    psp_audio_me_reset_ranges();
    psp_audio_me_record_input(commands, commandCount * sizeof(*commands));
    for (i = 0; i < commandCount; i++) {
        u32 w0 = commands[i].words.w0;
        u32 w1 = commands[i].words.w1;

        switch (w0 >> 24) {
            case A_ADPCM:
            case A_RESAMPLE:
            case A_S8DEC: {
                // Both state ranges remain covered until the task completes
                u32 slot = (w1 >> 5) & 127;

                if (seen[slot] == w1) {
                    break;
                }
                seen[slot] = w1;
                psp_audio_me_record_input((void*) (uintptr_t) w1, sizeof(ADPCM_STATE));
                psp_audio_me_record_write((void*) (uintptr_t) w1, sizeof(ADPCM_STATE));
                break;
            }
            case A_FILTER:
                if (((w0 >> 16) & 0xFF) > A_INIT) {
                    psp_audio_me_record_input((void*) (uintptr_t) w1, 8 * sizeof(s16));
                } else {
                    psp_audio_me_record_input((void*) (uintptr_t) w1, sizeof(ADPCM_STATE));
                    psp_audio_me_record_write((void*) (uintptr_t) w1, sizeof(ADPCM_STATE));
                }
                break;
            case A_LOADADPCM:
                psp_audio_me_record_input((void*) (uintptr_t) w1, w0 & 0xFFFFFF);
                break;
            case A_LOADBUFF:
                psp_audio_me_record_input((void*) (uintptr_t) w1, psp_audio_me_command_dma_size(w0));
                break;
            case A_SAVEBUFF:
                psp_audio_me_record_input((void*) (uintptr_t) w1, psp_audio_me_command_dma_size(w0));
                psp_audio_me_record_write((void*) (uintptr_t) w1, psp_audio_me_command_dma_size(w0));
                break;
            case A_SETLOOP:
                psp_audio_me_record_input((void*) (uintptr_t) w1, sizeof(ADPCM_STATE));
                break;
            default:
                break;
        }
    }
}

static void psp_audio_me_writeback_inputs(void) {
    u32 i;

    if (sInputRangeOverflow) {
        sceKernelDcacheWritebackAll();
        return;
    }
    for (i = 0; i < sInputRangeCount; i++) {
        sceKernelDcacheWritebackRange(sInputRanges[i].address, sInputRanges[i].size);
    }
}

static void psp_audio_me_invalidate_writes(void) {
    u32 i;

    if (sWriteRangeOverflow) {
        sceKernelDcacheWritebackInvalidateAll();
    } else {
        for (i = 0; i < sWriteRangeCount; i++) {
            sceKernelDcacheInvalidateRange(sWriteRanges[i].address, sWriteRanges[i].size);
        }
    }
    psp_audio_me_reset_ranges();
}

static void psp_audio_me_writeback_range_cpu(const void* address, u32 size) {
    uintptr_t start;
    uintptr_t end;

    if ((address == NULL) || (size == 0)) {
        return;
    }
    start = (uintptr_t) address & ~(PSP_AUDIO_ME_CACHE_LINE_SIZE - 1);
    end = ((uintptr_t) address + size + PSP_AUDIO_ME_CACHE_LINE_SIZE - 1) &
          ~(PSP_AUDIO_ME_CACHE_LINE_SIZE - 1);
    sceKernelDcacheWritebackRange((void*) start, end - start);
}

static void psp_audio_me_invalidate_range_cpu(const void* address, u32 size) {
    uintptr_t start;
    uintptr_t end;

    if ((address == NULL) || (size == 0)) {
        return;
    }
    start = (uintptr_t) address & ~(PSP_AUDIO_ME_CACHE_LINE_SIZE - 1);
    end = ((uintptr_t) address + size + PSP_AUDIO_ME_CACHE_LINE_SIZE - 1) &
          ~(PSP_AUDIO_ME_CACHE_LINE_SIZE - 1);
    sceKernelDcacheInvalidateRange((void*) start, end - start);
}

static void psp_audio_me_invalidate_range_me(const void* address, u32 size) {
    uintptr_t start;
    uintptr_t end;

    if ((address == NULL) || (size == 0)) {
        return;
    }
    start = (uintptr_t) address & ~(PSP_AUDIO_ME_CACHE_LINE_SIZE - 1);
    end = ((uintptr_t) address + size + PSP_AUDIO_ME_CACHE_LINE_SIZE - 1) &
          ~(PSP_AUDIO_ME_CACHE_LINE_SIZE - 1);
    meLibDcacheInvalidateRange((u32) start, end - start);
}

#if !defined(PSP_LOG_ENABLED) || !PSP_LOG_ENABLED
static void psp_audio_me_writeback_range_me(const void* address, u32 size) {
    uintptr_t start;
    uintptr_t end;

    if ((address == NULL) || (size == 0)) {
        return;
    }
    start = (uintptr_t) address & ~(PSP_AUDIO_ME_CACHE_LINE_SIZE - 1);
    end = ((uintptr_t) address + size + PSP_AUDIO_ME_CACHE_LINE_SIZE - 1) &
          ~(PSP_AUDIO_ME_CACHE_LINE_SIZE - 1);
    meLibDcacheWritebackRange((u32) start, end - start);
}
#endif

#if !defined(PSP_LOG_ENABLED) || !PSP_LOG_ENABLED
static void psp_audio_me_invalidate_inputs_me(const Acmd* commands, s32 commandCount) {
    s32 i;

    psp_audio_me_invalidate_range_me(commands, commandCount * sizeof(*commands));
    for (i = 0; i < commandCount; i++) {
        u32 w0 = commands[i].words.w0;
        u32 w1 = commands[i].words.w1;

        switch (w0 >> 24) {
            case A_ADPCM:
            case A_RESAMPLE:
            case A_S8DEC:
                psp_audio_me_invalidate_range_me((void*) (uintptr_t) w1, sizeof(ADPCM_STATE));
                break;
            case A_FILTER:
                psp_audio_me_invalidate_range_me((void*) (uintptr_t) w1,
                                                  ((w0 >> 16) & 0xFF) > A_INIT ?
                                                      8 * sizeof(s16) : sizeof(ADPCM_STATE));
                break;
            case A_LOADADPCM:
                psp_audio_me_invalidate_range_me((void*) (uintptr_t) w1, w0 & 0xFFFFFF);
                break;
            case A_LOADBUFF:
            case A_SAVEBUFF:
                psp_audio_me_invalidate_range_me((void*) (uintptr_t) w1,
                                                  psp_audio_me_command_dma_size(w0));
                break;
            case A_SETLOOP:
                psp_audio_me_invalidate_range_me((void*) (uintptr_t) w1, sizeof(ADPCM_STATE));
                break;
            default:
                break;
        }
    }
}

static void psp_audio_me_writeback_outputs_me(const Acmd* commands, s32 commandCount) {
    s32 i;

    for (i = 0; i < commandCount; i++) {
        u32 w0 = commands[i].words.w0;
        u32 w1 = commands[i].words.w1;

        switch (w0 >> 24) {
            case A_ADPCM:
            case A_RESAMPLE:
            case A_S8DEC:
                psp_audio_me_writeback_range_me((void*) (uintptr_t) w1, sizeof(ADPCM_STATE));
                break;
            case A_FILTER:
                if (((w0 >> 16) & 0xFF) <= A_INIT) {
                    psp_audio_me_writeback_range_me((void*) (uintptr_t) w1, sizeof(ADPCM_STATE));
                }
                break;
            case A_SAVEBUFF:
                psp_audio_me_writeback_range_me((void*) (uintptr_t) w1,
                                                 psp_audio_me_command_dma_size(w0));
                break;
            default:
                break;
        }
    }
    psp_audio_me_writeback_range_me(PspAudioMixer_GetStateAddress(), PspAudioMixer_GetStateSize());
}
#endif

#if PSP_AUDIO_VME
#if PSP_AUDIO_VME_VALIDATE
static int psp_audio_me_vme_mix_synthetic(void);
static int psp_audio_me_vme_filter_synthetic(void);
static int psp_audio_me_vme_resample_synthetic(void);
static void psp_audio_me_vme_adpcm_width_audit(void);
#if PSP_AUDIO_VME_BENCH
static int psp_audio_me_vme_resample_batch_bench(void);
static int psp_audio_me_vme_env_bench(void);
static int psp_audio_me_vme_transport_bench(void);
static int psp_audio_me_vme_env_boundary_bench(void);
static int psp_audio_me_vme_env_pipeline_proof(void);
static int psp_audio_me_vme_env_dry_proof(void);
static int psp_audio_me_vme_env_wet_proof(void);
static int psp_audio_me_vme_env_ramp_proof(void);
static void psp_audio_me_vme_resident_tail_probe(void);
static int psp_audio_me_mixer_state_isolation_proof(void);
static int psp_audio_me_vme_env_clamp_proof(void);
#endif
#endif

static int psp_audio_me_vme_smoke_once(void) {
    static const s16 sInputs[PSP_AUDIO_VME_SMOKE_SAMPLES] = {
        0, 1, -1, 0x7fff, -0x8000, 2, -2, 17,
        -17, 255, -255, 4096, -4096, 16384, -16384, 30000,
    };
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile s32* products = (volatile s32*) VME_BASE_BUFFERS;
    const s32 count = PSP_AUDIO_VME_SMOKE_SAMPLES + PSP_AUDIO_VME_SMOKE_PROLOGUE;
    s32 i;

    for (i = 0; i < PSP_AUDIO_VME_SMOKE_SAMPLES; i++) {
        top[i] = sInputs[i];
    }
    for (; i < count; i++) {
        top[i] = 0;
    }

    sVmeCheckpoint = 6;
    meLibSync();
    sVmeCheckpoint = 7;
    vmeLibStart();
    vme_set(ENABLE, FU_1, 0);
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, 0);
    vme_icn(AGU_WRITE, 0);
    vme_pe0(vme_fu(PRIMARY), vme_mux(TOP_0), VME_FU_OPCODE_MUL_CONST_RSHIFT_0, 0);
    vme_pe0(fu_reg(PRIMARY, B), (u32) (s32) PSP_AUDIO_VME_SMOKE_FACTOR);
    vme_pe0(agu_top(MODE), VME_DEF_MODE);
    vme_pe0(agu_top(COUNT), VME_DEF_STEP, count - 1);
    vme_pe0(agu_base(MODE), VME_DEF_MODE);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count - 1);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count - 1);
    vme_pe0(agu_write(FORMAT_0), PSP_AUDIO_VME_SMOKE_PROLOGUE);
    vme_pe0(agu_write(FORMAT_1), VME_END_TOKEN);
    vmeLibFinish();
    sVmeCheckpoint = 8;
    meLibSync();

    products += PSP_AUDIO_VME_SMOKE_PROLOGUE;
    sVmeRuns++;
    for (i = 0; i < PSP_AUDIO_VME_SMOKE_SAMPLES; i++) {
        s32 expected = (s32) sInputs[i] * PSP_AUDIO_VME_SMOKE_FACTOR;
        s32 actual = products[i];

        sVmeSamples++;
        if (actual != expected) {
            if (sVmeMismatches == 0) {
                sVmeFirstIndex = i;
                sVmeInput = (u32) (s32) sInputs[i];
                sVmeFactor = (u32) (s32) PSP_AUDIO_VME_SMOKE_FACTOR;
                sVmeExpected = (u32) expected;
                sVmeActual = (u32) actual;
            }
            sVmeMismatches++;
        }
    }
    sVmeCheckpoint = 9;
    meLibSync();
    return sVmeMismatches == 0 ? 0 : -1;
}

static int psp_audio_me_vme_smoke(void) {
    s32 run;

    sVmeState = PSP_AUDIO_VME_INITIALIZING;
    sVmeCheckpoint = 1;
    sVmeRuns = 0;
    sVmeSamples = 0;
    sVmeMismatches = 0;
    sVmeFirstIndex = (u32) -1;
    sVmeInput = 0;
    sVmeFactor = PSP_AUDIO_VME_SMOKE_FACTOR;
    sVmeExpected = 0;
    sVmeActual = 0;
    meLibSync();
    meLibExceptionHandlerInit(0);
    sVmeCheckpoint = 2;
    meLibSync();

    for (run = 0; run < PSP_AUDIO_VME_SMOKE_REPEATS; run++) {
        sVmeCheckpoint = 3;
        meLibSync();
        vmeLibEnable();
        sVmeCheckpoint = 4;
        meLibSync();
        vmeLibWipe();
        sVmeCheckpoint = 5;
        meLibSync();
        if (psp_audio_me_vme_smoke_once() < 0) {
            vmeLibDisable();
            sVmeState = PSP_AUDIO_VME_FAULT;
            meLibSync();
            return -1;
        }
        if (run + 1 < PSP_AUDIO_VME_SMOKE_REPEATS) {
            sVmeCheckpoint = 10;
            meLibSync();
            vmeLibDisable();
            sVmeCheckpoint = 11;
            meLibSync();
        }
    }

    sVmeCheckpoint = 12;
    sVmeState = PSP_AUDIO_VME_READY;
    meLibSync();
#if PSP_VME
    if (psp_audio_me_vme_mix_synthetic() < 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
    if (psp_audio_me_vme_filter_synthetic() < 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
    if (psp_audio_me_vme_resample_synthetic() < 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
    psp_audio_me_vme_adpcm_width_audit();
#if PSP_AUDIO_VME_BENCH
    if (psp_audio_me_vme_resample_batch_bench() < 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
    if (psp_audio_me_vme_transport_bench() < 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
    if (psp_audio_me_vme_env_boundary_bench() < 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
    if (psp_audio_me_vme_env_pipeline_proof() < 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
    if (psp_audio_me_vme_env_clamp_proof() < 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
    if (psp_audio_me_vme_env_dry_proof() < 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
    if (psp_audio_me_vme_env_wet_proof() < 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
    if (psp_audio_me_vme_env_ramp_proof() < 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
    psp_audio_me_vme_resident_tail_probe();
    if (psp_audio_me_mixer_state_isolation_proof() < 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
    if (psp_audio_me_vme_env_bench() < 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
#endif
#endif
    return 0;
}
#endif

#if PSP_AUDIO_VME_VALIDATE
static s16 sVmeMixOutput[PSP_AUDIO_VME_MIX_MAX_SAMPLES]
    __attribute__((aligned(64)));
#if PSP_AUDIO_VME_BENCH
static u32 sVmeBenchReadOverhead;
static volatile PspAudioVmeBenchRow* sVmeBenchLastRow;
#endif

static s16 psp_audio_me_clamp16(s32 value) {
    if (value < -0x8000) {
        return -0x8000;
    }
    if (value > 0x7fff) {
        return 0x7fff;
    }
    return (s16) value;
}

u32 PspAudioMe_BenchReadCount(void) {
#if PSP_VME
    u32 count;

    if ((sMeState != PSP_AUDIO_ME_RUN) &&
        (sMeState != PSP_AUDIO_ME_VME_SMOKE)) {
        return 0;
    }

    __asm__ volatile("mfc0 %0, $9" : "=r"(count));
    return count;
#else
    return 0;
#endif
}

#if PSP_AUDIO_VME_BENCH
static u32 psp_audio_me_bench_elapsed(u32 start) {
    u32 elapsed = PspAudioMe_BenchReadCount() - start;

    return elapsed > sVmeBenchReadOverhead ?
           elapsed - sVmeBenchReadOverhead : 0;
}

static void psp_audio_me_bench_reset(void) {
    volatile u32* words = (volatile u32*) PSP_AUDIO_VME_BENCH_STATS;
    volatile u32* resampleWords =
        (volatile u32*) PSP_AUDIO_VME_RESAMPLE_BENCH_STATS;
    volatile u32* batchWords =
        (volatile u32*) PSP_AUDIO_VME_RESAMPLE_BATCH_BENCH_STATS;
    volatile u32* dmacWords =
        (volatile u32*) PSP_AUDIO_VME_RESAMPLE_DMAC_BENCH_STATS;
    volatile u32* handoffWords =
        (volatile u32*) PSP_AUDIO_VME_ADPCM_HANDOFF_STATS;
    volatile u32* envWords =
        (volatile u32*) PSP_AUDIO_VME_ENV_BENCH_STATS;
    volatile u32* transportWords =
        (volatile u32*) PSP_AUDIO_VME_TRANSPORT_BENCH_STATS;
    volatile u32* boundaryWords =
        (volatile u32*) PSP_AUDIO_VME_ENV_BOUNDARY_BENCH_STATS;
    volatile u32* pipelineWords =
        (volatile u32*) PSP_AUDIO_VME_ENV_PIPELINE_STATS;
    volatile u32* rampWords =
        (volatile u32*) PSP_AUDIO_VME_ENV_RAMP_STATS;
    volatile u32* residentWords =
        (volatile u32*) PSP_AUDIO_VME_RESIDENT_TAIL_STATS;
    volatile u32* runWords =
        (volatile u32*) PSP_AUDIO_VME_ENV_RUN_STATS;
    u32 count = (sizeof(sVmeBenchStorage) / sizeof(sVmeBenchStorage[0])) *
                (sizeof(sVmeBenchStorage[0]) / sizeof(u32));
    u32 envWordCount = sizeof(sVmeEnvBenchStorage);
    u32 transportWordCount = sizeof(sVmeTransportBenchStorage);
    u32 best = 0xffffffffU;
    u32 i;

    for (i = 0; i < count; i++) {
        words[i] = 0;
    }
    for (i = 0;
         i < sizeof(*PSP_AUDIO_VME_RESAMPLE_BENCH_STATS) / sizeof(u32);
         i++) {
        resampleWords[i] = 0;
        batchWords[i] = 0;
        dmacWords[i] = 0;
    }
    for (i = 0;
         i < sizeof(*PSP_AUDIO_VME_ADPCM_HANDOFF_STATS) / sizeof(u32);
         i++) {
        handoffWords[i] = 0;
    }
    envWordCount /= sizeof(*envWords);
    for (i = 0; i < envWordCount; i++) {
        envWords[i] = 0;
    }
    transportWordCount /= sizeof(*transportWords);
    for (i = 0; i < transportWordCount; i++) {
        transportWords[i] = 0;
    }
    for (i = 0;
         i < sizeof(*PSP_AUDIO_VME_ENV_BOUNDARY_BENCH_STATS) / sizeof(u32);
         i++) {
        boundaryWords[i] = 0;
    }
    for (i = 0;
         i < sizeof(*PSP_AUDIO_VME_ENV_PIPELINE_STATS) / sizeof(u32);
         i++) {
        pipelineWords[i] = 0;
    }
    for (i = 0;
         i < sizeof(*PSP_AUDIO_VME_ENV_RAMP_STATS) / sizeof(u32);
         i++) {
        rampWords[i] = 0;
    }
    for (i = 0;
         i < sizeof(*PSP_AUDIO_VME_RESIDENT_TAIL_STATS) / sizeof(u32);
         i++) {
        residentWords[i] = 0;
    }
    for (i = 0;
         i < sizeof(*PSP_AUDIO_VME_ENV_RUN_STATS) / sizeof(u32);
         i++) {
        runWords[i] = 0;
    }
    for (i = 0; i < 32; i++) {
        u32 start = PspAudioMe_BenchReadCount();
        u32 elapsed = PspAudioMe_BenchReadCount() - start;

        if (elapsed < best) {
            best = elapsed;
        }
    }
    sVmeBenchReadOverhead = best;
    sVmeBenchLastRow = NULL;
}

static void psp_audio_me_adpcm_handoff_mismatch(
    volatile PspAudioVmeAdpcmHandoffResult* result, u32 mode,
    s32 index, s32 expected, s32 actual) {
    if ((result->pcmMismatches == 0) &&
        (result->stateMismatches == 0)) {
        result->firstMode = mode;
        result->firstIndex = index;
        result->expected = expected;
        result->actual = actual;
    }
    result->pcmMismatches++;
}

void PspAudioMe_BenchmarkAdpcmHandoff(
    const s16* pcm, u32 samples, const s16* state, u32 decodeTicks) {
    s16 localPcm[PSP_AUDIO_VME_ADPCM_HANDOFF_MAX_SAMPLES]
        __attribute__((aligned(64)));
    s16 expectedState[16];
    volatile PspAudioVmeAdpcmHandoffResult* result =
        PSP_AUDIO_VME_ADPCM_HANDOFF_STATS;
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    u32 size = samples * sizeof(s16);
    u32 start;
    u32 index;

    if (result->commands >= PSP_AUDIO_VME_ADPCM_HANDOFF_COMMANDS) {
        return;
    }
    if ((pcm == NULL) || (state == NULL) || (samples == 0) ||
        (samples > PSP_AUDIO_VME_ADPCM_HANDOFF_MAX_SAMPLES) ||
        (sMeState != PSP_AUDIO_ME_RUN) ||
        (sVmeState != PSP_AUDIO_VME_READY) ||
        (sVmeScratchOwner != PSP_AUDIO_VME_SCRATCH_NONE) ||
        (sVmeLiveOwner != PSP_AUDIO_VME_SCRATCH_NONE)) {
        result->skipped++;
        return;
    }

    meCoreMemcpy(expectedState, (void*) state, sizeof(expectedState));
    result->mainAddress = (u32) (uintptr_t) sVmeAdpcmHandoffMain;
    result->localAddress = (u32) (uintptr_t) localPcm;
    result->decodeTicks +=
        decodeTicks > sVmeBenchReadOverhead ?
            decodeTicks - sVmeBenchReadOverhead : 0;

    start = PspAudioMe_BenchReadCount();
    meCoreMemcpy(sVmeAdpcmHandoffMain, (void*) pcm, size);
    result->mainCopyTicks += psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
    meCoreDcacheWritebackRange(sVmeAdpcmHandoffMain, size);
    result->mainPrepareTicks += psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
    vmeLibMemTo16(
        (u32) (uintptr_t) sVmeAdpcmHandoffMain,
        PSP_AUDIO_VME_TOP_WORD_OFFSET,
        samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
    meLibSync();
    result->mainTransferTicks += psp_audio_me_bench_elapsed(start);

    start = PspAudioMe_BenchReadCount();
    for (index = 0; index < samples; index++) {
        if (top[index] != pcm[index]) {
            psp_audio_me_adpcm_handoff_mismatch(
                result, 0, index, pcm[index], top[index]);
            break;
        }
    }
    result->validateTicks += psp_audio_me_bench_elapsed(start);

    start = PspAudioMe_BenchReadCount();
    meCoreMemcpy(localPcm, (void*) pcm, size);
    result->localCopyTicks += psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
    meCoreDcacheWritebackRange(localPcm, size);
    result->localPrepareTicks += psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
    vmeLibMemTo16(
        (u32) (uintptr_t) localPcm, PSP_AUDIO_VME_TOP_WORD_OFFSET,
        samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
    meLibSync();
    result->localTransferTicks += psp_audio_me_bench_elapsed(start);

    start = PspAudioMe_BenchReadCount();
    for (index = 0; index < samples; index++) {
        if (top[index] != pcm[index]) {
            psp_audio_me_adpcm_handoff_mismatch(
                result, 1, index, pcm[index], top[index]);
            break;
        }
    }
    for (index = 0; index < 16; index++) {
        if (state[index] != expectedState[index]) {
            if ((result->pcmMismatches == 0) &&
                (result->stateMismatches == 0)) {
                result->firstMode = 2;
                result->firstIndex = index;
                result->expected = expectedState[index];
                result->actual = state[index];
            }
            result->stateMismatches++;
            break;
        }
    }
    result->validateTicks += psp_audio_me_bench_elapsed(start);

    result->commands++;
    result->samples += samples;
}

static volatile PspAudioVmeBenchRow* psp_audio_me_bench_row(u32 samples) {
    volatile PspAudioVmeBenchRow* empty = NULL;
    u32 i;

    for (i = 0; i < PSP_AUDIO_VME_BENCH_ROWS; i++) {
        volatile PspAudioVmeBenchRow* row = &PSP_AUDIO_VME_BENCH_STATS[i];

        if (row->samples == samples) {
            return row;
        }
        if ((empty == NULL) && (row->samples == 0)) {
            empty = row;
        }
    }
    if (empty != NULL) {
        empty->samples = samples;
    }
    return empty;
}
#endif

static void psp_audio_me_vme_multiply(s32 factor, s32 count,
                                      u32* updateTicks, u32* runTicks) {
#if PSP_AUDIO_VME_BENCH
    u32 start = PspAudioMe_BenchReadCount();
#else
    (void) updateTicks;
    (void) runTicks;
#endif

    vmeLibStart();
    vme_icn(FLOW, 0);
    vme_icn(ARCH, VME_DEF_MAPPER);
    vme_pe0(vme_fu(PRIMARY), vme_mux(TOP_0),
            VME_FU_OPCODE_MUL_CONST_RSHIFT_0, 0);
    vme_pe0(fu_reg(PRIMARY, B), (u32) factor);
    vme_pe0(agu_top(MODE), VME_DEF_MODE);
    vme_pe0(agu_top(COUNT), VME_DEF_STEP, count - 1);
    vme_pe0(agu_base(MODE), VME_DEF_MODE);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count - 1);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count - 1);
    vme_pe0(agu_write(FORMAT_0), PSP_AUDIO_VME_SMOKE_PROLOGUE);
    vme_pe0(agu_write(FORMAT_1), VME_END_TOKEN);
#if PSP_AUDIO_VME_BENCH
    *updateTicks += psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
    vmeLibFinish();
    meLibSync();
    *runTicks += psp_audio_me_bench_elapsed(start);
#else
    vmeLibFinish();
    meLibSync();
#endif
}

int PspAudioMe_ValidateVmeMix(u16 count, s16 gain, const s16* input,
                              const s16* output) {
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile s32* products = (volatile s32*) VME_BASE_BUFFERS;
    volatile s32* highProducts = top + PSP_AUDIO_VME_BUFFER_WORDS;
    s16* vmeOutput = sVmeMixOutput;
    s32 nbytes = PSP_AUDIO_ROUND_UP_32(PSP_AUDIO_ROUND_DOWN_16((u32) count << 4));
    s32 samples = nbytes / (s32) sizeof(s16);
    s32 vmeCount = samples + PSP_AUDIO_VME_SMOKE_PROLOGUE;
    s32 lowFactor = (u16) gain & 0xff;
    s32 highFactor = ((s32) gain - lowFactor) / 256;
#if PSP_AUDIO_VME_BENCH
    volatile PspAudioVmeBenchRow* benchRow = psp_audio_me_bench_row(samples);
    u32 stageTicks;
    u32 updateTicks = 0;
    u32 runTicks = 0;
    u32 readbackTicks = 0;
    u32 postTicks;
    u32 start;
#else
    u32* updateTicks = NULL;
    u32* runTicks = NULL;
#endif
    s32 i;

#if PSP_AUDIO_VME_BENCH
    if (sVmeLiveOwner == PSP_AUDIO_VME_SCRATCH_ENV_CAPTURE) {
        PSP_AUDIO_VME_ENV_RUN_STATS->validatorDeclined++;
        return 0;
    }
#endif
    if ((sVmeState != PSP_AUDIO_VME_READY) || (input == NULL) ||
        (output == NULL) || (samples <= 0) ||
        (samples > PSP_AUDIO_VME_MIX_MAX_SAMPLES)) {
        return 0;
    }

#if PSP_AUDIO_VME_BENCH
    start = PspAudioMe_BenchReadCount();
#endif
    {
        for (i = 0; i < samples; i++) {
            top[i] = input[i];
        }
    }
    for (; i < vmeCount; i++) {
        top[i] = 0;
    }
    meLibSync();
#if PSP_AUDIO_VME_BENCH
    stageTicks = psp_audio_me_bench_elapsed(start);
#endif
    psp_audio_me_vme_multiply(highFactor, vmeCount,
#if PSP_AUDIO_VME_BENCH
                              &updateTicks, &runTicks);
#else
                              updateTicks, runTicks);
#endif

    products += PSP_AUDIO_VME_SMOKE_PROLOGUE;
#if PSP_AUDIO_VME_BENCH
    start = PspAudioMe_BenchReadCount();
#endif
    for (i = 0; i < samples; i++) {
        highProducts[i] = products[i];
    }
#if PSP_AUDIO_VME_BENCH
    readbackTicks += psp_audio_me_bench_elapsed(start);
#endif
    psp_audio_me_vme_multiply(lowFactor, vmeCount,
#if PSP_AUDIO_VME_BENCH
                              &updateTicks, &runTicks);
#else
                              updateTicks, runTicks);
#endif

    sVmeMixCalls++;
#if PSP_AUDIO_VME_BENCH
    start = PspAudioMe_BenchReadCount();
#endif
    for (i = 0; i < samples; i++) {
        s32 product = highProducts[i] * 256 + products[i];

        if (gain == -0x8000) {
            vmeOutput[i] = psp_audio_me_clamp16(
                (s32) output[i] + (product >> 15));
        } else {
            vmeOutput[i] = psp_audio_me_clamp16(
                (((s32) output[i] * 0x7fff + product) + 0x4000) >> 15);
        }
    }
#if PSP_AUDIO_VME_BENCH
    postTicks = psp_audio_me_bench_elapsed(start);
    if (benchRow != NULL) {
        benchRow->calls++;
        benchRow->stageTicks += stageTicks;
        benchRow->updateTicks += updateTicks;
        benchRow->runTicks += runTicks;
        benchRow->readbackTicks += readbackTicks;
        benchRow->postTicks += postTicks;
        sVmeBenchLastRow = benchRow;
    }
#endif
    for (i = 0; i < samples; i++) {
        s16 expected;
        s16 actual = vmeOutput[i];

        if (gain == -0x8000) {
            expected = psp_audio_me_clamp16((s32) output[i] - input[i]);
        } else {
            expected = psp_audio_me_clamp16(
                (((s32) output[i] * 0x7fff + (s32) input[i] * gain) + 0x4000) >> 15);
        }
        sVmeMixSamples++;
        if (actual != expected) {
            if (sVmeMixMismatches == 0) {
                sVmeMixFirstIndex = i;
                sVmeMixInput = (u32) (s32) input[i];
                sVmeMixOldOutput = (u32) (s32) output[i];
                sVmeMixGain = (u32) (s32) gain;
                sVmeMixExpected = (u32) (s32) expected;
                sVmeMixActual = (u32) (s32) actual;
            }
            sVmeMixMismatches++;
        }
    }
    if (sVmeMixMismatches != 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
    return 1;
}

static PSP_VME_ONLY int psp_audio_me_vme_mix_synthetic(void) {
    static const s16 sInput[16] = {
        0, 1, -1, 0x7fff, -0x8000, 2, -2, 17,
        -17, 255, -255, 4096, -4096, 16384, -16384, 30000,
    };
    static const s16 sOutput[16] = {
        0x7fff, -0x8000, 1, -1, 0, 30000, -30000, 17,
        -17, 255, -255, 4096, -4096, 16384, -16384, 0,
    };
    static const s16 sGains[4] = { 0, 0x7fff, -0x7fff, -0x8000 };
    s32 i;

    for (i = 0; i < 4; i++) {
        if (PspAudioMe_ValidateVmeMix(2, sGains[i], sInput, sOutput) != 1) {
            return -1;
        }
    }
#if PSP_AUDIO_VME_BENCH
    psp_audio_me_bench_reset();
#endif
    return 0;
}

static void psp_audio_me_vme_filter4(const s16* input, const s16* filter,
                                     s32* output) {
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile s32* base = (volatile s32*) VME_BASE_BUFFERS;
    volatile s32* coeffs = base + PSP_AUDIO_VME_FILTER_COEFF_OFFSET;
    const u32 op = VME_FU_OPCODE_MAC_INNER_PRODUCT_BIAS;
    const u32 mux0 = vme_mux(TOP_0, BASE_0);
    const u32 mux1 = vme_mux(TOP_1, BASE_0);
    const u32 mux2 = vme_mux(TOP_2, BASE_0);
    const u32 mux3 = vme_mux(TOP_3, BASE_0);
    const u32 shift = 15;
    s32 lane;
    s32 tap;

    for (lane = 0; lane < PSP_AUDIO_VME_FILTER_OUTPUTS; lane++) {
        volatile s32* window = top + lane * PSP_AUDIO_VME_BUFFER_WORDS;

        for (tap = 0; tap < PSP_AUDIO_VME_FILTER_TAPS; tap++) {
            window[tap] = input[lane + tap];
        }
    }
    for (tap = 0; tap < PSP_AUDIO_VME_FILTER_TAPS; tap++) {
        coeffs[tap] = filter[PSP_AUDIO_VME_FILTER_TAPS - 1 - tap];
    }
    meLibSync();

    vmeLibStart();
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, VME_DEF_MAPPER);
    vme_icn(AGU_WRITE, 0);
    vme_pe0(vme_fu(PRIMARY), op, mux0, shift);
    vme_pe0(fu_reg(PRIMARY, B), 0x4000);
    vme_pe0(agu_top(MODE), VME_DEF_MODE);
    vme_pe0(agu_top(COUNT), VME_DEF_STEP, PSP_AUDIO_VME_FILTER_TAPS - 1);
    vme_pe0(agu_base(MODE), VME_DEF_MODE,
            PSP_AUDIO_VME_FILTER_COEFF_OFFSET);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, PSP_AUDIO_VME_FILTER_TAPS - 1);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, PSP_AUDIO_VME_FILTER_TAPS - 1);
    vme_pe0(agu_write(FORMAT_0), 0);
    vme_pe0(agu_write(FORMAT_1), 0);
    vme_pe1(vme_fu(PRIMARY), op, mux1, shift);
    vme_pe1(fu_reg(PRIMARY, B), 0x4000);
    vme_pe2(vme_fu(PRIMARY), op, mux2, shift);
    vme_pe2(fu_reg(PRIMARY, B), 0x4000);
    vme_pe3(vme_fu(PRIMARY), op, mux3, shift);
    vme_pe3(fu_reg(PRIMARY, B), 0x4000);
    vmeLibFinish();
    meLibSync();

    for (lane = 0; lane < PSP_AUDIO_VME_FILTER_OUTPUTS; lane++) {
        output[lane] = base[lane * PSP_AUDIO_VME_BUFFER_WORDS +
                            PSP_AUDIO_VME_FILTER_TAPS - 1];
    }
}

static int psp_audio_me_validate_vme_filter4(const s16* input,
                                             const s16* filter,
                                             const s16* output) {
    s32 actual[PSP_AUDIO_VME_FILTER_OUTPUTS];
    s32 i;

    if ((sVmeState != PSP_AUDIO_VME_READY) || (input == NULL) ||
        (filter == NULL) || (output == NULL)) {
        return 0;
    }
    psp_audio_me_vme_filter4(input, filter, actual);
    sVmeFilterRuns++;
    for (i = 0; i < PSP_AUDIO_VME_FILTER_OUTPUTS; i++) {
        s16 clamped = psp_audio_me_clamp16(actual[i]);

        sVmeFilterOutputs++;
        if (clamped != output[i]) {
            if (sVmeFilterMismatches == 0) {
                sVmeFilterFirstCase = sVmeFilterRuns - 1;
                sVmeFilterFirstIndex = i;
                sVmeFilterExpected = (u32) (s32) output[i];
                sVmeFilterActual = (u32) actual[i];
            }
            sVmeFilterMismatches++;
        }
    }
    if (sVmeFilterMismatches != 0) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
    return 1;
}

static PSP_VME_ONLY int psp_audio_me_vme_filter_synthetic(void) {
    static const s16 sInputs[4][11] = {
        { 0, 1, -1, 32767, -32768, 1234, -2345, 30000,
          -30000, 16384, -16384 },
        { 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767,
          32767, 32767, 32767 },
        { -32768, -32768, -32768, -32768, -32768, -32768, -32768,
          -32768, -32768, -32768, -32768 },
        { 32767, -32768, 30000, -30000, 16384, -16384, 8192, -8192,
          4096, -4096, 1 },
    };
    static const s16 sFilters[4][8] = {
        { 32767, -32768, 16384, -16384, 8192, -8192, 4096, -4096 },
        { 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767 },
        { 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767 },
        { -32768, 32767, -24576, 24576, -16384, 16384, -8192, 8192 },
    };
    s16 expected[PSP_AUDIO_VME_FILTER_OUTPUTS];
    s32 test;
    s32 i;

    for (test = 0; test < 4; test++) {
        for (i = 0; i < PSP_AUDIO_VME_FILTER_OUTPUTS; i++) {
            s64 sample = 0x4000;
            s32 tap;

            for (tap = 0; tap < PSP_AUDIO_VME_FILTER_TAPS; tap++) {
                sample += (s64) sInputs[test][i + tap] *
                          sFilters[test][PSP_AUDIO_VME_FILTER_TAPS - 1 - tap];
            }
            expected[i] = psp_audio_me_clamp16((s32) (sample >> 15));
        }
        if (psp_audio_me_validate_vme_filter4(sInputs[test], sFilters[test],
                                              expected) != 1) {
            return -1;
        }
    }
    return 0;
}

typedef struct {
    s16 inputs[PSP_AUDIO_VME_ADPCM_AUDIT_TERMS];
    s16 coefficients[PSP_AUDIO_VME_ADPCM_AUDIT_TERMS];
} PspAudioVmeAdpcmAuditCase;

static void psp_audio_me_vme_adpcm_term_audit(
    volatile PspAudioVmeAdpcmAuditResult* result) {
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile s32* base = (volatile s32*) VME_BASE_BUFFERS;
    const u32 op = VME_FU_OPCODE_MAC_INNER_PRODUCT_BIAS;
    s32 terms;

    for (terms = 1; terms <= PSP_AUDIO_VME_ADPCM_AUDIT_TERMS; terms++) {
        s32 expected = (1 << terms) - 1;
        s32 actual;
        s32 term;

        for (term = 0; term < terms; term++) {
            top[term] = 1 << term;
            base[term] = 1;
        }
        meLibSync();
        vmeLibStart();
        vme_set(ENABLE, FU_1, 0);
        vme_icn(AGU_TOP, 0);
        vme_icn(AGU_BASE, VME_DEF_MAPPER);
        vme_icn(AGU_WRITE, 0);
        vme_pe0(vme_fu(PRIMARY), op, vme_mux(TOP_0, BASE_0), 0);
        vme_pe0(fu_reg(PRIMARY, B), 0);
        vme_pe0(agu_top(MODE), VME_DEF_MODE);
        vme_pe0(agu_top(COUNT), VME_DEF_STEP, terms - 1);
        vme_pe0(agu_base(MODE), VME_DEF_MODE);
        vme_pe0(agu_base(COUNT), VME_DEF_STEP, terms - 1);
        vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6);
        vme_pe0(agu_write(COUNT), VME_DEF_STEP, terms - 1);
        vme_pe0(agu_write(FORMAT_0), 0);
        vme_pe0(agu_write(FORMAT_1), 0);
        vmeLibFinish();
        meLibSync();

        actual = base[terms - 1];
        result->termRuns++;
        if (actual != expected) {
            if (result->termMismatches == 0) {
                result->firstTermCount = terms;
                result->firstTermExpected = expected;
                result->firstTermActual = actual;
            }
            result->termMismatches++;
        }
    }
}

static void psp_audio_me_vme_adpcm_audit_batch(
    const PspAudioVmeAdpcmAuditCase* cases, s32 run, u32 saturation) {
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile s32* base = (volatile s32*) VME_BASE_BUFFERS;
    const u32 op = VME_FU_OPCODE_MAC_INNER_PRODUCT_BIAS;
    s32 lane;

    for (lane = 0; lane < 4; lane++) {
        const PspAudioVmeAdpcmAuditCase* test = &cases[run * 4 + lane];
        volatile s32* laneInputs = top + lane * PSP_AUDIO_VME_BUFFER_WORDS;
        volatile s32* laneCoefficients = base + lane * PSP_AUDIO_VME_BUFFER_WORDS;
        s32 term;

        for (term = 0; term < PSP_AUDIO_VME_ADPCM_AUDIT_TERMS; term++) {
            laneInputs[term] = test->inputs[term];
            laneCoefficients[term] = test->coefficients[term];
        }
    }
    meLibSync();

    vmeLibStart();
    vme_set(ENABLE, FU_1, 0);
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, VME_DEF_MAPPER);
    vme_icn(AGU_WRITE, 0);
    vme_pe0(vme_fu(PRIMARY), op, vme_mux(TOP_0, BASE_0), saturation, 11);
    vme_pe0(fu_reg(PRIMARY, B), 0);
    vme_pe0(agu_top(MODE), VME_DEF_MODE);
    vme_pe0(agu_top(COUNT), VME_DEF_STEP,
            PSP_AUDIO_VME_ADPCM_AUDIT_TERMS - 1);
    vme_pe0(agu_base(MODE), VME_DEF_MODE);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP,
            PSP_AUDIO_VME_ADPCM_AUDIT_TERMS - 1);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP,
            PSP_AUDIO_VME_ADPCM_AUDIT_TERMS - 1);
    vme_pe0(agu_write(FORMAT_0), 0);
    vme_pe0(agu_write(FORMAT_1), 0);
    vme_pe1(vme_fu(PRIMARY), op, vme_mux(TOP_1, BASE_1), saturation, 11);
    vme_pe1(fu_reg(PRIMARY, B), 0);
    vme_pe2(vme_fu(PRIMARY), op, vme_mux(TOP_2, BASE_2), saturation, 11);
    vme_pe2(fu_reg(PRIMARY, B), 0);
    vme_pe3(vme_fu(PRIMARY), op, vme_mux(TOP_3, BASE_3), saturation, 11);
    vme_pe3(fu_reg(PRIMARY, B), 0);
    vmeLibFinish();
    meLibSync();
}

static PSP_VME_ONLY void psp_audio_me_vme_adpcm_width_audit(void) {
    static const PspAudioVmeAdpcmAuditCase sCases[PSP_AUDIO_VME_ADPCM_AUDIT_CASES] = {
        { { 0 }, { 0 } },
        {
            { 32767, 32767, 28672, 28672, 28672, 28672, 28672, 28672, 28672, 28672 },
            { 32767, 32767, 2048, 32767, 32767, 32767, 32767, 32767, 32767, 32767 },
        },
        {
            { -32768, -32768, -32768, -32768, -32768, -32768, -32768, -32768, -32768, -32768 },
            { 32767, 32767, 2048, 32767, 32767, 32767, 32767, 32767, 32767, 32767 },
        },
        {
            { 32767, -32768, 28672, -32768, 28672, -32768, 28672, -32768, 28672, -32768 },
            { 32767, -32768, 2048, -32768, 32767, -32768, 32767, -32768, 32767, -32768 },
        },
        {
            { 32767, -32768, 28672, -32768, 28672, -32768, 28672, -32768, 28672, -32768 },
            { -32768, 32767, 2048, 32767, -32768, 32767, -32768, 32767, -32768, 32767 },
        },
        {
            { 32767, 32767, 28672, 28672, 28672, 28672, 28672, 28672, 28672, 28672 },
            { 2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048 },
        },
        {
            { -32768, -32768, -32768, -32768, -32768, -32768, -32768, -32768, -32768, -32768 },
            { 2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048, 2048 },
        },
        { { 1 }, { -1 } },
        { { 2047 }, { 1 } },
        { { 2049 }, { -1 } },
        { { 0, 0, 28672 }, { 0, 0, 2048 } },
        { { 0, 0, -32768 }, { 0, 0, 2048 } },
        { { 32767, 32767, 28672 }, { 32767, 32767, 2048 } },
        { { -32768, -32768, -32768 }, { 32767, 32767, 2048 } },
        {
            { 32767, -32768, 16384, -16384, 8192, -8192, 4096, -4096, 2048, -2048 },
            { 32767, 32767, 2048, 32767, 32767, 32767, 32767, 32767, 32767, 32767 },
        },
        {
            { 30000, -30000, -32768, 12345, -23456, 32767, -32768, 8192, -16384, 1 },
            { -32768, 32767, 2048, -24576, 24576, -16384, 16384, -8192, 8192, 32767 },
        },
    };
    volatile PspAudioVmeAdpcmAuditResult* result =
        PSP_AUDIO_VME_ADPCM_AUDIT_STATS;
    volatile s32* base = (volatile s32*) VME_BASE_BUFFERS;
    s32 run;

    result->runs = 0;
    result->vectors = 0;
    result->mismatches = 0;
    result->firstCase = -1;
    result->firstTerms = PSP_AUDIO_VME_ADPCM_AUDIT_TERMS;
    result->termRuns = 0;
    result->termMismatches = 0;
    result->firstTermCount = -1;
    result->firstTermExpected = 0;
    result->firstTermActual = 0;
    result->minAccumulator = 0;
    result->maxAccumulator = 0;
    result->firstWideAccumulator = 0;
    result->firstScalarAccumulator = 0;
    result->firstExpected = 0;
    result->firstActualRaw = 0;
    result->firstActual = 0;
    result->explicitRuns = 0;
    result->explicitMismatches = 0;
    result->firstExplicitCase = -1;
    result->firstExplicitExpected = 0;
    result->firstExplicitRaw = 0;
    result->firstExplicitActual = 0;

    psp_audio_me_vme_adpcm_term_audit(result);

    for (run = 0; run < PSP_AUDIO_VME_ADPCM_AUDIT_CASES / 4; run++) {
        s32 lane;

        psp_audio_me_vme_adpcm_audit_batch(sCases, run, 0);
        result->runs++;

        for (lane = 0; lane < 4; lane++) {
            const PspAudioVmeAdpcmAuditCase* test = &sCases[run * 4 + lane];
            s64 wideAccumulator = 0;
            s32 scalarAccumulator = 0;
            s32 actualRaw;
            s32 actual;
            s32 expected;
            s32 term;

            for (term = 0; term < PSP_AUDIO_VME_ADPCM_AUDIT_TERMS; term++) {
                s32 product = (s32) test->inputs[term] *
                              test->coefficients[term];

                wideAccumulator += product;
                scalarAccumulator = (s32) ((u32) scalarAccumulator +
                                           (u32) product);
            }
            if ((result->vectors == 0) ||
                (wideAccumulator < result->minAccumulator)) {
                result->minAccumulator = wideAccumulator;
            }
            if ((result->vectors == 0) ||
                (wideAccumulator > result->maxAccumulator)) {
                result->maxAccumulator = wideAccumulator;
            }
            expected = psp_audio_me_clamp16(scalarAccumulator >> 11);
            actualRaw = base[lane * PSP_AUDIO_VME_BUFFER_WORDS +
                             PSP_AUDIO_VME_ADPCM_AUDIT_TERMS - 1];
            actual = psp_audio_me_clamp16(actualRaw);
            result->vectors++;
            if (actual != expected) {
                if (result->mismatches == 0) {
                    result->firstCase = run * 4 + lane;
                    result->firstWideAccumulator = wideAccumulator;
                    result->firstScalarAccumulator = scalarAccumulator;
                    result->firstExpected = expected;
                    result->firstActualRaw = actualRaw;
                    result->firstActual = actual;
                }
                result->mismatches++;
            }
        }

        psp_audio_me_vme_adpcm_audit_batch(sCases, run, 24 << 7);
        result->explicitRuns++;
        for (lane = 0; lane < 4; lane++) {
            const PspAudioVmeAdpcmAuditCase* test = &sCases[run * 4 + lane];
            s32 scalarAccumulator = 0;
            s32 actualRaw;
            s32 actual;
            s32 expected;
            s32 term;

            for (term = 0; term < PSP_AUDIO_VME_ADPCM_AUDIT_TERMS; term++) {
                s32 product = (s32) test->inputs[term] *
                              test->coefficients[term];

                scalarAccumulator = (s32) ((u32) scalarAccumulator +
                                           (u32) product);
            }
            expected = psp_audio_me_clamp16(scalarAccumulator >> 11);
            actualRaw = base[lane * PSP_AUDIO_VME_BUFFER_WORDS +
                             PSP_AUDIO_VME_ADPCM_AUDIT_TERMS - 1];
            actual = psp_audio_me_clamp16(actualRaw);
            if (actual != expected) {
                if (result->explicitMismatches == 0) {
                    result->firstExplicitCase = run * 4 + lane;
                    result->firstExplicitExpected = expected;
                    result->firstExplicitRaw = actualRaw;
                    result->firstExplicitActual = actual;
                }
                result->explicitMismatches++;
            }
        }
    }
}

static s32 psp_audio_me_vme_resample_input(s32 lane, s32 index) {
    static const s16 sValues[8] = {
        0, 1, -1, 32767, -32768, 12345, -23456, 30000,
    };

    return sValues[(index + lane * 3) & 7];
}

static s32 psp_audio_me_vme_resample_coefficient(s32 lane, s32 index) {
    static const s16 sValues[8] = {
        32767, -32768, 16384, -16384, 8192, -8192, 1, -1,
    };

    return sValues[(index * 3 + lane) & 7];
}

static PSP_VME_ONLY int psp_audio_me_vme_resample_synthetic(void) {
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile s32* base = (volatile s32*) VME_BASE_BUFFERS;
    const u32 op = VME_FU_OPCODE_MUL_VEC_RSHIFT;
    const u32 round = 1 << 6;
    const u32 shift = 15;
    s32 lane;
    s32 index;

    for (lane = 0; lane < PSP_AUDIO_VME_RESAMPLE_LANES; lane++) {
        volatile s32* inputs = top + lane * PSP_AUDIO_VME_BUFFER_WORDS;
        volatile s32* coefficients = base + lane * PSP_AUDIO_VME_BUFFER_WORDS +
                                     PSP_AUDIO_VME_RESAMPLE_COEFF_OFFSET;

        for (index = 0; index < PSP_AUDIO_VME_RESAMPLE_WORDS; index++) {
            inputs[index] = psp_audio_me_vme_resample_input(lane, index);
            coefficients[index] =
                psp_audio_me_vme_resample_coefficient(lane, index);
        }
    }
    meLibSync();

    vmeLibStart();
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, 0);
    vme_icn(AGU_WRITE, 0);
    vme_pe0(vme_fu(PRIMARY), vme_mux(TOP_0, BASE_0), op, shift, round);
    vme_pe0(agu_top(MODE), VME_DEF_MODE);
    vme_pe0(agu_top(COUNT), VME_DEF_STEP,
            PSP_AUDIO_VME_RESAMPLE_WORDS - 1);
    vme_pe0(agu_base(MODE), VME_DEF_MODE,
            PSP_AUDIO_VME_RESAMPLE_COEFF_OFFSET);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP,
            PSP_AUDIO_VME_RESAMPLE_WORDS - 1);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP,
            PSP_AUDIO_VME_RESAMPLE_WORDS - 1);
    vme_pe0(agu_write(FORMAT_0), 0);
    vme_pe0(agu_write(FORMAT_1), 0);
    vme_pe1(vme_fu(PRIMARY), vme_mux(TOP_1, BASE_1), op, shift, round);
    vme_pe2(vme_fu(PRIMARY), vme_mux(TOP_2, BASE_2), op, shift, round);
    vme_pe3(vme_fu(PRIMARY), vme_mux(TOP_3, BASE_3), op, shift, round);
    vmeLibFinish();
    meLibSync();

    sVmeResampleRuns++;
    for (lane = 0; lane < PSP_AUDIO_VME_RESAMPLE_LANES; lane++) {
        volatile s32* products = base + lane * PSP_AUDIO_VME_BUFFER_WORDS;

        for (index = 0; index < PSP_AUDIO_VME_RESAMPLE_WORDS; index++) {
            s32 input = psp_audio_me_vme_resample_input(lane, index);
            s32 coefficient =
                psp_audio_me_vme_resample_coefficient(lane, index);
            s32 expected = (input * coefficient + 0x4000) >> 15;
            s32 actual = products[index];

            sVmeResampleProducts++;
            if (actual != expected) {
                if (sVmeResampleMismatches == 0) {
                    sVmeResampleFirstLane = lane;
                    sVmeResampleFirstIndex = index;
                    sVmeResampleInput = (u32) input;
                    sVmeResampleCoefficient = (u32) coefficient;
                    sVmeResampleExpected = (u32) expected;
                    sVmeResampleActual = (u32) actual;
                }
                sVmeResampleMismatches++;
            }
        }
    }
    return sVmeResampleMismatches == 0 ? 0 : -1;
}

static void psp_audio_me_vme_resample_command(
    u32 count, const s16* inputs, const s16* coefficients, u32 inputStride,
    u32 coefficientOffset, s32 capturePairs, s32 useDmac,
    volatile PspAudioVmeResampleBenchResult* bench) {
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile s32* base = (volatile s32*) VME_BASE_BUFFERS;
    const u32 multiply = VME_FU_OPCODE_MUL_VEC_RSHIFT;
    const u32 add = VME_FU_OPCODE_ADD_IBUF_RSHIFT;
    const u32 clamp = VME_FU_OPCODE_CLAMP_BACK;
    const u32 round = 1 << 6;
    u32 lane;
    u32 index;
#if PSP_AUDIO_VME_BENCH
    u32 start = PspAudioMe_BenchReadCount();
#else
    (void) bench;
    (void) useDmac;
#endif

#if PSP_AUDIO_VME_BENCH
    if (useDmac) {
        u32 transferSize =
            ((PSP_AUDIO_VME_RESAMPLE_LANES - 1) * inputStride + count) *
            sizeof(s16);

        meCoreDcacheWritebackRange((void*) inputs, transferSize);
        meCoreDcacheWritebackRange((void*) coefficients, transferSize);
        for (lane = 0; lane < PSP_AUDIO_VME_RESAMPLE_LANES; lane += 2) {
            vmeLibMemTo16(
                (u32) (uintptr_t) &inputs[lane * inputStride],
                PSP_AUDIO_VME_TOP_WORD_OFFSET +
                    lane * PSP_AUDIO_VME_LANE_WORDS,
                count, VME_DMAC_TRANSFERT_NO_WAIT);
            vmeLibMemTo16(
                (u32) (uintptr_t) &inputs[(lane + 1) * inputStride],
                PSP_AUDIO_VME_TOP_WORD_OFFSET +
                    (lane + 1) * PSP_AUDIO_VME_LANE_WORDS,
                count, VME_DMAC_TRANSFERT_WAIT_FINISH);
        }
        for (lane = 0; lane < PSP_AUDIO_VME_RESAMPLE_LANES; lane += 2) {
            vmeLibMemTo16(
                (u32) (uintptr_t) &coefficients[lane * inputStride],
                PSP_AUDIO_VME_BASE_WORD_OFFSET +
                    lane * PSP_AUDIO_VME_LANE_WORDS + coefficientOffset,
                count, VME_DMAC_TRANSFERT_NO_WAIT);
            vmeLibMemTo16(
                (u32) (uintptr_t) &coefficients[(lane + 1) * inputStride],
                PSP_AUDIO_VME_BASE_WORD_OFFSET +
                    (lane + 1) * PSP_AUDIO_VME_LANE_WORDS +
                    coefficientOffset,
                count, VME_DMAC_TRANSFERT_WAIT_FINISH);
        }
        meLibSync();
    } else
#endif
    {
        for (lane = 0; lane < PSP_AUDIO_VME_RESAMPLE_LANES; lane++) {
            volatile s32* laneInputs =
                top + lane * PSP_AUDIO_VME_BUFFER_WORDS;
            volatile s32* laneCoefficients =
                base + lane * PSP_AUDIO_VME_BUFFER_WORDS +
                coefficientOffset;

            for (index = 0; index < count; index++) {
                laneInputs[index] = inputs[lane * inputStride + index];
                laneCoefficients[index] =
                    coefficients[lane * inputStride + index];
            }
        }
        meLibSync();
    }
#if PSP_AUDIO_VME_BENCH
    bench->stageTicks += psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
#endif

    vmeLibStart();
    vme_set(ENABLE, FU_1, 0);
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, 0);
    vme_icn(AGU_WRITE, 0);
    vme_pe0(vme_fu(PRIMARY), vme_mux(TOP_0, BASE_0), multiply, 15,
            round);
    vme_pe0(agu_top(MODE), VME_DEF_MODE);
    vme_pe0(agu_top(COUNT), VME_DEF_STEP, count - 1);
    vme_pe0(agu_base(MODE), VME_DEF_MODE,
            coefficientOffset);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count - 1);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count - 1);
    vme_pe0(agu_write(FORMAT_0), 0);
    vme_pe0(agu_write(FORMAT_1), 0);
    vme_pe1(vme_fu(PRIMARY), vme_mux(TOP_1, BASE_1), multiply, 15,
            round);
    vme_pe2(vme_fu(PRIMARY), vme_mux(TOP_2, BASE_2), multiply, 15,
            round);
    vme_pe3(vme_fu(PRIMARY), vme_mux(TOP_3, BASE_3), multiply, 15,
            round);
#if PSP_AUDIO_VME_BENCH
    bench->updateTicks += psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
#endif
    vmeLibFinish();
    meLibSync();
#if PSP_AUDIO_VME_BENCH
    bench->runTicks += psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
#endif

    vmeLibStart();
    vme_set(ENABLE, FU_1, 0);
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, 0);
    vme_icn(AGU_WRITE, 0);
    vme_pe0(vme_fu(PRIMARY), vme_mux(BASE_0, BASE_1), add, 0);
    vme_pe0(agu_base(MODE), VME_DEF_MODE);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count - 1);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_6);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count - 1);
    vme_pe0(agu_write(FORMAT_0), 0);
    vme_pe0(agu_write(FORMAT_1), 0);
    vme_pe1(vme_fu(PRIMARY), vme_mux(BASE_0, BASE_1), add, 0);
    vme_pe2(vme_fu(PRIMARY), vme_mux(BASE_2, BASE_3), add, 0);
    vme_pe3(vme_fu(PRIMARY), vme_mux(BASE_2, BASE_3), add, 0);
#if PSP_AUDIO_VME_BENCH
    bench->updateTicks += psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
#endif
    vmeLibFinish();
    meLibSync();
#if PSP_AUDIO_VME_BENCH
    bench->runTicks += psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
#endif

    if (capturePairs) {
        for (index = 0; index < count; index++) {
            sVmeResamplePair01[index] = base[index];
            sVmeResamplePair23[index] =
                base[2 * PSP_AUDIO_VME_BUFFER_WORDS + index];
        }
    }
#if PSP_AUDIO_VME_BENCH
    bench->pairTicks += psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
#endif

    vmeLibStart();
    vme_set(ENABLE, FU_1, 0xf << 28);
    vme_icn(AGU_TOP, 0);
    vme_icn(AGU_BASE, 0);
    vme_icn(AGU_WRITE, 0);
    vme_pe0(vme_fu(PRIMARY), vme_mux(BASE_0, BASE_2), add, 0);
    vme_pe0(vme_fu(SECONDARY), vme_mux(NONE, STAGING_0), clamp);
    vme_pe0(fu_reg(SECONDARY, A), 32767);
    vme_pe0(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe0(agu_base(MODE), VME_DEF_MODE);
    vme_pe0(agu_base(COUNT), VME_DEF_STEP, count - 1);
    vme_pe0(agu_write(MODE), VME_DEF_MODE, VME_CYCLE_9);
    vme_pe0(agu_write(COUNT), VME_DEF_STEP, count - 1);
    vme_pe0(agu_write(FORMAT_0), 0);
    vme_pe0(agu_write(FORMAT_1), 0);
    vme_pe1(vme_fu(PRIMARY), vme_mux(BASE_0, BASE_2), add, 0);
    vme_pe1(vme_fu(SECONDARY), vme_mux(NONE, STAGING_1), clamp);
    vme_pe1(fu_reg(SECONDARY, A), 32767);
    vme_pe1(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe2(vme_fu(PRIMARY), vme_mux(BASE_0, BASE_2), add, 0);
    vme_pe2(vme_fu(SECONDARY), vme_mux(NONE, STAGING_2), clamp);
    vme_pe2(fu_reg(SECONDARY, A), 32767);
    vme_pe2(fu_reg(SECONDARY, B), (u32) (s32) -32768);
    vme_pe3(vme_fu(PRIMARY), vme_mux(BASE_0, BASE_2), add, 0);
    vme_pe3(vme_fu(SECONDARY), vme_mux(NONE, STAGING_3), clamp);
    vme_pe3(fu_reg(SECONDARY, A), 32767);
    vme_pe3(fu_reg(SECONDARY, B), (u32) (s32) -32768);
#if PSP_AUDIO_VME_BENCH
    bench->updateTicks += psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
#endif
    vmeLibFinish();
    meLibSync();
#if PSP_AUDIO_VME_BENCH
    bench->runTicks += psp_audio_me_bench_elapsed(start);
#endif
}

#if PSP_AUDIO_VME_BENCH
static PSP_VME_ONLY int psp_audio_me_vme_resample_batch_bench(void) {
    volatile PspAudioVmeResampleBenchResult* bench =
        PSP_AUDIO_VME_RESAMPLE_BATCH_BENCH_STATS;
    volatile PspAudioVmeResampleBenchResult* dmacBench =
        PSP_AUDIO_VME_RESAMPLE_DMAC_BENCH_STATS;
    volatile s32* vmeOutput = (volatile s32*) VME_BASE_BUFFERS;
    u32 start;
    u32 index;
    u32 lane;
    u32 run;

    for (lane = 0; lane < PSP_AUDIO_VME_RESAMPLE_LANES; lane++) {
        for (index = 0; index < PSP_AUDIO_VME_RESAMPLE_BATCH_SAMPLES;
             index++) {
            sVmeResampleBatchInputs[lane][index] =
                psp_audio_me_vme_resample_input(lane, index);
            sVmeResampleBatchCoefficients[lane][index] =
                psp_audio_me_vme_resample_coefficient(lane, index);
        }
    }

    for (run = 0; run < PSP_AUDIO_VME_RESAMPLE_BATCH_REPEATS; run++) {
        start = PspAudioMe_BenchReadCount();
        for (index = 0; index < PSP_AUDIO_VME_RESAMPLE_BATCH_SAMPLES;
             index++) {
            s32 sample = 0;

            for (lane = 0; lane < PSP_AUDIO_VME_RESAMPLE_LANES; lane++) {
                sample +=
                    ((s32) sVmeResampleBatchInputs[lane][index] *
                         sVmeResampleBatchCoefficients[lane][index] +
                     0x4000) >> 15;
            }
            sVmeResampleBatchExpected[index] =
                psp_audio_me_clamp16(sample);
        }
        {
            u32 scalarTicks = psp_audio_me_bench_elapsed(start);

            bench->scalarTicks += scalarTicks;
            dmacBench->scalarTicks += scalarTicks;
        }

        psp_audio_me_vme_resample_command(
            PSP_AUDIO_VME_RESAMPLE_BATCH_SAMPLES,
            &sVmeResampleBatchInputs[0][0],
            &sVmeResampleBatchCoefficients[0][0],
            PSP_AUDIO_VME_RESAMPLE_BATCH_STRIDE, 0, 0, 0, bench);

        start = PspAudioMe_BenchReadCount();
        for (index = 0; index < PSP_AUDIO_VME_RESAMPLE_BATCH_SAMPLES;
             index++) {
            sVmeResampleBatchActual[index] = (s16) vmeOutput[index];
        }
        bench->readbackTicks += psp_audio_me_bench_elapsed(start);

        start = PspAudioMe_BenchReadCount();
        for (index = 0; index < PSP_AUDIO_VME_RESAMPLE_BATCH_SAMPLES;
             index++) {
            if (sVmeResampleBatchActual[index] !=
                sVmeResampleBatchExpected[index]) {
                if (bench->mismatches == 0) {
                    bench->firstMismatch = index;
                    bench->expected = sVmeResampleBatchExpected[index];
                    bench->actual = sVmeResampleBatchActual[index];
                }
                bench->mismatches++;
            }
        }
        bench->validateTicks += psp_audio_me_bench_elapsed(start);
        bench->calls++;
        bench->samples += PSP_AUDIO_VME_RESAMPLE_BATCH_SAMPLES;

        start = PspAudioMe_BenchReadCount();
        vmeLibWipe();
        meLibSync();
        bench->wipeTicks += psp_audio_me_bench_elapsed(start);
        if (bench->mismatches != 0) {
            return -1;
        }

        psp_audio_me_vme_resample_command(
            PSP_AUDIO_VME_RESAMPLE_BATCH_SAMPLES,
            &sVmeResampleBatchInputs[0][0],
            &sVmeResampleBatchCoefficients[0][0],
            PSP_AUDIO_VME_RESAMPLE_BATCH_STRIDE, 0, 0, 1, dmacBench);

        start = PspAudioMe_BenchReadCount();
        meCoreDcacheWritebackInvalidateRange(
            sVmeResampleBatchActual,
            sizeof(sVmeResampleBatchActual));
        vmeLibMemFrom16(
            (u32) (uintptr_t) sVmeResampleBatchActual,
            PSP_AUDIO_VME_BASE_WORD_OFFSET,
            PSP_AUDIO_VME_RESAMPLE_BATCH_SAMPLES,
            VME_DMAC_TRANSFERT_WAIT_FINISH);
        meCoreDcacheInvalidateRange(sVmeResampleBatchActual,
                                    sizeof(sVmeResampleBatchActual));
        meLibSync();
        dmacBench->readbackTicks += psp_audio_me_bench_elapsed(start);

        start = PspAudioMe_BenchReadCount();
        for (index = 0; index < PSP_AUDIO_VME_RESAMPLE_BATCH_SAMPLES;
             index++) {
            if (sVmeResampleBatchActual[index] !=
                sVmeResampleBatchExpected[index]) {
                if (dmacBench->mismatches == 0) {
                    dmacBench->firstMismatch = index;
                    dmacBench->expected = sVmeResampleBatchExpected[index];
                    dmacBench->actual = sVmeResampleBatchActual[index];
                }
                dmacBench->mismatches++;
            }
        }
        dmacBench->validateTicks += psp_audio_me_bench_elapsed(start);
        dmacBench->calls++;
        dmacBench->samples += PSP_AUDIO_VME_RESAMPLE_BATCH_SAMPLES;

        start = PspAudioMe_BenchReadCount();
        vmeLibWipe();
        meLibSync();
        dmacBench->wipeTicks += psp_audio_me_bench_elapsed(start);
        if (dmacBench->mismatches != 0) {
            return -1;
        }
    }
    return 0;
}

static void psp_audio_me_vme_transport_mismatch(
    volatile PspAudioVmeTransportBenchResult* result, s32 domain,
    s32 index, s32 expected, s32 actual) {
    if (result->mismatches == 0) {
        result->firstDomain = domain;
        result->firstIndex = index;
        result->expected = expected;
        result->actual = actual;
    }
    result->mismatches++;
}

__attribute__((noinline))
static PSP_VME_ONLY int psp_audio_me_vme_transport_bench(void) {
    static const u32 sCases[PSP_AUDIO_VME_TRANSPORT_BENCH_CASES] = {
        192, 384, 768, 1536, 2048,
    };
    s16 localScratch[PSP_AUDIO_VME_ENV_MAX_SAMPLES]
        __attribute__((aligned(64)));
    volatile s32* vme = (volatile s32*) VME_BASE_BUFFERS;
    u32 caseIndex;

    for (caseIndex = 0;
         caseIndex < PSP_AUDIO_VME_TRANSPORT_BENCH_CASES;
         caseIndex++) {
        volatile PspAudioVmeTransportBenchResult* result =
            &PSP_AUDIO_VME_TRANSPORT_BENCH_STATS[caseIndex];
        u32 count = sCases[caseIndex];
        u32 size = count * sizeof(s16);
        u32 run;
        u32 index;

        result->samples = count;
        result->mainAddress = (u32) (uintptr_t) sVmeTransportMain;
        result->localAddress = (u32) (uintptr_t) localScratch;
        for (run = 0; run < PSP_AUDIO_VME_TRANSPORT_BENCH_REPEATS;
             run++) {
            u32 start;

            for (index = 0; index < count; index++) {
                s16 value = (s16) ((index * 1973 + run * 7919) & 0xffff);

                sVmeTransportMain[index] = value;
                localScratch[index] = value;
            }

            start = PspAudioMe_BenchReadCount();
            meCoreDcacheWritebackRange(sVmeTransportMain, size);
            vmeLibMemTo16(
                (u32) (uintptr_t) sVmeTransportMain,
                PSP_AUDIO_VME_BASE_WORD_OFFSET, count,
                VME_DMAC_TRANSFERT_WAIT_FINISH);
            meLibSync();
            result->mainToTicks += psp_audio_me_bench_elapsed(start);
            for (index = 0; index < count; index++) {
                s32 expected = sVmeTransportMain[index];

                if (vme[index] != expected) {
                    psp_audio_me_vme_transport_mismatch(
                        result, 0, index, expected, vme[index]);
                }
            }

            start = PspAudioMe_BenchReadCount();
            meCoreDcacheWritebackRange(localScratch, size);
            vmeLibMemTo16(
                (u32) (uintptr_t) localScratch,
                PSP_AUDIO_VME_BASE_WORD_OFFSET, count,
                VME_DMAC_TRANSFERT_WAIT_FINISH);
            meLibSync();
            result->localToTicks += psp_audio_me_bench_elapsed(start);
            for (index = 0; index < count; index++) {
                s32 expected = localScratch[index];

                if (vme[index] != expected) {
                    psp_audio_me_vme_transport_mismatch(
                        result, 1, index, expected, vme[index]);
                }
            }

            for (index = 0; index < count; index++) {
                vme[index] = (s16) ((index * 3181 + run * 2377) & 0xffff);
            }
            meLibSync();
            start = PspAudioMe_BenchReadCount();
            meCoreDcacheWritebackInvalidateRange(sVmeTransportMain, size);
            vmeLibMemFrom16(
                (u32) (uintptr_t) sVmeTransportMain,
                PSP_AUDIO_VME_BASE_WORD_OFFSET, count,
                VME_DMAC_TRANSFERT_WAIT_FINISH);
            meCoreDcacheInvalidateRange(sVmeTransportMain, size);
            meLibSync();
            result->mainFromTicks += psp_audio_me_bench_elapsed(start);
            for (index = 0; index < count; index++) {
                s32 expected =
                    (s16) ((index * 3181 + run * 2377) & 0xffff);

                if (sVmeTransportMain[index] != expected) {
                    psp_audio_me_vme_transport_mismatch(
                        result, 2, index, expected,
                        sVmeTransportMain[index]);
                }
            }

            for (index = 0; index < count; index++) {
                vme[index] = (s16) ((index * 1559 + run * 1877) & 0xffff);
            }
            meLibSync();
            start = PspAudioMe_BenchReadCount();
            meCoreDcacheWritebackInvalidateRange(localScratch, size);
            vmeLibMemFrom16(
                (u32) (uintptr_t) localScratch,
                PSP_AUDIO_VME_BASE_WORD_OFFSET, count,
                VME_DMAC_TRANSFERT_WAIT_FINISH);
            meCoreDcacheInvalidateRange(localScratch, size);
            meLibSync();
            result->localFromTicks += psp_audio_me_bench_elapsed(start);
            for (index = 0; index < count; index++) {
                s32 expected =
                    (s16) ((index * 1559 + run * 1877) & 0xffff);

                if (localScratch[index] != expected) {
                    psp_audio_me_vme_transport_mismatch(
                        result, 3, index, expected, localScratch[index]);
                }
            }
            result->calls++;
            if (result->mismatches != 0) {
                vmeLibWipe();
                meLibSync();
                return -1;
            }
        }
    }
    vmeLibWipe();
    meLibSync();
    return 0;
}

static void psp_audio_me_vme_boundary_mismatch(
    volatile PspAudioVmeEnvBoundaryBenchResult* result, s32 output,
    s32 index, s32 expected, s32 actual) {
    if (result->mismatches == 0) {
        result->firstOutput = output;
        result->firstIndex = index;
        result->expected = expected;
        result->actual = actual;
    }
    result->mismatches++;
}

static void psp_audio_me_vme_pipeline_mismatch(
    volatile PspAudioVmeEnvPipelineResult* result, s32 stage, s32 index,
    s32 expected, s32 actual) {
    if ((result->seedMismatches + result->residentMismatches) == 0) {
        result->firstStage = stage;
        result->firstIndex = index;
        result->expected = expected;
        result->actual = actual;
    }
    if (stage == 1) {
        result->seedMismatches++;
    } else {
        result->residentMismatches++;
    }
}

static s32 psp_audio_me_vme_pipeline_input0(u32 index, u32 run) {
    return (s16) ((index * 1973 + run * 7919) & 0xffff);
}

static s32 psp_audio_me_vme_pipeline_input1(u32 index, u32 run) {
    return (s16) ((index * 1559 + run * 2377 + 0x29b7) & 0xffff);
}

static s32 psp_audio_me_vme_pipeline_accumulator(u32 index, u32 run) {
    return (s16) ((index * 3181 + run * 1877 + 0x7211) & 0xffff);
}

static PSP_VME_ONLY int psp_audio_me_vme_env_pipeline_proof(void) {
    const u32 samples = 192;
    const s32 gain0 = 0x7000;
    const s32 gain1 = 0x5000;
    volatile PspAudioVmeEnvPipelineResult* result =
        PSP_AUDIO_VME_ENV_PIPELINE_STATS;
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile s32* base = (volatile s32*) VME_BASE_BUFFERS;
    PspAudioVmeEnvPipelineContextParam param;
    void* context;
    u32 run;
    u32 index;

    param.count = samples;
    param.gain = gain0;
    param.secondaryMask = 2;
    result->voices = 2;
    result->samples = samples;
    context = psp_audio_me_vme_env_pipeline_context(&param);
    for (run = 0; run < PSP_AUDIO_VME_ENV_BENCH_REPEATS; run++) {
        vmeLibWipe();
        for (index = 0; index < samples; index++) {
            top[index] = psp_audio_me_vme_pipeline_input0(index, run);
            base[index] = 0;
            base[2 * PSP_AUDIO_VME_BUFFER_WORDS + index] =
                psp_audio_me_vme_pipeline_accumulator(index, run);
        }
        meLibSync();

        vmeLibStart();
        vmeLibLoadCustomContext(context);
        vmeLibFinish();
        meLibSync();
        result->bestOffset = 0;
        result->offsetMismatches = 0xffffffffU;
        {
            s32 offset;

            for (offset = -8; offset <= 8; offset++) {
                u32 offsetMismatches = offset < 0 ? -offset : offset;

                for (index = offset < 0 ? -offset : 0;
                     index < samples && (s32) index + offset < (s32) samples;
                     index++) {
                    s32 expectedIndex = (s32) index + offset;
                    s32 input = psp_audio_me_vme_pipeline_input0(
                        expectedIndex, run);
                    s32 accumulator =
                        psp_audio_me_vme_pipeline_accumulator(
                            expectedIndex, run);
                    s32 expected = psp_audio_me_clamp16(
                        accumulator + (s16) ((input * gain0) >> 16));
                    s32 actual =
                        base[2 * PSP_AUDIO_VME_BUFFER_WORDS + index];

                    if (actual != expected) {
                        offsetMismatches++;
                    }
                }
                if (offsetMismatches < result->offsetMismatches) {
                    result->bestOffset = offset;
                    result->offsetMismatches = offsetMismatches;
                }
            }
        }
        for (index = 0; index < samples; index++) {
            s32 input = psp_audio_me_vme_pipeline_input0(index, run);
            s32 accumulator =
                psp_audio_me_vme_pipeline_accumulator(index, run);
            s32 contribution = (s16) ((input * gain0) >> 16);
            s32 expected = psp_audio_me_clamp16(
                accumulator + contribution);
            s32 actual =
                base[2 * PSP_AUDIO_VME_BUFFER_WORDS + index];

            if (actual != expected) {
                psp_audio_me_vme_pipeline_mismatch(
                    result, 1, index, expected, actual);
            }
        }
        if (result->seedMismatches != 0) {
            vmeLibWipe();
            meLibSync();
            return -1;
        }

        for (index = 0; index < samples; index++) {
            top[index] = psp_audio_me_vme_pipeline_input1(index, run);
        }
        meLibSync();
        vmeLibStart();
        vme_pe0(fu_reg(PRIMARY, B), (u32) gain1);
        vmeLibFinish();
        meLibSync();
        for (index = 0; index < samples; index++) {
            s32 input0 = psp_audio_me_vme_pipeline_input0(index, run);
            s32 input1 = psp_audio_me_vme_pipeline_input1(index, run);
            s32 accumulator =
                psp_audio_me_vme_pipeline_accumulator(index, run);
            s32 first = psp_audio_me_clamp16(
                accumulator + (s16) ((input0 * gain0) >> 16));
            s32 expected = psp_audio_me_clamp16(
                first + (s16) ((input1 * gain1) >> 16));
            s32 actual =
                base[2 * PSP_AUDIO_VME_BUFFER_WORDS + index];

            if (actual != expected) {
                psp_audio_me_vme_pipeline_mismatch(
                    result, 2, index, expected, actual);
            }
        }
        result->calls++;
        if (result->residentMismatches != 0) {
            vmeLibWipe();
            meLibSync();
            return -1;
        }
    }
    vmeLibWipe();
    meLibSync();
    return 0;
}

static PSP_VME_ONLY int psp_audio_me_vme_env_clamp_proof(void) {
    const u32 samples = 192;
    const s32 gain = 0x7000;
    volatile PspAudioVmeEnvPipelineResult* result =
        PSP_AUDIO_VME_ENV_PIPELINE_STATS;
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile s32* base = (volatile s32*) VME_BASE_BUFFERS;
    PspAudioVmeEnvPipelineContextParam param;
    u32 maskIndex;
    u32 index;

    param.count = samples;
    param.gain = gain;
    result->clampOffsetMismatches = 0xffffffffU;
    for (maskIndex = 0; maskIndex < 4; maskIndex++) {
        void* context;

        param.secondaryMask = 1U << maskIndex;
        context = psp_audio_me_vme_env_clamp_context(&param);
        vmeLibWipe();
        for (index = 0; index < samples; index++) {
            s32 input = (s16) ((index * 1973) & 0xffff);
            s32 accumulator =
                (s16) ((index * 3181 + 0x7211) & 0xffff);

            top[index] = input;
            base[index] = 0;
            base[PSP_AUDIO_VME_BUFFER_WORDS + index] = accumulator;
            base[2 * PSP_AUDIO_VME_BUFFER_WORDS + index] = 0;
        }
        meLibSync();
        vmeLibStart();
        vmeLibLoadCustomContext(context);
        vmeLibFinish();
        meLibSync();

        result->clampMaskBestOffset[maskIndex] = 0;
        result->clampMaskOffsetMismatches[maskIndex] = 0xffffffffU;
        {
            s32 offset;

            for (offset = -8; offset <= 8; offset++) {
                u32 mismatches = offset < 0 ? -offset : offset;

                for (index = offset < 0 ? -offset : 0;
                     index < samples && (s32) index + offset < (s32) samples;
                    index++) {
                    s32 expectedIndex = (s32) index + offset;
                    s32 input =
                        (s16) ((expectedIndex * 1973) & 0xffff);
                    s32 accumulator = (s16) ((expectedIndex * 3181 +
                        0x7211) & 0xffff);
                    s32 expected = psp_audio_me_clamp16(
                        accumulator + (s16) ((input * gain) >> 16));
                    s32 actual =
                        base[2 * PSP_AUDIO_VME_BUFFER_WORDS + index];

                    if (actual != expected) {
                        mismatches++;
                    }
                }
                if (mismatches <
                    result->clampMaskOffsetMismatches[maskIndex]) {
                    result->clampMaskBestOffset[maskIndex] = offset;
                    result->clampMaskOffsetMismatches[maskIndex] =
                        mismatches;
                }
            }
        }
        if (result->clampMaskOffsetMismatches[maskIndex] <
            result->clampOffsetMismatches) {
            result->clampBestOffset =
                result->clampMaskBestOffset[maskIndex];
            result->clampOffsetMismatches =
                result->clampMaskOffsetMismatches[maskIndex];
        }
        if (result->clampMaskOffsetMismatches[maskIndex] ==
            (u32) (result->clampMaskBestOffset[maskIndex] < 0 ?
                -result->clampMaskBestOffset[maskIndex] :
                result->clampMaskBestOffset[maskIndex])) {
            result->clampPassingMask = param.secondaryMask;
        }
    }
    if (result->clampPassingMask == 0) {
        result->clampMismatches = result->clampOffsetMismatches;
        result->firstStage = 3;
        result->firstIndex = -1;
        result->expected = 0;
        result->actual = 0;
        vmeLibWipe();
        meLibSync();
        return -1;
    }
    result->clampMismatches = 0;
    vmeLibWipe();
    meLibSync();
    return 0;
}

static void psp_audio_me_vme_env_dry_mismatch(
    volatile PspAudioVmeEnvPipelineResult* result, u32 lane, u32 stage,
    u32 index, s32 expected, s32 actual) {
    if ((result->drySeedMismatches[0] + result->drySeedMismatches[1] +
         result->dryResidentMismatches[0] +
         result->dryResidentMismatches[1]) == 0) {
        result->dryFirstLane = lane;
        result->dryFirstStage = stage;
        result->dryFirstIndex = index;
        result->dryExpected = expected;
        result->dryActual = actual;
    }
    if (stage == 1) {
        result->drySeedMismatches[lane]++;
    } else {
        result->dryResidentMismatches[lane]++;
    }
}

static s32 psp_audio_me_vme_env_dry_accumulator(
    u32 lane, u32 index, u32 run) {
    return (s16) ((index * (3181 + lane * 419) + run * 1877 +
                   0x7211 + lane * 0x1943) & 0xffff);
}

static PSP_VME_ONLY int psp_audio_me_vme_env_dry_proof(void) {
    const u32 samples = 192;
    const s32 gain0[2] = { 0x7000, 0xd000 };
    const s32 gain1[2] = { 0x5000, 0x3000 };
    volatile PspAudioVmeEnvPipelineResult* result =
        PSP_AUDIO_VME_ENV_PIPELINE_STATS;
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile s32* base = (volatile s32*) VME_BASE_BUFFERS;
    PspAudioVmeEnvDryContextParam param;
    void* context;
    u32 run;
    u32 lane;
    u32 index;

    param.count = samples;
    param.gainLeft = gain0[0];
    param.gainRight = gain0[1];
    result->dryVoices = 2;
    result->drySamples = samples;
    context = psp_audio_me_vme_env_dry_context(&param);
    for (run = 0; run < PSP_AUDIO_VME_ENV_BENCH_REPEATS; run++) {
        vmeLibWipe();
        for (index = 0; index < samples; index++) {
            top[index] = psp_audio_me_vme_pipeline_input0(index, run);
            base[index] = 0;
            base[PSP_AUDIO_VME_BUFFER_WORDS + index] = 0;
            for (lane = 0; lane < 2; lane++) {
                base[(lane + 2) * PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    psp_audio_me_vme_env_dry_accumulator(
                        lane, index, run);
            }
        }
        meLibSync();
        vmeLibStart();
        vmeLibLoadCustomContext(context);
        vmeLibFinish();
        meLibSync();
        for (lane = 0; lane < 2; lane++) {
            for (index = 0; index < samples; index++) {
                s32 input = psp_audio_me_vme_pipeline_input0(index, run);
                s32 accumulator = psp_audio_me_vme_env_dry_accumulator(
                    lane, index, run);
                s32 contribution = (s16) ((input * gain0[lane]) >> 16);
                s32 expected = psp_audio_me_clamp16(
                    accumulator + contribution);
                s32 actual = base[(lane + 2) *
                    PSP_AUDIO_VME_BUFFER_WORDS + index];

                if (actual != expected) {
                    psp_audio_me_vme_env_dry_mismatch(
                        result, lane, 1, index, expected, actual);
                }
            }
        }
        if ((result->drySeedMismatches[0] +
             result->drySeedMismatches[1]) != 0) {
            vmeLibWipe();
            meLibSync();
            return -1;
        }

        for (index = 0; index < samples; index++) {
            top[index] = psp_audio_me_vme_pipeline_input1(index, run);
        }
        meLibSync();
        vmeLibStart();
        vme_pe0(fu_reg(PRIMARY, B), (u32) gain1[0]);
        vme_pe1(fu_reg(PRIMARY, B), (u32) gain1[1]);
        vmeLibFinish();
        meLibSync();
        for (lane = 0; lane < 2; lane++) {
            for (index = 0; index < samples; index++) {
                s32 input0 = psp_audio_me_vme_pipeline_input0(index, run);
                s32 input1 = psp_audio_me_vme_pipeline_input1(index, run);
                s32 accumulator = psp_audio_me_vme_env_dry_accumulator(
                    lane, index, run);
                s32 first = psp_audio_me_clamp16(
                    accumulator +
                    (s16) ((input0 * gain0[lane]) >> 16));
                s32 expected = psp_audio_me_clamp16(
                    first + (s16) ((input1 * gain1[lane]) >> 16));
                s32 actual = base[(lane + 2) *
                    PSP_AUDIO_VME_BUFFER_WORDS + index];

                if (actual != expected) {
                    psp_audio_me_vme_env_dry_mismatch(
                        result, lane, 2, index, expected, actual);
                }
            }
        }
        result->dryCalls++;
        if ((result->dryResidentMismatches[0] +
             result->dryResidentMismatches[1]) != 0) {
            vmeLibWipe();
            meLibSync();
            return -1;
        }
    }
    vmeLibWipe();
    meLibSync();
    return 0;
}

static void psp_audio_me_vme_env_wet_mismatch(
    volatile PspAudioVmeEnvPipelineResult* result, u32 lane, u32 stage,
    u32 index, s32 expected, s32 actual) {
    if ((result->wetProductMismatches[0] +
         result->wetProductMismatches[1] +
         result->wetSeedMismatches[0] + result->wetSeedMismatches[1] +
         result->wetResidentMismatches[0] +
         result->wetResidentMismatches[1]) == 0) {
        result->wetFirstLane = lane;
        result->wetFirstStage = stage;
        result->wetFirstIndex = index;
        result->wetExpected = expected;
        result->wetActual = actual;
    }
    if ((stage == 1) || (stage == 3)) {
        result->wetProductMismatches[lane]++;
    } else if (stage == 2) {
        result->wetSeedMismatches[lane]++;
    } else {
        result->wetResidentMismatches[lane]++;
    }
}

static s32 psp_audio_me_vme_env_wet_accumulator(
    u32 lane, u32 index, u32 run) {
    return (s16) ((index * (2377 + lane * 313) + run * 1559 +
                   0x1943 + lane * 0x53b1) & 0xffff);
}

static PSP_VME_ONLY int psp_audio_me_vme_env_wet_proof(void) {
    const u32 samples = 192;
    const s32 gain0[2] = { 0x7000, 0xd000 };
    const s32 gain1[2] = { 0x5000, 0x3000 };
    const s32 wetGain0 = 0xb000;
    const s32 wetGain1 = 0x6000;
    volatile PspAudioVmeEnvPipelineResult* result =
        PSP_AUDIO_VME_ENV_PIPELINE_STATS;
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile s32* base = (volatile s32*) VME_BASE_BUFFERS;
    PspAudioVmeEnvDryContextParam dryParam;
    PspAudioVmeEnvPipelineContextParam wetMultiplyParam;
    PspAudioVmeEnvContextParam wetAddParam;
    void* dryContext;
    void* wetMultiplyContext;
    void* wetAddContext;
    u32 run;
    u32 lane;
    u32 index;
    u32 start;

    dryParam.count = samples;
    dryParam.gainLeft = gain0[0];
    dryParam.gainRight = gain0[1];
    wetMultiplyParam.count = samples;
    wetMultiplyParam.gain = wetGain0;
    wetMultiplyParam.secondaryMask = 0;
    wetAddParam.count = samples;
    result->wetVoices = 2;
    result->wetSamples = samples;
    dryContext = psp_audio_me_vme_env_dry_context(&dryParam);
    wetMultiplyContext =
        psp_audio_me_vme_env_wet_multiply_context(&wetMultiplyParam);
    wetAddContext = psp_audio_me_vme_env_wet_add_context(&wetAddParam);
    for (run = 0; run < PSP_AUDIO_VME_ENV_BENCH_REPEATS; run++) {
        vmeLibWipe();
        for (index = 0; index < samples; index++) {
            top[index] = psp_audio_me_vme_pipeline_input0(index, run);
            base[index] = 0;
            base[PSP_AUDIO_VME_BUFFER_WORDS + index] = 0;
            for (lane = 0; lane < 2; lane++) {
                base[(lane + 2) * PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    psp_audio_me_vme_env_dry_accumulator(
                        lane, index, run);
                base[(lane + 2) * PSP_AUDIO_VME_BUFFER_WORDS +
                     PSP_AUDIO_VME_ENV_WET_OFFSET + index] =
                    psp_audio_me_vme_env_wet_accumulator(
                        lane, index, run);
            }
        }
        meLibSync();
        start = PspAudioMe_BenchReadCount();
        vmeLibStart();
        vmeLibLoadCustomContext(dryContext);
        vmeLibFinish();
        result->wetTicks += psp_audio_me_bench_elapsed(start);
        start = PspAudioMe_BenchReadCount();
        vmeLibStart();
        vmeLibLoadCustomContext(wetMultiplyContext);
        vmeLibFinish();
        result->wetTicks += psp_audio_me_bench_elapsed(start);
        meLibSync();
        for (lane = 0; lane < 2; lane++) {
            for (index = 0; index < samples; index++) {
                s32 input = psp_audio_me_vme_pipeline_input0(index, run);
                s32 dry = (s16) ((input * gain0[lane]) >> 16);
                s32 expected = (s16) ((dry * wetGain0) >> 16);
                s32 actual = base[lane * PSP_AUDIO_VME_BUFFER_WORDS +
                                  PSP_AUDIO_VME_ENV_WET_PRODUCT_OFFSET +
                                  index];

                if (actual != expected) {
                    psp_audio_me_vme_env_wet_mismatch(
                        result, lane, 1, index, expected, actual);
                }
            }
        }
        if ((result->wetProductMismatches[0] +
             result->wetProductMismatches[1]) != 0) {
            vmeLibWipe();
            meLibSync();
            return -1;
        }
        start = PspAudioMe_BenchReadCount();
        vmeLibStart();
        vmeLibLoadCustomContext(wetAddContext);
        vmeLibFinish();
        result->wetTicks += psp_audio_me_bench_elapsed(start);
        meLibSync();
        for (lane = 0; lane < 2; lane++) {
            for (index = 0; index < samples; index++) {
                s32 input = psp_audio_me_vme_pipeline_input0(index, run);
                s32 dry = (s16) ((input * gain0[lane]) >> 16);
                s32 wet = (s16) ((dry * wetGain0) >> 16);
                s32 accumulator = psp_audio_me_vme_env_wet_accumulator(
                    lane, index, run);
                s32 expected = psp_audio_me_clamp16(accumulator + wet);
                s32 actual = base[(lane + 2) *
                    PSP_AUDIO_VME_BUFFER_WORDS +
                    PSP_AUDIO_VME_ENV_WET_OFFSET + index];

                if (actual != expected) {
                    psp_audio_me_vme_env_wet_mismatch(
                        result, lane, 2, index, expected, actual);
                }
            }
        }
        if ((result->wetSeedMismatches[0] +
             result->wetSeedMismatches[1]) != 0) {
            vmeLibWipe();
            meLibSync();
            return -1;
        }

        for (index = 0; index < samples; index++) {
            top[index] = psp_audio_me_vme_pipeline_input1(index, run);
        }
        meLibSync();
        start = PspAudioMe_BenchReadCount();
        vmeLibStart();
        vmeLibLoadCustomContext(dryContext);
        vme_pe0(fu_reg(PRIMARY, B), (u32) gain1[0]);
        vme_pe1(fu_reg(PRIMARY, B), (u32) gain1[1]);
        vmeLibFinish();
        result->wetTicks += psp_audio_me_bench_elapsed(start);
        start = PspAudioMe_BenchReadCount();
        vmeLibStart();
        vmeLibLoadCustomContext(wetMultiplyContext);
        vme_pe0(fu_reg(PRIMARY, B), (u32) wetGain1);
        vme_pe1(fu_reg(PRIMARY, B), (u32) wetGain1);
        vmeLibFinish();
        result->wetTicks += psp_audio_me_bench_elapsed(start);
        meLibSync();
        for (lane = 0; lane < 2; lane++) {
            for (index = 0; index < samples; index++) {
                s32 input = psp_audio_me_vme_pipeline_input1(index, run);
                s32 dry = (s16) ((input * gain1[lane]) >> 16);
                s32 expected = (s16) ((dry * wetGain1) >> 16);
                s32 actual = base[lane * PSP_AUDIO_VME_BUFFER_WORDS +
                                  PSP_AUDIO_VME_ENV_WET_PRODUCT_OFFSET +
                                  index];

                if (actual != expected) {
                    psp_audio_me_vme_env_wet_mismatch(
                        result, lane, 3, index, expected, actual);
                }
            }
        }
        if ((result->wetProductMismatches[0] +
             result->wetProductMismatches[1]) != 0) {
            vmeLibWipe();
            meLibSync();
            return -1;
        }
        start = PspAudioMe_BenchReadCount();
        vmeLibStart();
        vmeLibLoadCustomContext(wetAddContext);
        vmeLibFinish();
        result->wetTicks += psp_audio_me_bench_elapsed(start);
        meLibSync();
        for (lane = 0; lane < 2; lane++) {
            for (index = 0; index < samples; index++) {
                s32 input0 = psp_audio_me_vme_pipeline_input0(index, run);
                s32 input1 = psp_audio_me_vme_pipeline_input1(index, run);
                s32 dry0 = (s16) ((input0 * gain0[lane]) >> 16);
                s32 dry1 = (s16) ((input1 * gain1[lane]) >> 16);
                s32 wet0 = (s16) ((dry0 * wetGain0) >> 16);
                s32 wet1 = (s16) ((dry1 * wetGain1) >> 16);
                s32 accumulator = psp_audio_me_vme_env_wet_accumulator(
                    lane, index, run);
                s32 first = psp_audio_me_clamp16(accumulator + wet0);
                s32 expected = psp_audio_me_clamp16(first + wet1);
                s32 actual = base[(lane + 2) *
                    PSP_AUDIO_VME_BUFFER_WORDS +
                    PSP_AUDIO_VME_ENV_WET_OFFSET + index];

                if (actual != expected) {
                    psp_audio_me_vme_env_wet_mismatch(
                        result, lane, 4, index, expected, actual);
                }
            }
        }
        result->wetCalls++;
        if ((result->wetResidentMismatches[0] +
             result->wetResidentMismatches[1]) != 0) {
            vmeLibWipe();
            meLibSync();
            return -1;
        }
    }
    vmeLibWipe();
    meLibSync();
    return 0;
}

static u16 psp_audio_me_vme_env_ramp_volume(
    u16 initial, u16 rate, u32 index) {
    return (u16) (initial + rate * (index >> 3));
}

#define PSP_AUDIO_VME_ENV_RAMP_VOICES 16
#define PSP_AUDIO_VME_RESIDENT_TAIL_VOICES 17

static u16 psp_audio_me_vme_env_ramp_initial(u32 voice, u32 lane) {
    static const u16 sBase[3] = { 0xf000, 0x5100, 0xb000 };

    return (u16) (sBase[lane] + voice * (0x1731 + lane * 0x0b47));
}

static u16 psp_audio_me_vme_env_ramp_rate(u32 voice, u32 lane) {
    static const u16 sBase[3] = { 0x0311, (u16) -0x0173, 0x0087 };

    return (u16) (sBase[lane] + voice * (0x003d + lane * 0x001a));
}

static s16 psp_audio_me_vme_env_ramp_input(
    u32 voice, u32 index, u32 run) {
    return (s16) ((index * 1973 + voice * 3181 + run * 1237 + 0x4211) &
                  0xffff);
}

static void psp_audio_me_vme_env_ramp_mismatch(
    volatile PspAudioVmeEnvRampResult* result, u32 stage, u32 lane,
    u32 index, s32 expected, s32 actual) {
    if (result->mismatches == 0) {
        result->firstStage = stage;
        result->firstLane = lane;
        result->firstIndex = index;
        result->expected = expected;
        result->actual = actual;
    }
    result->mismatches++;
}

static s16 psp_audio_me_vme_resident_tail_source(
    u32 lane, u32 index, u32 run) {
    return (s16) psp_audio_me_vme_resample_input(
        lane, index + run * 13);
}

static s16 psp_audio_me_vme_resident_tail_coefficient(
    u32 lane, u32 index, u32 run) {
    return (s16) psp_audio_me_vme_resample_coefficient(
        lane, index + run * 7);
}

static void psp_audio_me_vme_resident_tail_mismatch(
    volatile PspAudioVmeResidentTailResult* result, u32 stage, s32 lane,
    u32 index, s32 expected, s32 actual) {
    if ((result->resampleMismatches + result->stateMismatches +
         result->accumulatorMismatches + result->dryProductMismatches +
         result->wetProductMismatches + result->materializeMismatches) == 0) {
        result->firstStage = stage;
        result->firstLane = lane;
        result->firstIndex = index;
        result->expected = expected;
        result->actual = actual;
    }
    if (stage == 1) {
        result->resampleMismatches++;
    } else if (stage == 2) {
        result->stateMismatches++;
    } else if (stage == 3) {
        result->dryProductMismatches++;
    } else if (stage == 4) {
        result->wetProductMismatches++;
    } else if (stage == 5) {
        result->dryAccumulatorMismatches++;
        result->accumulatorMismatches++;
    } else if (stage == 6) {
        result->wetAccumulatorMismatches++;
        result->accumulatorMismatches++;
    } else {
        result->materializeMismatches++;
    }
}

static void psp_audio_me_scalar_resident_tail(
    s16 accumulators[4][192], u32 run) {
    const u32 samples = 176;
    u32 voice;
    u32 index;
    u32 lane;

    for (index = 0; index < samples; index++) {
        accumulators[0][index] =
            psp_audio_me_vme_env_dry_accumulator(0, index, run);
        accumulators[1][index] =
            psp_audio_me_vme_env_dry_accumulator(1, index, run);
        accumulators[2][index] =
            psp_audio_me_vme_env_wet_accumulator(0, index, run);
        accumulators[3][index] =
            psp_audio_me_vme_env_wet_accumulator(1, index, run);
    }
    for (voice = 0; voice < PSP_AUDIO_VME_RESIDENT_TAIL_VOICES; voice++) {
        u32 fixture = run * PSP_AUDIO_VME_RESIDENT_TAIL_VOICES + voice;

        for (index = 0; index < samples; index++) {
            s32 output = 0;
            u16 wetVolume = psp_audio_me_vme_env_ramp_volume(
                psp_audio_me_vme_env_ramp_initial(voice, 2),
                psp_audio_me_vme_env_ramp_rate(voice, 2), index);

            for (lane = 0; lane < PSP_AUDIO_VME_RESAMPLE_LANES; lane++) {
                s16 input = psp_audio_me_vme_resident_tail_source(
                    lane, index, fixture);
                s16 coefficient = psp_audio_me_vme_resident_tail_coefficient(
                    lane, index, fixture);

                output += ((s32) input * coefficient + 0x4000) >> 15;
            }
            output = psp_audio_me_clamp16(output);
            for (lane = 0; lane < 2; lane++) {
                u16 dryVolume = psp_audio_me_vme_env_ramp_volume(
                    psp_audio_me_vme_env_ramp_initial(voice, lane),
                    psp_audio_me_vme_env_ramp_rate(voice, lane), index);
                s16 dry = (s16) ((output * (s32) dryVolume) >> 16);
                s16 wet = (s16) ((dry * (s32) wetVolume) >> 16);

                accumulators[lane][index] = psp_audio_me_clamp16(
                    accumulators[lane][index] + dry);
                accumulators[lane + 2][index] = psp_audio_me_clamp16(
                    accumulators[lane + 2][index] + wet);
            }
        }
    }
}

__attribute__((noinline))
static PSP_VME_ONLY void psp_audio_me_vme_resident_tail_probe(void) {
    const u32 samples = 176;
    volatile PspAudioVmeResidentTailResult* result =
        PSP_AUDIO_VME_RESIDENT_TAIL_STATS;
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile s32* base = (volatile s32*) VME_BASE_BUFFERS;
    s16 expectedAccumulators[4][192] __attribute__((aligned(64)));
    s16 scalarAccumulators[4][192] __attribute__((aligned(64)));
    s16 expectedState[16];
    s16 actualState[16];
    u32 run;

    result->voices = PSP_AUDIO_VME_RESIDENT_TAIL_VOICES;
    result->samples = samples * PSP_AUDIO_VME_RESIDENT_TAIL_VOICES;
    result->firstStage = -1;
    result->firstLane = -1;
    result->firstIndex = -1;
    for (run = 0; run < PSP_AUDIO_VME_ENV_BENCH_REPEATS; run++) {
        volatile PspAudioVmeResampleBenchResult resampleBench;
        PspAudioVmeEnvRampContextParam rampParam;
        PspAudioVmeEnvContextParam addParam;
        void* dryContext;
        void* dryAddContext;
        void* wetContext;
        void* wetAddContext;
        u32 benchReadOverhead = sVmeBenchReadOverhead;
        u32 totalStart;
        u32 validationTicks = 0;
        u32 start;
        u32 lane;
        u32 index;
        u32 voice;

        sVmeBenchReadOverhead = 0;
        start = PspAudioMe_BenchReadCount();
        psp_audio_me_scalar_resident_tail(scalarAccumulators, run);
        result->scalarTailTicks += psp_audio_me_bench_elapsed(start);
        totalStart = PspAudioMe_BenchReadCount();
        result->counterOverhead = benchReadOverhead;

        start = PspAudioMe_BenchReadCount();
        for (index = 0; index < samples; index++) {
            sEnvCaptureAccumulators[0][index] =
                psp_audio_me_vme_env_dry_accumulator(0, index, run);
            sEnvCaptureAccumulators[1][index] =
                psp_audio_me_vme_env_dry_accumulator(1, index, run);
            sEnvCaptureAccumulators[2][index] =
                psp_audio_me_vme_env_wet_accumulator(0, index, run);
            sEnvCaptureAccumulators[3][index] =
                psp_audio_me_vme_env_wet_accumulator(1, index, run);
            for (lane = 0; lane < 4; lane++) {
                expectedAccumulators[lane][index] =
                    sEnvCaptureAccumulators[lane][index];
            }
        }
        result->sourcePrepareTicks += psp_audio_me_bench_elapsed(start);

        start = PspAudioMe_BenchReadCount();
        vmeLibWipe();
        meLibSync();
        result->resetTicks += psp_audio_me_bench_elapsed(start);

        start = PspAudioMe_BenchReadCount();
        meCoreDcacheWritebackRange(sEnvCaptureAccumulators,
                                   sizeof(sEnvCaptureAccumulators));
        vmeLibMemTo16((u32) (uintptr_t) sEnvCaptureAccumulators[0],
                      PSP_AUDIO_VME_BASE_WORD_OFFSET +
                          2 * PSP_AUDIO_VME_LANE_WORDS +
                          PSP_AUDIO_VME_RESIDENT_DRY_OFFSET,
                      samples, VME_DMAC_TRANSFERT_NO_WAIT);
        vmeLibMemTo16((u32) (uintptr_t) sEnvCaptureAccumulators[1],
                      PSP_AUDIO_VME_BASE_WORD_OFFSET +
                          3 * PSP_AUDIO_VME_LANE_WORDS +
                          PSP_AUDIO_VME_RESIDENT_DRY_OFFSET,
                      samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
        vmeLibMemTo16((u32) (uintptr_t) sEnvCaptureAccumulators[2],
                      PSP_AUDIO_VME_BASE_WORD_OFFSET +
                          2 * PSP_AUDIO_VME_LANE_WORDS +
                          PSP_AUDIO_VME_ENV_WET_OFFSET,
                      samples, VME_DMAC_TRANSFERT_NO_WAIT);
        vmeLibMemTo16((u32) (uintptr_t) sEnvCaptureAccumulators[3],
                      PSP_AUDIO_VME_BASE_WORD_OFFSET +
                          3 * PSP_AUDIO_VME_LANE_WORDS +
                          PSP_AUDIO_VME_ENV_WET_OFFSET,
                      samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
        meLibSync();
        result->accumulatorInTicks += psp_audio_me_bench_elapsed(start);

        for (voice = 0;
             voice < PSP_AUDIO_VME_RESIDENT_TAIL_VOICES; voice++) {
            u32 fixture =
                run * PSP_AUDIO_VME_RESIDENT_TAIL_VOICES + voice;

            start = PspAudioMe_BenchReadCount();
            for (index = 0; index < samples; index++) {
                for (lane = 0; lane < PSP_AUDIO_VME_RESAMPLE_LANES; lane++) {
                    sVmeResampleBatchInputs[lane][index] =
                        psp_audio_me_vme_resident_tail_source(lane, index,
                                                              fixture);
                }
            }
            for (index = 0; index < 16; index++) {
                expectedState[index] =
                    sVmeResampleBatchInputs[0][samples - 16 + index];
            }
            expectedState[4] = (s16) (0x2357 + fixture * 0x1731);
            expectedState[5] = (s16) (-8 - (s32) fixture * 2);
            result->sourcePrepareTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            for (index = 0; index < samples; index++) {
                s32 expected = 0;

                for (lane = 0; lane < PSP_AUDIO_VME_RESAMPLE_LANES; lane++) {
                    s16 coefficient =
                        psp_audio_me_vme_resident_tail_coefficient(lane, index,
                                                                   fixture);

                    sVmeResampleBatchCoefficients[lane][index] = coefficient;
                    expected += ((s32) sVmeResampleBatchInputs[lane][index] *
                                     coefficient +
                                 0x4000) >>
                                15;
                }
                sVmeResampleBatchExpected[index] =
                    psp_audio_me_clamp16(expected);
            }
            result->coefficientPrepareTicks +=
                psp_audio_me_bench_elapsed(start);

            {
                volatile u32* words = (volatile u32*) &resampleBench;

                for (index = 0; index < sizeof(resampleBench) / sizeof(u32);
                     index++) {
                    words[index] = 0;
                }
            }
            psp_audio_me_vme_resample_command(
                samples, &sVmeResampleBatchInputs[0][0],
                &sVmeResampleBatchCoefficients[0][0],
                PSP_AUDIO_VME_RESAMPLE_BATCH_STRIDE,
                PSP_AUDIO_VME_RESAMPLE_COEFF_OFFSET, 0, 0, &resampleBench);
            result->resampleStageTicks += resampleBench.stageTicks;
            result->resampleSetupTicks += resampleBench.updateTicks;
            result->resampleRunTicks += resampleBench.runTicks;

            start = PspAudioMe_BenchReadCount();
            for (index = 0; index < samples; index++) {
                for (lane = 0; lane < 2; lane++) {
                    s32 expected = sVmeResampleBatchExpected[index];
                    s32 actual =
                        (s16) base[lane * PSP_AUDIO_VME_BUFFER_WORDS + index];

                    if (actual != expected) {
                        psp_audio_me_vme_resident_tail_mismatch(
                            result, 1, lane, voice * samples + index, expected,
                            actual);
                    }
                }
            }
            validationTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            for (index = 0; index < 16; index++) {
                actualState[index] = psp_audio_me_vme_resident_tail_source(
                    0, samples - 16 + index, fixture);
            }
            actualState[4] = (s16) (0x2357 + fixture * 0x1731);
            actualState[5] = (s16) (-8 - (s32) fixture * 2);
            result->stateTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            for (index = 0; index < 16; index++) {
                if (actualState[index] != expectedState[index]) {
                    psp_audio_me_vme_resident_tail_mismatch(
                        result, 2, -1, voice * 16 + index, expectedState[index],
                        actualState[index]);
                }
            }
            validationTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            for (index = 0; index < samples; index++) {
                top[PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    psp_audio_me_vme_env_ramp_volume(
                        psp_audio_me_vme_env_ramp_initial(voice, 0),
                        psp_audio_me_vme_env_ramp_rate(voice, 0), index);
                top[2 * PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    psp_audio_me_vme_env_ramp_volume(
                        psp_audio_me_vme_env_ramp_initial(voice, 1),
                        psp_audio_me_vme_env_ramp_rate(voice, 1), index);
                top[3 * PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    psp_audio_me_vme_env_ramp_volume(
                        psp_audio_me_vme_env_ramp_initial(voice, 2),
                        psp_audio_me_vme_env_ramp_rate(voice, 2), index);
            }
            meLibSync();
            result->rampTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            rampParam.count = samples;
            addParam.count = samples;
            dryContext = psp_audio_me_vme_resident_dry_context(&rampParam);
            dryAddContext =
                psp_audio_me_vme_resident_dry_add_context(&addParam);
            wetContext = psp_audio_me_vme_env_ramp_wet_context(&rampParam);
            wetAddContext = psp_audio_me_vme_env_wet_add_context(&addParam);
            result->envSetupTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            vmeLibStart();
            vmeLibLoadCustomContext(dryContext);
            vmeLibFinish();
            meLibSync();
            result->envRunTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            for (index = 0; index < samples; index++) {
                s32 input = sVmeResampleBatchExpected[index];

                for (lane = 0; lane < 2; lane++) {
                    u16 dryVolume = psp_audio_me_vme_env_ramp_volume(
                        psp_audio_me_vme_env_ramp_initial(voice, lane),
                        psp_audio_me_vme_env_ramp_rate(voice, lane), index);
                    s32 expected = (s16) ((input * (s32) dryVolume) >> 16);
                    s32 actual =
                        (s16) base[lane * PSP_AUDIO_VME_BUFFER_WORDS + index];

                    if (actual != expected) {
                        psp_audio_me_vme_resident_tail_mismatch(
                            result, 3, lane, voice * samples + index, expected,
                            actual);
                    }
                }
            }
            validationTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            vmeLibStart();
            vmeLibLoadCustomContext(wetContext);
            vmeLibFinish();
            meLibSync();
            result->envRunTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            for (index = 0; index < samples; index++) {
                s32 input = sVmeResampleBatchExpected[index];
                u16 wetVolume = psp_audio_me_vme_env_ramp_volume(
                    psp_audio_me_vme_env_ramp_initial(voice, 2),
                    psp_audio_me_vme_env_ramp_rate(voice, 2), index);

                for (lane = 0; lane < 2; lane++) {
                    u16 dryVolume = psp_audio_me_vme_env_ramp_volume(
                        psp_audio_me_vme_env_ramp_initial(voice, lane),
                        psp_audio_me_vme_env_ramp_rate(voice, lane), index);
                    s16 dry = (s16) ((input * (s32) dryVolume) >> 16);
                    s32 expected = (s16) ((dry * (s32) wetVolume) >> 16);
                    s32 actual = (s16)
                        base[lane * PSP_AUDIO_VME_BUFFER_WORDS +
                             PSP_AUDIO_VME_ENV_WET_PRODUCT_OFFSET + index];

                    if (actual != expected) {
                        psp_audio_me_vme_resident_tail_mismatch(
                            result, 4, lane + 2, voice * samples + index,
                            expected, actual);
                    }
                }
            }
            validationTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            vmeLibStart();
            vmeLibLoadCustomContext(dryAddContext);
            vmeLibFinish();
            meLibSync();
            result->envRunTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            for (index = 0; index < samples; index++) {
                s32 input = sVmeResampleBatchExpected[index];

                for (lane = 0; lane < 2; lane++) {
                    u16 dryVolume = psp_audio_me_vme_env_ramp_volume(
                        psp_audio_me_vme_env_ramp_initial(voice, lane),
                        psp_audio_me_vme_env_ramp_rate(voice, lane), index);
                    s16 dry = (s16) ((input * (s32) dryVolume) >> 16);
                    s32 expected = psp_audio_me_clamp16(
                        expectedAccumulators[lane][index] + dry);
                    s32 actual =
                        (s16) base[(lane + 2) * PSP_AUDIO_VME_BUFFER_WORDS +
                                   PSP_AUDIO_VME_RESIDENT_DRY_OFFSET + index];

                    expectedAccumulators[lane][index] = expected;

                    if (actual != expected) {
                        psp_audio_me_vme_resident_tail_mismatch(
                            result, 5, lane, voice * samples + index, expected,
                            actual);
                    }
                }
            }
            validationTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            vmeLibStart();
            vmeLibLoadCustomContext(wetAddContext);
            vmeLibFinish();
            meLibSync();
            result->envRunTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            for (index = 0; index < samples; index++) {
                s32 input = sVmeResampleBatchExpected[index];
                u16 wetVolume = psp_audio_me_vme_env_ramp_volume(
                    psp_audio_me_vme_env_ramp_initial(voice, 2),
                    psp_audio_me_vme_env_ramp_rate(voice, 2), index);

                for (lane = 0; lane < 2; lane++) {
                    u16 dryVolume = psp_audio_me_vme_env_ramp_volume(
                        psp_audio_me_vme_env_ramp_initial(voice, lane),
                        psp_audio_me_vme_env_ramp_rate(voice, lane), index);
                    s16 dry = (s16) ((input * (s32) dryVolume) >> 16);
                    s16 wet = (s16) ((dry * (s32) wetVolume) >> 16);
                    s32 expected = psp_audio_me_clamp16(
                        expectedAccumulators[lane + 2][index] + wet);
                    s32 actual =
                        (s16) base[(lane + 2) * PSP_AUDIO_VME_BUFFER_WORDS +
                                   PSP_AUDIO_VME_ENV_WET_OFFSET + index];

                    expectedAccumulators[lane + 2][index] = expected;

                    if (actual != expected) {
                        psp_audio_me_vme_resident_tail_mismatch(
                            result, 6, lane + 2, voice * samples + index,
                            expected, actual);
                    }
                }
            }
            validationTicks += psp_audio_me_bench_elapsed(start);
        }

        start = PspAudioMe_BenchReadCount();
        meCoreDcacheWritebackInvalidateRange(sVmeEnvRampOutput,
                                             sizeof(sVmeEnvRampOutput));
        vmeLibMemFrom16((u32) (uintptr_t) sVmeEnvRampOutput[0],
                        PSP_AUDIO_VME_BASE_WORD_OFFSET +
                            2 * PSP_AUDIO_VME_LANE_WORDS +
                            PSP_AUDIO_VME_RESIDENT_DRY_OFFSET,
                        samples, VME_DMAC_TRANSFERT_NO_WAIT);
        vmeLibMemFrom16((u32) (uintptr_t) sVmeEnvRampOutput[1],
                        PSP_AUDIO_VME_BASE_WORD_OFFSET +
                            3 * PSP_AUDIO_VME_LANE_WORDS +
                            PSP_AUDIO_VME_RESIDENT_DRY_OFFSET,
                        samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
        vmeLibMemFrom16((u32) (uintptr_t) sVmeEnvRampOutput[2],
                        PSP_AUDIO_VME_BASE_WORD_OFFSET +
                            2 * PSP_AUDIO_VME_LANE_WORDS +
                            PSP_AUDIO_VME_ENV_WET_OFFSET,
                        samples, VME_DMAC_TRANSFERT_NO_WAIT);
        vmeLibMemFrom16((u32) (uintptr_t) sVmeEnvRampOutput[3],
                        PSP_AUDIO_VME_BASE_WORD_OFFSET +
                            3 * PSP_AUDIO_VME_LANE_WORDS +
                            PSP_AUDIO_VME_ENV_WET_OFFSET,
                        samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
        meCoreDcacheInvalidateRange(sVmeEnvRampOutput,
                                    sizeof(sVmeEnvRampOutput));
        meLibSync();
        result->accumulatorOutTicks += psp_audio_me_bench_elapsed(start);

        start = PspAudioMe_BenchReadCount();
        vmeLibWipe();
        meLibSync();
        result->resetTicks += psp_audio_me_bench_elapsed(start);
        {
            u32 elapsed = psp_audio_me_bench_elapsed(totalStart);

            result->counterTicks += elapsed;
            result->totalTicks +=
                elapsed > validationTicks ? elapsed - validationTicks : 0;
        }

        start = PspAudioMe_BenchReadCount();
        for (index = 0; index < samples; index++) {
            for (lane = 0; lane < 4; lane++) {
                s32 expected = expectedAccumulators[lane][index];
                s32 actual = sVmeEnvRampOutput[lane][index];

                if (actual != expected) {
                    psp_audio_me_vme_resident_tail_mismatch(
                        result, 7, lane, index, expected, actual);
                }
                if (scalarAccumulators[lane][index] != expected) {
                    result->scalarMismatches++;
                }
            }
        }
        validationTicks += psp_audio_me_bench_elapsed(start);
        result->validateTicks += validationTicks;
        sVmeBenchReadOverhead = benchReadOverhead;
        result->calls++;
    }
}

__attribute__((noinline))
static PSP_VME_ONLY int psp_audio_me_vme_env_ramp_proof(void) {
    const u32 samples = 176;
    s16 local[9][192] __attribute__((aligned(64)));
    volatile PspAudioVmeEnvRampResult* result =
        PSP_AUDIO_VME_ENV_RAMP_STATS;
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    PspAudioVmeEnvRampContextParam rampParam;
    PspAudioVmeEnvContextParam addParam;
    void* dryContext;
    void* wetContext;
    void* addContext;
    u32 run;
    u32 voice;
    u32 index;

    rampParam.count = samples;
    addParam.count = samples;
    dryContext = psp_audio_me_vme_env_ramp_dry_context(&rampParam);
    wetContext = psp_audio_me_vme_env_ramp_wet_context(&rampParam);
    addContext = psp_audio_me_vme_env_wet_add_context(&addParam);
    result->voices = PSP_AUDIO_VME_ENV_RAMP_VOICES;
    result->samples = samples;

    for (run = 0; run < PSP_AUDIO_VME_ENV_BENCH_REPEATS; run++) {
        u32 start;

        vmeLibWipe();
        start = PspAudioMe_BenchReadCount();
        for (index = 0; index < samples; index++) {
            local[0][index] =
                psp_audio_me_vme_env_ramp_input(0, index, run);
            local[1][index] =
                psp_audio_me_vme_env_dry_accumulator(0, index, run);
            local[2][index] =
                psp_audio_me_vme_env_dry_accumulator(1, index, run);
            local[3][index] =
                psp_audio_me_vme_env_wet_accumulator(0, index, run);
            local[4][index] =
                psp_audio_me_vme_env_wet_accumulator(1, index, run);
        }
        result->prepareTicks += psp_audio_me_bench_elapsed(start);

        start = PspAudioMe_BenchReadCount();
        meCoreDcacheWritebackRange(local, 5 * 192 * sizeof(s16));
        vmeLibMemTo16(
            (u32) (uintptr_t) local[1],
            PSP_AUDIO_VME_BASE_WORD_OFFSET +
                2 * PSP_AUDIO_VME_LANE_WORDS,
            samples, VME_DMAC_TRANSFERT_NO_WAIT);
        vmeLibMemTo16(
            (u32) (uintptr_t) local[2],
            PSP_AUDIO_VME_BASE_WORD_OFFSET +
                3 * PSP_AUDIO_VME_LANE_WORDS,
            samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
        vmeLibMemTo16(
            (u32) (uintptr_t) local[3],
            PSP_AUDIO_VME_BASE_WORD_OFFSET +
                2 * PSP_AUDIO_VME_LANE_WORDS +
                PSP_AUDIO_VME_ENV_WET_OFFSET,
            samples, VME_DMAC_TRANSFERT_NO_WAIT);
        vmeLibMemTo16(
            (u32) (uintptr_t) local[4],
            PSP_AUDIO_VME_BASE_WORD_OFFSET +
                3 * PSP_AUDIO_VME_LANE_WORDS +
                PSP_AUDIO_VME_ENV_WET_OFFSET,
            samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
        meLibSync();
        result->accumulatorInTicks += psp_audio_me_bench_elapsed(start);

        for (voice = 0; voice < PSP_AUDIO_VME_ENV_RAMP_VOICES; voice++) {
            if (voice != 0) {
                start = PspAudioMe_BenchReadCount();
                for (index = 0; index < samples; index++) {
                    local[0][index] =
                        psp_audio_me_vme_env_ramp_input(voice, index, run);
                }
                result->prepareTicks +=
                    psp_audio_me_bench_elapsed(start);
                meCoreDcacheWritebackRange(
                    local[0], 192 * sizeof(s16));
            }

            start = PspAudioMe_BenchReadCount();
            vmeLibMemTo16(
                (u32) (uintptr_t) local[0],
                PSP_AUDIO_VME_TOP_WORD_OFFSET,
                samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
            meLibSync();
            result->inputTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            for (index = 0; index < samples; index++) {
                top[PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    psp_audio_me_vme_env_ramp_volume(
                        psp_audio_me_vme_env_ramp_initial(voice, 0),
                        psp_audio_me_vme_env_ramp_rate(voice, 0), index);
                top[2 * PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    psp_audio_me_vme_env_ramp_volume(
                        psp_audio_me_vme_env_ramp_initial(voice, 1),
                        psp_audio_me_vme_env_ramp_rate(voice, 1), index);
                top[3 * PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    psp_audio_me_vme_env_ramp_volume(
                        psp_audio_me_vme_env_ramp_initial(voice, 2),
                        psp_audio_me_vme_env_ramp_rate(voice, 2), index);
            }
            meLibSync();
            result->rampTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            vmeLibStart();
            vmeLibLoadCustomContext(dryContext);
            vmeLibFinish();
            vmeLibStart();
            vmeLibLoadCustomContext(wetContext);
            vmeLibFinish();
            vmeLibStart();
            vmeLibLoadCustomContext(addContext);
            vmeLibFinish();
            meLibSync();
            result->runTicks += psp_audio_me_bench_elapsed(start);
        }

        start = PspAudioMe_BenchReadCount();
        meCoreDcacheWritebackInvalidateRange(
            &local[5][0], 4 * 192 * sizeof(s16));
        vmeLibMemFrom16(
            (u32) (uintptr_t) local[5],
            PSP_AUDIO_VME_BASE_WORD_OFFSET +
                2 * PSP_AUDIO_VME_LANE_WORDS,
            samples, VME_DMAC_TRANSFERT_NO_WAIT);
        vmeLibMemFrom16(
            (u32) (uintptr_t) local[6],
            PSP_AUDIO_VME_BASE_WORD_OFFSET +
                3 * PSP_AUDIO_VME_LANE_WORDS,
            samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
        vmeLibMemFrom16(
            (u32) (uintptr_t) local[7],
            PSP_AUDIO_VME_BASE_WORD_OFFSET +
                2 * PSP_AUDIO_VME_LANE_WORDS +
                PSP_AUDIO_VME_ENV_WET_OFFSET,
            samples, VME_DMAC_TRANSFERT_NO_WAIT);
        vmeLibMemFrom16(
            (u32) (uintptr_t) local[8],
            PSP_AUDIO_VME_BASE_WORD_OFFSET +
                3 * PSP_AUDIO_VME_LANE_WORDS +
                PSP_AUDIO_VME_ENV_WET_OFFSET,
            samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
        meCoreDcacheInvalidateRange(
            &local[5][0], 4 * 192 * sizeof(s16));
        meLibSync();
        result->outputTicks += psp_audio_me_bench_elapsed(start);

        start = PspAudioMe_BenchReadCount();
        for (index = 0; index < samples; index++) {
            u32 lane;

            for (lane = 0; lane < 4; lane++) {
                sVmeEnvRampOutput[lane][index] =
                    local[5 + lane][index];
            }
        }
        meCoreDcacheWritebackRange(
            sVmeEnvRampOutput, sizeof(sVmeEnvRampOutput));
        result->materializeTicks += psp_audio_me_bench_elapsed(start);

        start = PspAudioMe_BenchReadCount();
        for (index = 0; index < samples; index++) {
            s32 expected[4];
            u32 lane;

            expected[0] = psp_audio_me_vme_env_dry_accumulator(
                0, index, run);
            expected[1] = psp_audio_me_vme_env_dry_accumulator(
                1, index, run);
            expected[2] = psp_audio_me_vme_env_wet_accumulator(
                0, index, run);
            expected[3] = psp_audio_me_vme_env_wet_accumulator(
                1, index, run);
            for (voice = 0;
                 voice < PSP_AUDIO_VME_ENV_RAMP_VOICES;
                 voice++) {
                s32 input = psp_audio_me_vme_env_ramp_input(
                    voice, index, run);
                s16 dry[2];
                s16 wet[2];

                for (lane = 0; lane < 2; lane++) {
                    u16 volume = psp_audio_me_vme_env_ramp_volume(
                        psp_audio_me_vme_env_ramp_initial(voice, lane),
                        psp_audio_me_vme_env_ramp_rate(voice, lane), index);

                    dry[lane] = (s16) ((input * (s32) volume) >> 16);
                    wet[lane] = (s16) ((dry[lane] * (s32)
                        psp_audio_me_vme_env_ramp_volume(
                            psp_audio_me_vme_env_ramp_initial(voice, 2),
                            psp_audio_me_vme_env_ramp_rate(voice, 2),
                            index)) >> 16);
                    expected[lane] = psp_audio_me_clamp16(
                        expected[lane] + dry[lane]);
                    expected[lane + 2] = psp_audio_me_clamp16(
                        expected[lane + 2] + wet[lane]);
                }
            }
            for (lane = 0; lane < 4; lane++) {
                s32 actual = sVmeEnvRampOutput[lane][index];

                if (actual != expected[lane]) {
                    psp_audio_me_vme_env_ramp_mismatch(
                        result, 1, lane, index, expected[lane], actual);
                }
            }
        }
        result->validateTicks += psp_audio_me_bench_elapsed(start);
        result->calls++;
        if (result->mismatches != 0) {
            vmeLibWipe();
            meLibSync();
            return -1;
        }
    }
    vmeLibWipe();
    meLibSync();
    return 0;
}

static PSP_VME_ONLY int psp_audio_me_mixer_state_isolation_proof(void) {
    volatile PspAudioVmeEnvRunResult* result = PSP_AUDIO_VME_ENV_RUN_STATS;
    const u8* authoritative = PspAudioMixer_GetStateAddress();
    Acmd command;
    u32 size = PspAudioMixer_GetStateSize();
    u32 changed = 0;
    u32 index;
    s32 executeResult;

    if (size > sizeof(sMixerStateClone)) {
        result->isolationMismatches++;
        return -1;
    }
    for (index = 0; index < size; index++) {
        sMixerStateBaseline[index] = authoritative[index];
        sMixerStateClone[index] = authoritative[index];
    }
    command.words.w0 = (A_SETBUFF << 24) | 0x0650;
    command.words.w1 = (0x0710 << 16) | 0x0080;
    executeResult = PspAudioMixer_ExecuteCommandListState(
        sMixerStateClone, &command, 1);
    for (index = 0; index < size; index++) {
        if (authoritative[index] != sMixerStateBaseline[index]) {
            result->isolationMismatches++;
            return -1;
        }
        if (sMixerStateClone[index] != sMixerStateBaseline[index]) {
            changed = 1;
        }
    }
    result->isolationRuns++;
    if ((executeResult != 0) || !changed) {
        result->isolationMismatches++;
        return -1;
    }
    return 0;
}

__attribute__((noinline))
static PSP_VME_ONLY int psp_audio_me_vme_env_boundary_bench(void) {
    PspAudioVmeEnvContextParam param;
    s16 local[9][192] __attribute__((aligned(64)));
    volatile PspAudioVmeEnvBoundaryBenchResult* result =
        PSP_AUDIO_VME_ENV_BOUNDARY_BENCH_STATS;
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile s32* base = (volatile s32*) VME_BASE_BUFFERS;
    void* multiplyContext;
    void* addContext;
    u32 run;
    u32 index;

    param.count = 192;
    multiplyContext = psp_audio_me_vme_env_multiply_context(&param);
    addContext = psp_audio_me_vme_env_add_context(&param);
    result->samples = 192;
    for (run = 0; run < PSP_AUDIO_VME_ENV_BENCH_REPEATS; run++) {
        u16 volLeft = 0x7000;
        u16 volRight = 0x5000;
        u16 volWet = 0x3000;
        u32 start = PspAudioMe_BenchReadCount();

        for (index = 0; index < 192; index++) {
            if ((index != 0) && ((index & 7) == 0)) {
                volLeft += 0x0111;
                volRight += (u16) -0x00b3;
                volWet += 0x0057;
            }
            local[0][index] = (s16) ((index * 1973) & 0xffff);
            local[1][index] = (s16) ((index * 3181 + 0x7211) & 0xffff);
            local[2][index] = (s16) ((index * 2377 + 0x1943) & 0xffff);
            local[3][index] = (s16) ((index * 1877 + 0x6d31) & 0xffff);
            local[4][index] = (s16) ((index * 1559 + 0x29b7) & 0xffff);
        }
        result->prepareTicks += psp_audio_me_bench_elapsed(start);

        start = PspAudioMe_BenchReadCount();
        meCoreDcacheWritebackRange(local, 5 * 192 * sizeof(s16));
        vmeLibMemTo16(
            (u32) (uintptr_t) local[0], PSP_AUDIO_VME_TOP_WORD_OFFSET,
            192, VME_DMAC_TRANSFERT_WAIT_FINISH);
        vmeLibMemTo16(
            (u32) (uintptr_t) local[1], PSP_AUDIO_VME_BASE_WORD_OFFSET,
            192, VME_DMAC_TRANSFERT_NO_WAIT);
        vmeLibMemTo16(
            (u32) (uintptr_t) local[2],
            PSP_AUDIO_VME_BASE_WORD_OFFSET + PSP_AUDIO_VME_LANE_WORDS,
            192, VME_DMAC_TRANSFERT_WAIT_FINISH);
        vmeLibMemTo16(
            (u32) (uintptr_t) local[3],
            PSP_AUDIO_VME_BASE_WORD_OFFSET + 2 * PSP_AUDIO_VME_LANE_WORDS,
            192, VME_DMAC_TRANSFERT_NO_WAIT);
        vmeLibMemTo16(
            (u32) (uintptr_t) local[4],
            PSP_AUDIO_VME_BASE_WORD_OFFSET + 3 * PSP_AUDIO_VME_LANE_WORDS,
            192, VME_DMAC_TRANSFERT_WAIT_FINISH);
        meLibSync();
        result->transferInTicks += psp_audio_me_bench_elapsed(start);
        for (index = 0; index < 192; index++) {
            u32 output;

            if (top[index] != local[0][index]) {
                psp_audio_me_vme_boundary_mismatch(
                    result, -1, index, local[0][index], top[index]);
            }
            for (output = 0; output < 4; output++) {
                s32 actual =
                    base[output * PSP_AUDIO_VME_BUFFER_WORDS + index];

                if (actual != local[output + 1][index]) {
                    psp_audio_me_vme_boundary_mismatch(
                        result, -2 - output, index,
                        local[output + 1][index], actual);
                }
            }
        }

        volLeft = 0x7000;
        volRight = 0x5000;
        volWet = 0x3000;
        for (index = 0; index < 192; index++) {
            s32 input;
            s16 left;
            s16 right;

            if ((index != 0) && ((index & 7) == 0)) {
                volLeft += 0x0111;
                volRight += (u16) -0x00b3;
                volWet += 0x0057;
            }
            input = local[0][index];
            left = (s16) ((input * (s32) volLeft) >> 16);
            right = (s16) ((input * (s32) volRight) >> 16);
            top[index] = input;
            top[PSP_AUDIO_VME_BUFFER_WORDS + index] = input;
            top[2 * PSP_AUDIO_VME_BUFFER_WORDS + index] = left;
            top[3 * PSP_AUDIO_VME_BUFFER_WORDS + index] = right;
            base[index] = volLeft;
            base[PSP_AUDIO_VME_BUFFER_WORDS + index] = volRight;
            base[2 * PSP_AUDIO_VME_BUFFER_WORDS + index] = volWet;
            base[3 * PSP_AUDIO_VME_BUFFER_WORDS + index] = volWet;
        }
        meLibSync();

        start = PspAudioMe_BenchReadCount();
        vmeLibStart();
        vmeLibLoadCustomContext(multiplyContext);
        result->setupTicks += psp_audio_me_bench_elapsed(start);
        start = PspAudioMe_BenchReadCount();
        vmeLibFinish();
        meLibSync();
        result->runTicks += psp_audio_me_bench_elapsed(start);

        volLeft = 0x7000;
        volRight = 0x5000;
        volWet = 0x3000;
        for (index = 0; index < 192; index++) {
            s32 input;
            s16 left;
            s16 right;
            s16 wetLeft;
            s16 wetRight;

            if ((index != 0) && ((index & 7) == 0)) {
                volLeft += 0x0111;
                volRight += (u16) -0x00b3;
                volWet += 0x0057;
            }
            input = local[0][index];
            left = (s16) ((input * (s32) volLeft) >> 16);
            right = (s16) ((input * (s32) volRight) >> 16);
            wetLeft = (s16) (((s32) left * volWet) >> 16);
            wetRight = (s16) (((s32) right * volWet) >> 16);
            top[index] = wetLeft;
            top[PSP_AUDIO_VME_BUFFER_WORDS + index] = wetRight;
            top[2 * PSP_AUDIO_VME_BUFFER_WORDS + index] = left;
            top[3 * PSP_AUDIO_VME_BUFFER_WORDS + index] = right;
            base[index] = local[1][index];
            base[PSP_AUDIO_VME_BUFFER_WORDS + index] = local[2][index];
            base[2 * PSP_AUDIO_VME_BUFFER_WORDS + index] = local[3][index];
            base[3 * PSP_AUDIO_VME_BUFFER_WORDS + index] = local[4][index];
        }
        meLibSync();

        start = PspAudioMe_BenchReadCount();
        vmeLibStart();
        vmeLibLoadCustomContext(addContext);
        result->setupTicks += psp_audio_me_bench_elapsed(start);
        start = PspAudioMe_BenchReadCount();
        vmeLibFinish();
        meLibSync();
        result->runTicks += psp_audio_me_bench_elapsed(start);

        start = PspAudioMe_BenchReadCount();
        meCoreDcacheWritebackInvalidateRange(
            &local[5][0], 4 * 192 * sizeof(s16));
        vmeLibMemFrom16(
            (u32) (uintptr_t) local[5], PSP_AUDIO_VME_BASE_WORD_OFFSET,
            192, VME_DMAC_TRANSFERT_NO_WAIT);
        vmeLibMemFrom16(
            (u32) (uintptr_t) local[6],
            PSP_AUDIO_VME_BASE_WORD_OFFSET + PSP_AUDIO_VME_LANE_WORDS,
            192, VME_DMAC_TRANSFERT_WAIT_FINISH);
        vmeLibMemFrom16(
            (u32) (uintptr_t) local[7],
            PSP_AUDIO_VME_BASE_WORD_OFFSET + 2 * PSP_AUDIO_VME_LANE_WORDS,
            192, VME_DMAC_TRANSFERT_NO_WAIT);
        vmeLibMemFrom16(
            (u32) (uintptr_t) local[8],
            PSP_AUDIO_VME_BASE_WORD_OFFSET + 3 * PSP_AUDIO_VME_LANE_WORDS,
            192, VME_DMAC_TRANSFERT_WAIT_FINISH);
        meCoreDcacheInvalidateRange(&local[5][0], 4 * 192 * sizeof(s16));
        meLibSync();
        result->transferOutTicks += psp_audio_me_bench_elapsed(start);

        start = PspAudioMe_BenchReadCount();
        for (index = 0; index < 192; index++) {
            u32 output;

            for (output = 0; output < 4; output++) {
                sVmeEnvBoundaryOutput[output][index] =
                    local[5 + output][index];
            }
        }
        meCoreDcacheWritebackRange(
            sVmeEnvBoundaryOutput, sizeof(sVmeEnvBoundaryOutput));
        result->materializeTicks += psp_audio_me_bench_elapsed(start);

        volLeft = 0x7000;
        volRight = 0x5000;
        volWet = 0x3000;
        for (index = 0; index < 192; index++) {
            s32 input;
            s16 left;
            s16 right;
            s16 expected[4];
            u32 output;

            if ((index != 0) && ((index & 7) == 0)) {
                volLeft += 0x0111;
                volRight += (u16) -0x00b3;
                volWet += 0x0057;
            }
            input = local[0][index];
            left = (s16) ((input * (s32) volLeft) >> 16);
            right = (s16) ((input * (s32) volRight) >> 16);
            expected[0] = psp_audio_me_clamp16(
                local[1][index] +
                (s16) (((s32) left * volWet) >> 16));
            expected[1] = psp_audio_me_clamp16(
                local[2][index] +
                (s16) (((s32) right * volWet) >> 16));
            expected[2] = psp_audio_me_clamp16(local[3][index] + left);
            expected[3] = psp_audio_me_clamp16(local[4][index] + right);
            for (output = 0; output < 4; output++) {
                s32 actual = sVmeEnvBoundaryOutput[output][index];

                if (actual != expected[output]) {
                    psp_audio_me_vme_boundary_mismatch(
                        result, output, index, expected[output], actual);
                }
            }
        }
        result->calls++;
        if (result->mismatches != 0) {
            vmeLibWipe();
            meLibSync();
            return -1;
        }
    }
    vmeLibWipe();
    meLibSync();
    return 0;
}

static PSP_VME_ONLY int psp_audio_me_vme_env_bench(void) {
    static const u32 sCases[PSP_AUDIO_VME_ENV_BENCH_CASES] = {
        192, 384, 768, 1536, 2048,
    };
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile s32* base = (volatile s32*) VME_BASE_BUFFERS;
    u32 caseIndex;

    for (caseIndex = 0; caseIndex < PSP_AUDIO_VME_ENV_BENCH_CASES;
         caseIndex++) {
        volatile PspAudioVmeEnvBenchResult* result =
            &PSP_AUDIO_VME_ENV_BENCH_STATS[caseIndex];
        PspAudioVmeEnvContextParam param;
        u32 count = sCases[caseIndex];
        u32 index;
        u32 run;
        u16 volLeft = 0x7000;
        u16 volRight = 0x5000;
        u16 volWet = 0x3000;

        result->samples = count;
        param.count = count;
        for (index = 0; index < count; index++) {
            PspAudioVmeEnvSample* sample = &sVmeEnvSamples[index];

            if ((index != 0) && ((index & 7) == 0)) {
                volLeft += 0x0111;
                volRight += (u16) -0x00b3;
                volWet += 0x0057;
            }
            sample->input =
                (s16) ((index * 1973 + caseIndex * 7919) & 0xffff);
            sample->volLeft = volLeft;
            sample->volRight = volRight;
            sample->volWet = volWet;
            sample->accumulator[0] =
                (s16) ((index * 3181 + 0x7211) & 0xffff);
            sample->accumulator[1] =
                (s16) ((index * 2377 + 0x1943) & 0xffff);
            sample->accumulator[2] =
                (s16) ((index * 1877 + 0x6d31) & 0xffff);
            sample->accumulator[3] =
                (s16) ((index * 1559 + 0x29b7) & 0xffff);
        }

        for (run = 0; run < PSP_AUDIO_VME_ENV_BENCH_REPEATS; run++) {
            void* multiplyContext;
            void* addContext;
            u32 start;

            volLeft = 0x7000;
            volRight = 0x5000;
            volWet = 0x3000;
            start = PspAudioMe_BenchReadCount();
            for (index = 0; index < count; index++) {
                PspAudioVmeEnvSample* sample = &sVmeEnvSamples[index];
                s32 input;
                s16 left;
                s16 right;
                s16 wetLeft;
                s16 wetRight;

                if ((index != 0) && ((index & 7) == 0)) {
                    volLeft += 0x0111;
                    volRight += (u16) -0x00b3;
                    volWet += 0x0057;
                }
                input = sample->input;
                left = (s16) ((input * (s32) volLeft) >> 16);
                right = (s16) ((input * (s32) volRight) >> 16);
                wetLeft = (s16) (((s32) left * volWet) >> 16);
                wetRight = (s16) (((s32) right * volWet) >> 16);
                sample->expected[0] = psp_audio_me_clamp16(
                    sample->accumulator[0] + wetLeft);
                sample->expected[1] = psp_audio_me_clamp16(
                    sample->accumulator[1] + wetRight);
                sample->expected[2] = psp_audio_me_clamp16(
                    sample->accumulator[2] + left);
                sample->expected[3] = psp_audio_me_clamp16(
                    sample->accumulator[3] + right);
            }
            result->scalarTicks += psp_audio_me_bench_elapsed(start);

            vmeLibWipe();
            for (index = 0; index < count; index++) {
                PspAudioVmeEnvSample* sample = &sVmeEnvSamples[index];
                s32 left = (s16) (((s32) sample->input *
                    (s32) sample->volLeft) >> 16);
                s32 right = (s16) (((s32) sample->input *
                    (s32) sample->volRight) >> 16);

                top[index] = sample->input;
                top[PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    sample->input;
                top[2 * PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    left;
                top[3 * PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    right;
                base[index] = sample->volLeft;
                base[PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    sample->volRight;
                base[2 * PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    sample->volWet;
                base[3 * PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    sample->volWet;
            }
            meLibSync();
            multiplyContext =
                psp_audio_me_vme_env_multiply_context(&param);
            addContext = psp_audio_me_vme_env_add_context(&param);

            start = PspAudioMe_BenchReadCount();
            vmeLibStart();
            vmeLibLoadCustomContext(multiplyContext);
            vmeLibFinish();
            meLibSync();
            result->vmeTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            for (index = 0; index < count; index++) {
                PspAudioVmeEnvSample* sample = &sVmeEnvSamples[index];
                s32 left = (s16) (((s32) sample->input *
                    (s32) sample->volLeft) >> 16);
                s32 right = (s16) (((s32) sample->input *
                    (s32) sample->volRight) >> 16);
                s32 expected[4];
                u32 output;

                expected[0] = left;
                expected[1] = right;
                expected[2] = (s16) ((left * sample->volWet) >> 16);
                expected[3] = (s16) ((right * sample->volWet) >> 16);
                for (output = 0; output < 4; output++) {
                    s32 actual =
                        base[output * PSP_AUDIO_VME_BUFFER_WORDS + index];

                    if (actual != expected[output]) {
                        if (result->multiplyMismatches == 0) {
                            result->multiplyFirstMismatch =
                                output * PSP_AUDIO_VME_ENV_MAX_SAMPLES +
                                index;
                            result->multiplyExpected = expected[output];
                            result->multiplyActual = actual;
                        }
                        result->multiplyMismatches++;
                    }
                }
            }
            result->validateTicks += psp_audio_me_bench_elapsed(start);

            vmeLibWipe();
            for (index = 0; index < count; index++) {
                PspAudioVmeEnvSample* sample = &sVmeEnvSamples[index];
                s32 left = (s16) (((s32) sample->input *
                    (s32) sample->volLeft) >> 16);
                s32 right = (s16) (((s32) sample->input *
                    (s32) sample->volRight) >> 16);
                s32 wetLeft = (s16) ((left * sample->volWet) >> 16);
                s32 wetRight = (s16) ((right * sample->volWet) >> 16);

                top[index] = wetLeft;
                top[PSP_AUDIO_VME_BUFFER_WORDS + index] = wetRight;
                top[2 * PSP_AUDIO_VME_BUFFER_WORDS + index] = left;
                top[3 * PSP_AUDIO_VME_BUFFER_WORDS + index] = right;
                base[index] = sample->accumulator[0];
                base[PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    sample->accumulator[1];
                base[2 * PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    sample->accumulator[2];
                base[3 * PSP_AUDIO_VME_BUFFER_WORDS + index] =
                    sample->accumulator[3];
            }
            meLibSync();

            start = PspAudioMe_BenchReadCount();
            vmeLibStart();
            vmeLibLoadCustomContext(addContext);
            vmeLibFinish();
            meLibSync();
            result->vmeTicks += psp_audio_me_bench_elapsed(start);

            start = PspAudioMe_BenchReadCount();
            for (index = 0; index < count; index++) {
                u32 output;

                for (output = 0; output < 4; output++) {
                    s32 actual =
                        base[output * PSP_AUDIO_VME_BUFFER_WORDS + index];
                    s32 expected =
                        sVmeEnvSamples[index].expected[output];

                    if (actual != expected) {
                        if (result->mismatches == 0) {
                            result->firstMismatch =
                                output * PSP_AUDIO_VME_ENV_MAX_SAMPLES +
                                index;
                            result->expected = expected;
                            result->actual = actual;
                        }
                        result->mismatches++;
                    }
                }
            }
            result->bestOffset = 0;
            result->offsetMismatches = 0xffffffff;
            {
                s32 offset;

                for (offset = -4; offset <= 4; offset++) {
                    u32 offsetMismatches = 0;
                    u32 output;

                    for (output = 0; output < 4; output++) {
                        for (index = 0; index < count; index++) {
                            s32 expectedIndex = (s32) index + offset;

                            if ((expectedIndex >= 0) &&
                                (expectedIndex < (s32) count) &&
                                (base[output * PSP_AUDIO_VME_BUFFER_WORDS +
                                      index] !=
                                 sVmeEnvSamples[expectedIndex]
                                     .expected[output])) {
                                offsetMismatches++;
                            }
                        }
                    }
                    if (offsetMismatches < result->offsetMismatches) {
                        result->bestOffset = offset;
                        result->offsetMismatches = offsetMismatches;
                    }
                }
            }
            result->validateTicks += psp_audio_me_bench_elapsed(start);
            result->calls++;
            if ((result->multiplyMismatches != 0) ||
                (result->mismatches != 0)) {
                return -1;
            }
        }
    }
    vmeLibWipe();
    meLibSync();
    return 0;
}
#endif

int PspAudioMe_ValidateVmeResample(u32 count, const s16* inputs,
                                   const s16* coefficients,
                                   const s16* output,
                                   const s16* expectedState,
                                   const s16* actualState,
                                   u32 prepareTicks, u32 scalarTicks) {
    volatile s32* vmeOutput = (volatile s32*) VME_BASE_BUFFERS;
#if PSP_AUDIO_VME_BENCH
    volatile PspAudioVmeResampleBenchResult* bench =
        PSP_AUDIO_VME_RESAMPLE_BENCH_STATS;
    u32 start;
#else
    (void) prepareTicks;
    (void) scalarTicks;
#endif
    u32 index;

#if PSP_AUDIO_VME_BENCH
    if (sVmeLiveOwner == PSP_AUDIO_VME_SCRATCH_ENV_CAPTURE) {
        PSP_AUDIO_VME_ENV_RUN_STATS->validatorDeclined++;
        return 0;
    }
#endif
    if (sVmeState != PSP_AUDIO_VME_READY) {
        return 0;
    }
    if ((count == 0) || (count > PSP_AUDIO_VME_RESAMPLE_MAX_SAMPLES) ||
        (inputs == NULL) || (coefficients == NULL) || (output == NULL) ||
        (expectedState == NULL) || (actualState == NULL)) {
        sVmeResampleSkipped++;
        return 0;
    }

    psp_audio_me_vme_resample_command(
        count, inputs, coefficients, PSP_AUDIO_VME_RESAMPLE_MAX_SAMPLES,
        PSP_AUDIO_VME_RESAMPLE_COEFF_OFFSET, 1, 0,
#if PSP_AUDIO_VME_BENCH
        PSP_AUDIO_VME_RESAMPLE_BENCH_STATS
#else
        NULL
#endif
    );
#if PSP_AUDIO_VME_BENCH
    start = PspAudioMe_BenchReadCount();
#endif
    for (index = 0; index < count; index++) {
        sVmeResampleOutput[index] = (s16) vmeOutput[index];
    }
#if PSP_AUDIO_VME_BENCH
    bench->readbackTicks += psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
#endif
    sVmeResampleCommands++;
    sVmeResampleProducts += count * PSP_AUDIO_VME_RESAMPLE_LANES;
    for (index = 0; index < count; index++) {
        s32 product0 =
            ((s32) inputs[index] * coefficients[index] + 0x4000) >> 15;
        s32 product1 =
            ((s32) inputs[PSP_AUDIO_VME_RESAMPLE_MAX_SAMPLES + index] *
                 coefficients[PSP_AUDIO_VME_RESAMPLE_MAX_SAMPLES + index] +
             0x4000) >> 15;
        s32 product2 =
            ((s32) inputs[2 * PSP_AUDIO_VME_RESAMPLE_MAX_SAMPLES + index] *
                 coefficients[2 * PSP_AUDIO_VME_RESAMPLE_MAX_SAMPLES + index] +
             0x4000) >> 15;
        s32 product3 =
            ((s32) inputs[3 * PSP_AUDIO_VME_RESAMPLE_MAX_SAMPLES + index] *
                 coefficients[3 * PSP_AUDIO_VME_RESAMPLE_MAX_SAMPLES + index] +
             0x4000) >> 15;
        s32 pair01 = product0 + product1;
        s32 pair23 = product2 + product3;
        s32 actual = sVmeResampleOutput[index];

        sVmeResampleOutputs++;
        if ((sVmeResamplePair01[index] != pair01) ||
            (sVmeResamplePair23[index] != pair23)) {
            if (sVmeResamplePairMismatches == 0) {
                sVmeResampleFirstPairIndex = index;
                sVmeResamplePair01Expected = (u32) pair01;
                sVmeResamplePair01Actual =
                    (u32) sVmeResamplePair01[index];
                sVmeResamplePair23Expected = (u32) pair23;
                sVmeResamplePair23Actual =
                    (u32) sVmeResamplePair23[index];
            }
            sVmeResamplePairMismatches++;
        }
        if (actual != output[index]) {
            if (sVmeResampleOutputMismatches == 0) {
                sVmeResampleFirstOutputIndex = index;
                sVmeResampleOutputExpected = (u32) (s32) output[index];
                sVmeResampleOutputActual = (u32) actual;
            }
            sVmeResampleOutputMismatches++;
        }
    }
    for (index = 0; index < 16; index++) {
        if (actualState[index] != expectedState[index]) {
            if (sVmeResampleStateMismatches == 0) {
                sVmeResampleFirstStateIndex = index;
                sVmeResampleStateExpected =
                    (u32) (s32) expectedState[index];
                sVmeResampleStateActual = (u32) (s32) actualState[index];
            }
            sVmeResampleStateMismatches++;
        }
    }
#if PSP_AUDIO_VME_BENCH
    bench->validateTicks += psp_audio_me_bench_elapsed(start);
    bench->calls++;
    bench->samples += count;
    bench->prepareTicks +=
        prepareTicks > sVmeBenchReadOverhead ?
            prepareTicks - sVmeBenchReadOverhead : 0;
    bench->scalarTicks +=
        scalarTicks > sVmeBenchReadOverhead ?
            scalarTicks - sVmeBenchReadOverhead : 0;
#endif
    if ((sVmeResamplePairMismatches != 0) ||
        (sVmeResampleOutputMismatches != 0) ||
        (sVmeResampleStateMismatches != 0)) {
        vmeLibDisable();
        sVmeState = PSP_AUDIO_VME_FAULT;
        meLibSync();
        return -1;
    }
#if PSP_AUDIO_VME_BENCH
    start = PspAudioMe_BenchReadCount();
#endif
    vmeLibWipe();
    meLibSync();
#if PSP_AUDIO_VME_BENCH
    bench->wipeTicks += psp_audio_me_bench_elapsed(start);
#endif
    return 1;
}
#else
u32 PspAudioMe_BenchReadCount(void) {
    return 0;
}

int PspAudioMe_ValidateVmeMix(u16 count, s16 gain, const s16* input,
                              const s16* output) {
    (void) count;
    (void) gain;
    (void) input;
    (void) output;
    return 0;
}

int PspAudioMe_ValidateVmeResample(u32 count, const s16* inputs,
                                   const s16* coefficients,
                                   const s16* output,
                                   const s16* expectedState,
                                   const s16* actualState,
                                   u32 prepareTicks, u32 scalarTicks) {
    (void) count;
    (void) inputs;
    (void) coefficients;
    (void) output;
    (void) expectedState;
    (void) actualState;
    (void) prepareTicks;
    (void) scalarTicks;
    return 0;
}

#endif

#if !PSP_AUDIO_ME_MIST
// only the worker publishes exit and it never returns to the interpreter
static __attribute__((noreturn)) void psp_audio_me_exit(PspAudioMeState reason) {
    meLibSync();
    sMeExit = reason;
    meLibSync();
    if (sMeCompletionEnabled) {
        meLibSendExternalSoftInterrupt();
    }
    for (;;) meLibHalt();
}

__attribute__((noinline, aligned(4))) void meLibOnException(void) {
    psp_audio_me_exit(PSP_AUDIO_ME_FAULT);
}

__attribute__((noinline, aligned(4))) void meLibOnExternalInterrupt(void) {
    psp_audio_me_exit(PSP_AUDIO_ME_FAULT);
}
#endif

#if PSP_AUDIO_VME_BENCH
static void psp_audio_me_env_run_commit(
    volatile PspAudioVmeEnvRunResult* result, u32 voices, u32 samples) {
    if (voices < 2) {
        return;
    }
    result->compatibleRuns++;
    result->compatibleVoices += voices;
    result->compatibleSamples += voices * samples;
    if (voices > result->maxVoices) {
        result->maxVoices = voices;
    }
}

typedef struct {
    u16 input;
    u16 output;
    u16 bytes;
} PspAudioMeEnvScanState;


static s32 psp_audio_me_env_segment_eligible(
    const Acmd* commands, s32 commandCount, u32 requiredVoices,
    u32* voiceCount, u32* sampleCount);

static void psp_audio_me_vme_env_restore_without_buffers(void) {
    vmeLibConfigTransfer(0);
    vmeLibStart();
    vme_icn(INPUT, 0x3210);
    vme_icn(FLOW, 0x3210);
    vme_icn(ARCH, 0x3210);
    vme_set(ENABLE, FU_1, 0xf0000000);
    vme_pe0(agu_top(MODE), 0x84000000);
    vme_pe0(agu_top(COUNT), 0x00010000, 2048 - 1);
    vme_pe0(vme_fu(PRIMARY), 0x00004000);
    vme_pe0(vme_fu(SECONDARY), 0x00004000);
    vme_pe1(vme_fu(PRIMARY), 0x00004000);
    vme_pe1(vme_fu(SECONDARY), 0x00004000);
    vme_pe2(vme_fu(PRIMARY), 0x00004000);
    vme_pe2(vme_fu(SECONDARY), 0x00004000);
    vme_pe3(vme_fu(PRIMARY), 0x00004000);
    vme_pe3(vme_fu(SECONDARY), 0x00004000);
    vmeLibFinish();
    _vmeLibStart();
    meCoreMemset((void*) VME_DATAPATH_BASE, 0, 0x01a8);
    _vmeLibFinish();
    vmeLibSetInnerAGU1(0, 0, 0);
    vmeLibSetInnerAGU2(0, 0, 0);
    *(volatile u32*) 0x440ff01c = 0;
    *(volatile u32*) 0x440ff02c = 0;
    *(volatile u32*) 0x440ff03c = 0;
    meLibSync();
}

#if PSP_AUDIO_VME_ENV_TRANSFER_LIFETIME
static s32 psp_audio_me_vme_env_full_restore_diagnostic(
    volatile PspAudioVmeEnvRunResult* result) {
    result->transferLifetimeFullRestoreStep = 1;
    vmeLibConfigTransfer(0);
    result->transferLifetimeFullRestoreStep = 2;
    vmeLibStart();
    vme_icn(INPUT, 0x3210);
    vme_icn(FLOW, 0x3210);
    vme_icn(ARCH, 0x3210);
    vme_set(ENABLE, FU_1, 0xf0000000);
    vme_pe0(agu_top(MODE), 0x84000000);
    vme_pe0(agu_top(COUNT), 0x00010000, 2048 - 1);
    vme_pe0(vme_fu(PRIMARY), 0x00004000);
    vme_pe0(vme_fu(SECONDARY), 0x00004000);
    vme_pe1(vme_fu(PRIMARY), 0x00004000);
    vme_pe1(vme_fu(SECONDARY), 0x00004000);
    vme_pe2(vme_fu(PRIMARY), 0x00004000);
    vme_pe2(vme_fu(SECONDARY), 0x00004000);
    vme_pe3(vme_fu(PRIMARY), 0x00004000);
    vme_pe3(vme_fu(SECONDARY), 0x00004000);
    result->transferLifetimeFullRestoreStep = 3;
    vmeLibFinish();
    result->transferLifetimeFullRestoreStep = 4;
    _vmeLibStart();
    meCoreMemset((void*) VME_DATAPATH_BASE, 0, 0x01a8);
    result->transferLifetimeFullRestoreStep = 5;
    _vmeLibFinish();
#if PSP_AUDIO_VME_ENV_FULL_RESTORE_PROBE_STEP == 5
    if (result->transferLifetimeFullRestoreStarts == 8) {
        result->transferLifetimeFullRestoreProbeStopped = 1;
        return 0;
    }
#endif
    result->transferLifetimeFullRestoreStep = 6;
    vmeLibClearLocalBuffer(0, 0x2000);
#if PSP_AUDIO_VME_ENV_FULL_RESTORE_PROBE_STEP == 6
    if (result->transferLifetimeFullRestoreStarts == 8) {
        result->transferLifetimeFullRestoreProbeStopped = 1;
        return 0;
    }
#endif
    result->transferLifetimeFullRestoreStep = 7;
    vmeLibClearLocalBuffer(0x8000, 0x2000);
#if PSP_AUDIO_VME_ENV_FULL_RESTORE_PROBE_STEP == 7
    if (result->transferLifetimeFullRestoreStarts == 8) {
        result->transferLifetimeFullRestoreProbeStopped = 1;
        return 0;
    }
#endif
    result->transferLifetimeFullRestoreStep = 8;
    *(volatile u32*) 0x440ff020 = 0;
    *(volatile u32*) 0x440ff024 = 0;
    *(volatile u32*) 0x440ff028 = 0;
    *(volatile u32*) 0x440ff030 = 0;
    *(volatile u32*) 0x440ff034 = 0;
    *(volatile u32*) 0x440ff038 = 0;
    *(volatile u32*) 0x440ff01c = 0;
    *(volatile u32*) 0x440ff02c = 0;
    *(volatile u32*) 0x440ff03c = 0;
#if PSP_AUDIO_VME_ENV_FULL_RESTORE_PROBE_STEP == 8
    if (result->transferLifetimeFullRestoreStarts == 8) {
        result->transferLifetimeFullRestoreProbeStopped = 1;
        return 0;
    }
#endif
    meLibSync();
    result->transferLifetimeFullRestoreStep = 9;
#if PSP_AUDIO_VME_ENV_FULL_RESTORE_PROBE_STEP == 9
    if (result->transferLifetimeFullRestoreStarts == 8) {
        result->transferLifetimeFullRestoreProbeStopped = 1;
        return 0;
    }
#endif
    return 1;
}

static void psp_audio_me_vme_env_transfer_lifetime(void) {
    s16 localPcm[192] __attribute__((aligned(64)));
    volatile s32 *top = (volatile s32 *)VME_TOP_BUFFERS;
    volatile PspAudioVmeEnvRunResult *result = PSP_AUDIO_VME_ENV_RUN_STATS;
    PspAudioVmeEnvRampContextParam rampParam;
    PspAudioVmeEnvContextParam addParam;
    void *dryContext;
    void *wetContext;
    void *addContext;
    u32 transaction;
    u32 voice;
    u32 index;
    u32 start;

    if (result->transferLifetimeTargetTransactions == 0) {
        result->transferLifetimeTargetTransactions =
            PSP_AUDIO_VME_ENV_TRANSFER_LIFETIME_TRANSACTIONS;
        result->transferLifetimeVoices =
            PSP_AUDIO_VME_ENV_TRANSFER_LIFETIME_VOICES;
        result->transferLifetimeSamples = 176;
    }
    transaction = result->transferLifetimeTransactions;
    if (transaction >= PSP_AUDIO_VME_ENV_TRANSFER_LIFETIME_TRANSACTIONS) {
        return;
    }
    result->transferLifetimePhase = 1;
    result->transferLifetimeTransaction = transaction + 1;
    result->transferLifetimeVoice = 0;
    if ((transaction != 0) &&
        ((transaction % PSP_AUDIO_VME_ENV_FULL_RESTORE_INTERVAL) == 0)) {
        result->transferLifetimePhase = 2;
        result->transferLifetimeFullRestoreStarts++;
        start = PspAudioMe_BenchReadCount();
        if (!psp_audio_me_vme_env_full_restore_diagnostic(result)) {
            result->transferLifetimeFullRestoreProbeTicks +=
                psp_audio_me_bench_elapsed(start);
            result->transferLifetimePhase = 15;
            return;
        }
        result->transferLifetimeFullRestoreTicks +=
            psp_audio_me_bench_elapsed(start);
        result->transferLifetimeFullRestores++;
    } else if ((transaction != 0) &&
               ((transaction % PSP_AUDIO_VME_ENV_RESTORE_INTERVAL) == 0)) {
        result->transferLifetimePhase = 3;
        result->transferLifetimeRestoreStarts++;
        start = PspAudioMe_BenchReadCount();
        psp_audio_me_vme_env_restore_without_buffers();
        result->transferLifetimeRestoreTicks +=
            psp_audio_me_bench_elapsed(start);
        result->transferLifetimeRestores++;
    }
    result->transferLifetimePhase = 4;
    start = PspAudioMe_BenchReadCount();
    rampParam.count = 176;
    dryContext = psp_audio_me_vme_env_ramp_dry_context(&rampParam);
    result->transferLifetimeContextTicks += psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
    wetContext = psp_audio_me_vme_env_ramp_wet_context(&rampParam);
    result->transferLifetimeWetContextTicks +=
        psp_audio_me_bench_elapsed(start);
    start = PspAudioMe_BenchReadCount();
    addParam.count = 176;
    addContext = psp_audio_me_vme_env_wet_add_context(&addParam);
    result->transferLifetimeAddContextTicks +=
        psp_audio_me_bench_elapsed(start);
#if PSP_AUDIO_VME_ENV_FULL_RESTORE_PROBE_STEP == 10
    if (result->transferLifetimeFullRestoreStarts == 8) {
        result->transferLifetimeFullRestoreStep = 10;
        result->transferLifetimeFullRestoreProbeStopped = 1;
        result->transferLifetimePhase = 15;
        return;
    }
#endif
    result->transferLifetimePhase = 4;
    for (voice = 0; voice < 4; voice++) {
        for (index = 0; index < 176; index++) {
            sEnvCaptureAccumulators[voice][index] =
                (s16)(index * 1973 + transaction * 7919 + voice * 2377);
        }
    }
    meCoreDcacheWritebackRange(sEnvCaptureAccumulators,
                               sizeof(sEnvCaptureAccumulators));
#if PSP_AUDIO_VME_ENV_FULL_RESTORE_PROBE_STEP == 11
    if (result->transferLifetimeFullRestoreStarts == 8) {
        result->transferLifetimeFullRestoreStep = 11;
        result->transferLifetimeFullRestoreProbeStopped = 1;
        result->transferLifetimePhase = 15;
        return;
    }
#endif
    result->transferLifetimePhase = 5;
    result->transferLifetimeVoice = 1;
    result->transferLifetimeAccumulatorStarts++;
    result->transferLifetimeStarts++;
    start = PspAudioMe_BenchReadCount();
    vmeLibMemTo16((u32)(uintptr_t)sEnvCaptureAccumulators[0],
                  PSP_AUDIO_VME_BASE_WORD_OFFSET + 2 * PSP_AUDIO_VME_LANE_WORDS,
                  176, VME_DMAC_TRANSFERT_NO_WAIT);
#if PSP_AUDIO_VME_ENV_FULL_RESTORE_PROBE_STEP == 12
    if (result->transferLifetimeFullRestoreStarts == 8) {
        result->transferLifetimeFullRestoreStep = 12;
        result->transferLifetimeFullRestoreProbeStopped = 1;
        result->transferLifetimePhase = 15;
        return;
    }
#endif
    result->transferLifetimeVoice = 2;
    result->transferLifetimeAccumulatorStarts++;
    result->transferLifetimeStarts++;
    vmeLibMemTo16((u32)(uintptr_t)sEnvCaptureAccumulators[1],
                  PSP_AUDIO_VME_BASE_WORD_OFFSET + 3 * PSP_AUDIO_VME_LANE_WORDS,
                  176, VME_DMAC_TRANSFERT_WAIT_FINISH);
    result->transferLifetimeAccumulatorTicks +=
        psp_audio_me_bench_elapsed(start);
    result->transferLifetimeAccumulatorCompletions += 2;
    result->transferLifetimeCompletions += 2;
#if PSP_AUDIO_VME_ENV_FULL_RESTORE_PROBE_STEP == 13
    if (result->transferLifetimeFullRestoreStarts == 8) {
        result->transferLifetimeFullRestoreStep = 13;
        result->transferLifetimeFullRestoreProbeStopped = 1;
        result->transferLifetimePhase = 15;
        return;
    }
#endif
    result->transferLifetimeVoice = 3;
    result->transferLifetimeAccumulatorStarts++;
    result->transferLifetimeStarts++;
    start = PspAudioMe_BenchReadCount();
    vmeLibMemTo16((u32)(uintptr_t)sEnvCaptureAccumulators[2],
                  PSP_AUDIO_VME_BASE_WORD_OFFSET +
                      2 * PSP_AUDIO_VME_LANE_WORDS +
                      PSP_AUDIO_VME_ENV_WET_OFFSET,
                  176, VME_DMAC_TRANSFERT_NO_WAIT);
    result->transferLifetimeVoice = 4;
    result->transferLifetimeAccumulatorStarts++;
    result->transferLifetimeStarts++;
    vmeLibMemTo16((u32)(uintptr_t)sEnvCaptureAccumulators[3],
                  PSP_AUDIO_VME_BASE_WORD_OFFSET +
                      3 * PSP_AUDIO_VME_LANE_WORDS +
                      PSP_AUDIO_VME_ENV_WET_OFFSET,
                  176, VME_DMAC_TRANSFERT_WAIT_FINISH);
    result->transferLifetimeAccumulatorTicks +=
        psp_audio_me_bench_elapsed(start);
    result->transferLifetimeAccumulatorCompletions += 2;
    result->transferLifetimeCompletions += 2;
    for (voice = 0; voice < PSP_AUDIO_VME_ENV_TRANSFER_LIFETIME_VOICES;
         voice++) {
        result->transferLifetimePhase = 6;
        result->transferLifetimeVoice = voice + 1;
        for (index = 0; index < 176; index++) {
            localPcm[index] =
                (s16)(index * 1973 + transaction * 7919 + voice * 2377);
        }
        meCoreDcacheWritebackRange(localPcm, sizeof(localPcm));
        result->transferLifetimePhase = 7;
        result->transferLifetimePcmStarts++;
        result->transferLifetimeStarts++;
        start = PspAudioMe_BenchReadCount();
        vmeLibMemTo16((u32)(uintptr_t)localPcm, PSP_AUDIO_VME_TOP_WORD_OFFSET,
                      176, VME_DMAC_TRANSFERT_WAIT_FINISH);
        result->transferLifetimeTicks += psp_audio_me_bench_elapsed(start);
        result->transferLifetimePcmCompletions++;
        result->transferLifetimeCompletions++;
        result->transferLifetimePhase = 8;
        start = PspAudioMe_BenchReadCount();
        {
            volatile s32 *leftRamp = top + PSP_AUDIO_VME_LANE_WORDS;
            volatile s32 *rightRamp = top + 2 * PSP_AUDIO_VME_LANE_WORDS;
            volatile s32 *wetRamp = top + 3 * PSP_AUDIO_VME_LANE_WORDS;
            u16 leftVolume =
                (u16)(0x1234 + transaction * 0x111 + voice * 0x321);
            u16 rightVolume =
                (u16)(0x8765 + transaction * 0x209 + voice * 0x173);
            u16 wetVolume = (u16)(0x4567 + transaction * 0x151 + voice * 0x283);
            u16 leftRate = (u16)(0x101 + transaction + voice * 3);
            u16 rightRate = (u16)(0xfed3 - transaction - voice * 5);
            u16 wetRate = (u16)(0x207 + transaction + voice * 7);

            for (index = 0; index < 176; index += 8) {
                u32 repeat;

                for (repeat = 0; repeat < 8; repeat++) {
                    *leftRamp++ = leftVolume;
                    *rightRamp++ = rightVolume;
                    *wetRamp++ = wetVolume;
                }
                leftVolume = (u16)(leftVolume + leftRate);
                rightVolume = (u16)(rightVolume + rightRate);
                wetVolume = (u16)(wetVolume + wetRate);
            }
        }
        meLibSync();
        result->transferLifetimeRampTicks += psp_audio_me_bench_elapsed(start);
#if PSP_AUDIO_VME_ENV_FULL_RESTORE_PROBE_STEP == 14
        if ((result->transferLifetimeFullRestoreStarts == 8) &&
            (voice == 0)) {
            result->transferLifetimeFullRestoreStep = 14;
            result->transferLifetimeFullRestoreProbeStopped = 1;
            result->transferLifetimePhase = 15;
            return;
        }
#endif
        result->transferLifetimePhase = 9;
        start = PspAudioMe_BenchReadCount();
        vmeLibStart();
        vmeLibLoadCustomContext(dryContext);
        vmeLibFinish();
        result->transferLifetimeDryTicks += psp_audio_me_bench_elapsed(start);
        result->transferLifetimeDryRuns++;
#if PSP_AUDIO_VME_ENV_FULL_RESTORE_PROBE_STEP == 15
        if ((result->transferLifetimeFullRestoreStarts == 8) &&
            (voice == 0)) {
            result->transferLifetimeFullRestoreStep = 15;
            result->transferLifetimeFullRestoreProbeStopped = 1;
            result->transferLifetimePhase = 15;
            return;
        }
#endif
        result->transferLifetimePhase = 10;
        start = PspAudioMe_BenchReadCount();
        vmeLibStart();
        vmeLibLoadCustomContext(wetContext);
        vmeLibFinish();
        result->transferLifetimeWetTicks += psp_audio_me_bench_elapsed(start);
        result->transferLifetimeWetRuns++;
        result->transferLifetimePhase = 11;
        start = PspAudioMe_BenchReadCount();
        vmeLibStart();
        vmeLibLoadCustomContext(addContext);
        vmeLibFinish();
        result->transferLifetimeAddTicks += psp_audio_me_bench_elapsed(start);
        result->transferLifetimeAddRuns++;
    }
    result->transferLifetimePhase = 13;
    result->transferLifetimeVoice = 1;
    start = PspAudioMe_BenchReadCount();
    meCoreDcacheWritebackInvalidateRange(sEnvShadowOutput,
                                         sizeof(sEnvShadowOutput));
    result->transferLifetimeOutputStarts++;
    vmeLibMemFrom16((u32)(uintptr_t)sEnvShadowOutput[0],
                    PSP_AUDIO_VME_BASE_WORD_OFFSET +
                        2 * PSP_AUDIO_VME_LANE_WORDS,
                    176, VME_DMAC_TRANSFERT_NO_WAIT);
    result->transferLifetimeVoice = 2;
    result->transferLifetimeOutputStarts++;
    vmeLibMemFrom16((u32)(uintptr_t)sEnvShadowOutput[1],
                    PSP_AUDIO_VME_BASE_WORD_OFFSET +
                        3 * PSP_AUDIO_VME_LANE_WORDS,
                    176, VME_DMAC_TRANSFERT_WAIT_FINISH);
    result->transferLifetimeOutputCompletions += 2;
    result->transferLifetimeVoice = 3;
    result->transferLifetimeOutputStarts++;
    vmeLibMemFrom16((u32)(uintptr_t)sEnvShadowOutput[2],
                    PSP_AUDIO_VME_BASE_WORD_OFFSET +
                        2 * PSP_AUDIO_VME_LANE_WORDS +
                        PSP_AUDIO_VME_ENV_WET_OFFSET,
                    176, VME_DMAC_TRANSFERT_NO_WAIT);
    result->transferLifetimeVoice = 4;
    result->transferLifetimeOutputStarts++;
    vmeLibMemFrom16((u32)(uintptr_t)sEnvShadowOutput[3],
                    PSP_AUDIO_VME_BASE_WORD_OFFSET +
                        3 * PSP_AUDIO_VME_LANE_WORDS +
                        PSP_AUDIO_VME_ENV_WET_OFFSET,
                    176, VME_DMAC_TRANSFERT_WAIT_FINISH);
    result->transferLifetimeOutputCompletions += 2;
    meCoreDcacheInvalidateRange(sEnvShadowOutput, sizeof(sEnvShadowOutput));
    meLibSync();
    result->transferLifetimeOutputTicks += psp_audio_me_bench_elapsed(start);
    result->transferLifetimeTransactions++;
    if (result->transferLifetimeTransactions ==
        PSP_AUDIO_VME_ENV_TRANSFER_LIFETIME_TRANSACTIONS) {
        result->transferLifetimePhase = 14;
    } else {
        result->transferLifetimePhase = 12;
    }
}
#endif

int PspAudioMe_BeginEnvCapture(const Acmd* commands, s32 commandCount) {
    volatile PspAudioVmeEnvRunResult* result = PSP_AUDIO_VME_ENV_RUN_STATS;
    u32 start;
    u32 samples = 0;
    u32 voices = 0;

    if (sMeState != PSP_AUDIO_ME_RUN) {
        return 0;
    }
#if PSP_VME
    if ((PSP_AUDIO_VME_ADPCM_HANDOFF_STATS->commands <
         PSP_AUDIO_VME_ADPCM_HANDOFF_COMMANDS) ||
        (result->captureRuns >= PSP_AUDIO_VME_ENV_CAPTURE_RUNS)) {
        return 0;
    }
#endif
    start = PspAudioMe_BenchReadCount();
    if (!psp_audio_me_env_segment_eligible(
            commands, commandCount, PSP_AUDIO_VME_ENV_MIN_VOICES,
            &voices, &samples) ||
        (voices > PSP_AUDIO_VME_ENV_CAPTURE_MAX_VOICES)) {
        return 0;
    }
#if PSP_AUDIO_VME_ENV_TRANSFER_LIFETIME
    if ((result->transferLifetimeTargetTransactions == 0) ||
        (result->transferLifetimeTransactions <
         result->transferLifetimeTargetTransactions)) {
        if (result->transferLifetimeFullRestoreProbeStopped != 0) {
            return 0;
        }
        sVmeLiveOwner = PSP_AUDIO_VME_SCRATCH_ENV_CAPTURE;
        psp_audio_me_vme_env_transfer_lifetime();
    }
    return 0;
#endif
    sVmeLiveOwner = PSP_AUDIO_VME_SCRATCH_ENV_CAPTURE;
    sEnvCaptureExpected = voices;
    sEnvCaptureCount = 0;
    sEnvCaptureSamples = samples;
    sEnvCaptureMode = PSP_VME &&
                      (result->captureRuns == 0) ? 1 : 2;
    result->restorationInterval = PSP_AUDIO_VME_ENV_RESTORE_INTERVAL;
    result->fullRestorationInterval =
        PSP_AUDIO_VME_ENV_FULL_RESTORE_INTERVAL;
    result->captureScanTicks += psp_audio_me_bench_elapsed(start);
    return sEnvCaptureMode;
}

void PspAudioMe_CaptureEnvVoice(const s16* input, u32 samples,
                                const u16* volumes, const u16* rates,
                                u16 wetVolume, u16 wetRate,
                                s16* dryLeft, s16* dryRight,
                                s16* wetLeft, s16* wetRight) {
    volatile PspAudioVmeEnvRunResult* result = PSP_AUDIO_VME_ENV_RUN_STATS;
    u32 start;
    u32 elapsed;
    u32 sectionStart;
    u32 index;

    if ((sEnvCaptureExpected == 0) ||
        (sEnvCaptureCount >= sEnvCaptureExpected) ||
        (samples != sEnvCaptureSamples)) {
        return;
    }
    start = PspAudioMe_BenchReadCount();
    if (sEnvCaptureCount == 0) {
        sectionStart = PspAudioMe_BenchReadCount();
        sEnvCaptureDestinations[0] = dryLeft;
        sEnvCaptureDestinations[1] = dryRight;
        sEnvCaptureDestinations[2] = wetLeft;
        sEnvCaptureDestinations[3] = wetRight;
        for (index = 0; index < samples; index++) {
            sEnvCaptureAccumulators[0][index] = dryLeft[index];
            sEnvCaptureAccumulators[1][index] = dryRight[index];
            sEnvCaptureAccumulators[2][index] = wetLeft[index];
            sEnvCaptureAccumulators[3][index] = wetRight[index];
        }
        result->captureAccumulatorTicks +=
            psp_audio_me_bench_elapsed(sectionStart);
    }
    sectionStart = PspAudioMe_BenchReadCount();
    for (index = 0; index < samples; index++) {
        sEnvCaptureInputs[sEnvCaptureCount][index] = input[index];
    }
    result->capturePcmTicks += psp_audio_me_bench_elapsed(sectionStart);
    sectionStart = PspAudioMe_BenchReadCount();
    sEnvCaptureVolumes[sEnvCaptureCount][0] = volumes[0];
    sEnvCaptureVolumes[sEnvCaptureCount][1] = volumes[1];
    sEnvCaptureVolumes[sEnvCaptureCount][2] = wetVolume;
    sEnvCaptureRates[sEnvCaptureCount][0] = rates[0];
    sEnvCaptureRates[sEnvCaptureCount][1] = rates[1];
    sEnvCaptureRates[sEnvCaptureCount][2] = wetRate;
    sEnvCaptureCount++;
    result->captureParamTicks += psp_audio_me_bench_elapsed(sectionStart);
    elapsed = psp_audio_me_bench_elapsed(start);
    result->captureTicks += elapsed;
    if (sEnvCaptureMode == 1) {
        result->persistentCaptureTicks += elapsed;
    }
}

void PspAudioMe_RecordEnvCaptureScalar(u32 ticks) {
    volatile PspAudioVmeEnvRunResult* result = PSP_AUDIO_VME_ENV_RUN_STATS;

    result->scalarTicks += ticks > sVmeBenchReadOverhead ?
                           ticks - sVmeBenchReadOverhead : 0;
}

static int psp_audio_me_run_env_capture_shadow(void) {
    s16 localPcm[192] __attribute__((aligned(64)));
    volatile s32* top = (volatile s32*) VME_TOP_BUFFERS;
    volatile PspAudioVmeEnvRunResult* result = PSP_AUDIO_VME_ENV_RUN_STATS;
    PspAudioVmeEnvRampContextParam rampParam;
    PspAudioVmeEnvContextParam addParam;
    void* dryContext;
    void* wetContext;
    void* addContext;
    u32 samples = sEnvCaptureSamples;
    u32 totalStart;
    u32 totalTicks;
    u32 timingStart;
    u32 validationTicks = 0;
    u32 voice;
    u32 index;
    s32 success = 1;

    if (sVmeState != PSP_AUDIO_VME_READY) {
        result->notReadyDeclined++;
        if (sEnvCaptureMode == 1) {
            result->commitDeclined++;
        }
        return 0;
    }
    if ((sVmeLiveOwner != PSP_AUDIO_VME_SCRATCH_ENV_CAPTURE) ||
        (sVmeScratchOwner != PSP_AUDIO_VME_SCRATCH_NONE)) {
        result->ownershipDeclined++;
        if (sEnvCaptureMode == 1) {
            result->commitDeclined++;
        }
        return 0;
    }
    sVmeScratchOwner = PSP_AUDIO_VME_SCRATCH_ENV_CAPTURE;
    if ((result->persistentRuns != 0) &&
        ((result->persistentRuns %
          PSP_AUDIO_VME_ENV_FULL_RESTORE_INTERVAL) == 0)) {
        result->persistentPhase = 13;
        result->persistentVoice = result->persistentRuns;
        timingStart = PspAudioMe_BenchReadCount();
        vmeLibWipe();
        totalTicks = psp_audio_me_bench_elapsed(timingStart);
        result->shadowResetTicks += totalTicks;
        result->fullRestorationTicks += totalTicks;
        result->fullRestorationRuns++;
        result->persistentPhase = 14;
    } else if ((result->persistentRuns != 0) &&
               ((result->persistentRuns %
                 PSP_AUDIO_VME_ENV_RESTORE_INTERVAL) == 0)) {
        result->persistentPhase = 13;
        result->persistentVoice = result->persistentRuns;
        timingStart = PspAudioMe_BenchReadCount();
        psp_audio_me_vme_env_restore_without_buffers();
        totalTicks = psp_audio_me_bench_elapsed(timingStart);
        result->shadowResetTicks += totalTicks;
        result->restorationTicks += totalTicks;
        result->restorationRuns++;
        result->persistentPhase = 14;
    }
    result->persistentRuns++;
    result->persistentPhase = 1;
    result->persistentVoice = 0;
    totalStart = PspAudioMe_BenchReadCount();
    timingStart = PspAudioMe_BenchReadCount();
    rampParam.count = samples;
    addParam.count = samples;
    dryContext = psp_audio_me_vme_env_ramp_dry_context(&rampParam);
    wetContext = psp_audio_me_vme_env_ramp_wet_context(&rampParam);
    addContext = psp_audio_me_vme_env_wet_add_context(&addParam);
    result->shadowContextTicks += psp_audio_me_bench_elapsed(timingStart);
    timingStart = PspAudioMe_BenchReadCount();
    result->persistentPhase = 2;
    meCoreDcacheWritebackRange(
        sEnvCaptureAccumulators, sizeof(sEnvCaptureAccumulators));
    result->accumulatorTransferStarts++;
    vmeLibMemTo16(
        (u32) (uintptr_t) sEnvCaptureAccumulators[0],
        PSP_AUDIO_VME_BASE_WORD_OFFSET + 2 * PSP_AUDIO_VME_LANE_WORDS,
        samples, VME_DMAC_TRANSFERT_NO_WAIT);
    result->accumulatorTransferStarts++;
    vmeLibMemTo16(
        (u32) (uintptr_t) sEnvCaptureAccumulators[1],
        PSP_AUDIO_VME_BASE_WORD_OFFSET + 3 * PSP_AUDIO_VME_LANE_WORDS,
        samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
    result->accumulatorTransferCompletions += 2;
    result->accumulatorTransferStarts++;
    vmeLibMemTo16(
        (u32) (uintptr_t) sEnvCaptureAccumulators[2],
        PSP_AUDIO_VME_BASE_WORD_OFFSET + 2 * PSP_AUDIO_VME_LANE_WORDS +
            PSP_AUDIO_VME_ENV_WET_OFFSET,
        samples, VME_DMAC_TRANSFERT_NO_WAIT);
    result->accumulatorTransferStarts++;
    vmeLibMemTo16(
        (u32) (uintptr_t) sEnvCaptureAccumulators[3],
        PSP_AUDIO_VME_BASE_WORD_OFFSET + 3 * PSP_AUDIO_VME_LANE_WORDS +
            PSP_AUDIO_VME_ENV_WET_OFFSET,
        samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
    result->accumulatorTransferCompletions += 2;
    meLibSync();
    result->persistentPhase = 3;
    totalTicks = psp_audio_me_bench_elapsed(timingStart);
    result->shadowAccumulatorTicks += totalTicks;
    result->shadowStageTicks += totalTicks;

    for (voice = 0; voice < sEnvCaptureCount; voice++) {
        result->persistentVoice = voice;
        result->persistentPhase = 4;
        timingStart = PspAudioMe_BenchReadCount();
        meCoreMemcpy(
            localPcm, sEnvCaptureInputs[voice], samples * sizeof(s16));
        meCoreDcacheWritebackRange(
            localPcm, 192 * sizeof(s16));
        result->pcmTransferStarts++;
        vmeLibMemTo16(
            (u32) (uintptr_t) localPcm,
            PSP_AUDIO_VME_TOP_WORD_OFFSET,
            samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
        result->pcmTransferCompletions++;
        totalTicks = psp_audio_me_bench_elapsed(timingStart);
        result->shadowPcmTicks += totalTicks;
        result->shadowStageTicks += totalTicks;
        timingStart = PspAudioMe_BenchReadCount();
        {
            volatile s32* leftRamp =
                top + PSP_AUDIO_VME_LANE_WORDS;
            volatile s32* rightRamp =
                top + 2 * PSP_AUDIO_VME_LANE_WORDS;
            volatile s32* wetRamp =
                top + 3 * PSP_AUDIO_VME_LANE_WORDS;
            u16 leftVolume = sEnvCaptureVolumes[voice][0];
            u16 rightVolume = sEnvCaptureVolumes[voice][1];
            u16 wetVolume = sEnvCaptureVolumes[voice][2];

            for (index = 0; index < samples; index += 8) {
                u32 repeat;

                for (repeat = 0; repeat < 8; repeat++) {
                    *leftRamp++ = leftVolume;
                    *rightRamp++ = rightVolume;
                    *wetRamp++ = wetVolume;
                }
                leftVolume = (u16) (
                    leftVolume + sEnvCaptureRates[voice][0]);
                rightVolume = (u16) (
                    rightVolume + sEnvCaptureRates[voice][1]);
                wetVolume = (u16) (
                    wetVolume + sEnvCaptureRates[voice][2]);
            }
        }
        meLibSync();
        result->persistentPhase = 5;
        totalTicks = psp_audio_me_bench_elapsed(timingStart);
        result->shadowRampTicks += totalTicks;
        result->shadowStageTicks += totalTicks;
        timingStart = PspAudioMe_BenchReadCount();
        result->persistentPhase = 6;
        vmeLibStart();
        vmeLibLoadCustomContext(dryContext);
        vmeLibFinish();
        result->persistentPhase = 7;
        vmeLibStart();
        vmeLibLoadCustomContext(wetContext);
        vmeLibFinish();
        result->persistentPhase = 8;
        vmeLibStart();
        vmeLibLoadCustomContext(addContext);
        vmeLibFinish();
        result->persistentPhase = 9;
        meLibSync();
        result->shadowRunTicks += psp_audio_me_bench_elapsed(timingStart);
    }

    timingStart = PspAudioMe_BenchReadCount();
    result->persistentVoice = sEnvCaptureCount;
    result->persistentPhase = 10;
    meCoreDcacheWritebackInvalidateRange(
        sEnvShadowOutput, sizeof(sEnvShadowOutput));
    vmeLibMemFrom16(
        (u32) (uintptr_t) sEnvShadowOutput[0],
        PSP_AUDIO_VME_BASE_WORD_OFFSET + 2 * PSP_AUDIO_VME_LANE_WORDS,
        samples, VME_DMAC_TRANSFERT_NO_WAIT);
    vmeLibMemFrom16(
        (u32) (uintptr_t) sEnvShadowOutput[1],
        PSP_AUDIO_VME_BASE_WORD_OFFSET + 3 * PSP_AUDIO_VME_LANE_WORDS,
        samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
    vmeLibMemFrom16(
        (u32) (uintptr_t) sEnvShadowOutput[2],
        PSP_AUDIO_VME_BASE_WORD_OFFSET + 2 * PSP_AUDIO_VME_LANE_WORDS +
            PSP_AUDIO_VME_ENV_WET_OFFSET,
        samples, VME_DMAC_TRANSFERT_NO_WAIT);
    vmeLibMemFrom16(
        (u32) (uintptr_t) sEnvShadowOutput[3],
        PSP_AUDIO_VME_BASE_WORD_OFFSET + 3 * PSP_AUDIO_VME_LANE_WORDS +
            PSP_AUDIO_VME_ENV_WET_OFFSET,
        samples, VME_DMAC_TRANSFERT_WAIT_FINISH);
    meCoreDcacheInvalidateRange(
        sEnvShadowOutput, sizeof(sEnvShadowOutput));
    meLibSync();
    result->persistentPhase = 11;
    result->shadowOutputTicks +=
        psp_audio_me_bench_elapsed(timingStart);
    result->shadowRuns++;
    result->shadowVoices = sEnvCaptureCount;
    if (sEnvCaptureMode == 1) {
        timingStart = PspAudioMe_BenchReadCount();
        for (index = 0; index < samples; index++) {
            u32 lane;

            for (lane = 0; lane < 4; lane++) {
                s32 expected = sEnvCaptureDestinations[lane][index];
                s32 actual = sEnvShadowOutput[lane][index];

                if (expected != actual) {
                    if (result->shadowMismatches == 0) {
                        result->shadowFirstLane = lane;
                        result->shadowFirstIndex = index;
                        result->shadowExpected = expected;
                        result->shadowActual = actual;
                    }
                    result->shadowMismatches++;
                }
            }
        }
        validationTicks = psp_audio_me_bench_elapsed(timingStart);
        result->shadowValidateTicks += validationTicks;
        if (result->shadowMismatches != 0) {
            result->commitDeclined++;
            success = 0;
        }
    }
    if (success) {
        timingStart = PspAudioMe_BenchReadCount();
        for (index = 0; index < samples; index++) {
            u32 lane;

            for (lane = 0; lane < 4; lane++) {
                sEnvCaptureDestinations[lane][index] =
                    sEnvShadowOutput[lane][index];
            }
        }
        result->shadowMaterializeTicks +=
            psp_audio_me_bench_elapsed(timingStart);
        if (sEnvCaptureMode == 1) {
            result->commitRuns++;
        } else {
            result->authoritativeRuns++;
        }
    }
    totalTicks = psp_audio_me_bench_elapsed(totalStart);
    result->shadowTotalTicks += totalTicks;
    if (sEnvCaptureMode == 1) {
        result->persistentVmeTicks += totalTicks - validationTicks;
    }
    sVmeScratchOwner = PSP_AUDIO_VME_SCRATCH_NONE;
    result->persistentPhase = 12;
    return success;
}

static void psp_audio_me_run_env_capture_fallback(void) {
    volatile PspAudioVmeEnvRunResult* result = PSP_AUDIO_VME_ENV_RUN_STATS;
    u32 voice;
    u32 index;

    for (index = 0; index < sEnvCaptureSamples; index++) {
        u32 lane;

        for (lane = 0; lane < 4; lane++) {
            sEnvCaptureDestinations[lane][index] =
                sEnvCaptureAccumulators[lane][index];
        }
        for (voice = 0; voice < sEnvCaptureCount; voice++) {
            s32 input = sEnvCaptureInputs[voice][index];
            s16 dry[2];

            for (lane = 0; lane < 2; lane++) {
                u16 dryVolume = psp_audio_me_vme_env_ramp_volume(
                    sEnvCaptureVolumes[voice][lane],
                    sEnvCaptureRates[voice][lane], index);
                u16 wetVolume = psp_audio_me_vme_env_ramp_volume(
                    sEnvCaptureVolumes[voice][2],
                    sEnvCaptureRates[voice][2], index);

                dry[lane] = (s16) ((input * (s32) dryVolume) >> 16);
                sEnvCaptureDestinations[lane][index] =
                    psp_audio_me_clamp16(
                        sEnvCaptureDestinations[lane][index] + dry[lane]);
                sEnvCaptureDestinations[lane + 2][index] =
                    psp_audio_me_clamp16(
                        sEnvCaptureDestinations[lane + 2][index] +
                        (s16) ((dry[lane] * (s32) wetVolume) >> 16));
            }
        }
    }
    result->fallbackRuns++;
}

void PspAudioMe_EndEnvCapture(void) {
    volatile PspAudioVmeEnvRunResult* result = PSP_AUDIO_VME_ENV_RUN_STATS;

    if (sEnvCaptureExpected == 0) {
        return;
    }
    result->captureRuns++;
    result->captureVoices = sEnvCaptureCount;
    if ((result->captureMinVoices == 0) ||
        (sEnvCaptureCount < result->captureMinVoices)) {
        result->captureMinVoices = sEnvCaptureCount;
    }
    if (sEnvCaptureCount > result->captureMaxVoices) {
        result->captureMaxVoices = sEnvCaptureCount;
    }
    result->captureBytes =
        sEnvCaptureCount * sEnvCaptureSamples * sizeof(s16);
    if (sEnvCaptureCount != sEnvCaptureExpected) {
        result->captureMismatches++;
        if (sEnvCaptureMode == 2) {
            psp_audio_me_run_env_capture_fallback();
            result->authoritativeDeclined++;
        }
    } else {
        if (!psp_audio_me_run_env_capture_shadow() &&
            (sEnvCaptureMode == 2)) {
            psp_audio_me_run_env_capture_fallback();
            result->authoritativeDeclined++;
        }
    }
    sEnvCaptureExpected = 0;
    sEnvCaptureMode = 0;
}


static s32 psp_audio_me_env_range_overlap(
    u32 destinations, u32 samples, u32 address, u32 size) {
    u32 lane;

    for (lane = 0; lane < 4; lane++) {
        u32 start = ((destinations >> (24 - lane * 8)) & 0xff) << 4;
        u32 end = start + samples * sizeof(s16);

        if ((address < end) && ((address + size) > start)) {
            return 1;
        }
    }
    return 0;
}

static s32 psp_audio_me_env_command_touches(
    u32 w0, u32 w1, const PspAudioMeEnvScanState* state,
    u32 destinations, u32 samples) {
    u32 opcode = w0 >> 24;
    u32 size;

#define ENV_TOUCH(address, count) \
    psp_audio_me_env_range_overlap( \
        destinations, samples, (address), (count))
    switch (opcode) {
        case A_SPNOOP:
        case A_UNK3:
        case A_SETBUFF:
        case A_LOADADPCM:
        case A_SETLOOP:
        case A_ENVSETUP1:
        case A_ENVSETUP2:
            return 0;
        case A_CLEARBUFF:
            return ENV_TOUCH(w0 & 0xffff, (w1 + 15) & ~15);
        case A_ADDMIXER:
        case A_MIXER:
            size = ((((w0 >> 16) & 0xff) << 4) + 63) & ~63;
            return ENV_TOUCH(w1 >> 16, size) || ENV_TOUCH(w1 & 0xffff, size);
        case A_RESAMPLE:
            size = (state->bytes + 15) & ~15;
            return ENV_TOUCH(state->input, size * 2 + 32) ||
                   ENV_TOUCH(state->output, size);
        case A_RESAMPLE_ZOH:
            size = (state->bytes + 7) & ~7;
            return ENV_TOUCH(state->input, size * 2) ||
                   ENV_TOUCH(state->output, size);
        case A_ADPCM:
            size = (state->bytes + 31) & ~31;
            return ENV_TOUCH(
                       state->input,
                       (size / 32) * ((((w0 >> 16) & 0xff) & 4) ? 5 : 9)) ||
                   ENV_TOUCH(state->output, size + 32);
        case A_S8DEC:
            size = (state->bytes + 31) & ~31;
            return ENV_TOUCH(state->input, size / 2) ||
                   ENV_TOUCH(state->output, size + 32);
        case A_DUPLICATE:
            return ENV_TOUCH(w0 & 0xffff, 128) ||
                   ENV_TOUCH(w1 >> 16, ((w0 >> 16) & 0xff) * 128);
        case A_DMEMMOVE:
            size = ((w1 & 0xffff) + 15) & ~15;
            return ENV_TOUCH(w0 & 0xffff, size) || ENV_TOUCH(w1 >> 16, size);
        case A_LOADBUFF:
        case A_SAVEBUFF:
            return ENV_TOUCH(w0 & 0xffff, ((w0 >> 16) & 0xff) << 4);
        case A_INTERLEAVE:
            return ENV_TOUCH(w1 >> 16, state->bytes) ||
                   ENV_TOUCH(w1 & 0xffff, state->bytes) ||
                   ENV_TOUCH(state->output, state->bytes * 2);
        case A_INTERL:
            size = ((w0 & 0xffff) + 7) & ~7;
            return ENV_TOUCH(w1 >> 16, size * 2) || ENV_TOUCH(w1 & 0xffff, size);
        case A_HILOGAIN:
            return ENV_TOUCH(w1 >> 16, ((w0 & 0xffff) + 31) & ~31);
        case A_UNK19:
            size = ((w0 & 0xffff) + 63) & ~63;
            return ENV_TOUCH(
                       (w1 & 0xffff) + ((w0 >> 16) & 0xff), 64) ||
                   ENV_TOUCH(w1 >> 16, size);
        case A_FILTER:
            return 1;
        default:
            return 1;
    }
#undef ENV_TOUCH
}

static s32 psp_audio_me_env_segment_eligible(
    const Acmd* commands, s32 commandCount, u32 requiredVoices,
    u32* voiceCount, u32* sampleCount) {
    PspAudioMeEnvScanState state = { 0, 0, 0 };
    u32 destinations = 0;
    u32 samples = 0;
    u32 voices = 0;
    s32 index;

    if ((commands == NULL) || (commandCount <= 0) ||
        ((commands[commandCount - 1].words.w0 >> 24) != A_SAVEBUFF)) {
        return 0;
    }
    for (index = 0; index < commandCount; index++) {
        u32 w0 = commands[index].words.w0;
        u32 w1 = commands[index].words.w1;
        u32 opcode = w0 >> 24;

        if (opcode == A_SETBUFF) {
            if (((w0 >> 16) & 0xff) == 0) {
                state.input = w0 & 0xffff;
                state.output = w1 >> 16;
                state.bytes = w1 & 0xffff;
            }
            continue;
        }
        if (opcode == A_ENVMIXER) {
            u32 commandSamples = (((w0 >> 8) & 0xff) + 15) & ~15;

            if ((w0 & 0x1f) != 0) {
                return 0;
            }
            if (voices == 0) {
                destinations = w1;
                samples = commandSamples;
            } else if ((destinations != w1) ||
                       (samples != commandSamples)) {
                return 0;
            }
            voices++;
            continue;
        }
        if (voices && psp_audio_me_env_command_touches(
                w0, w1, &state, destinations, samples)) {
            if ((index != commandCount - 1) || (opcode != A_SAVEBUFF)) {
                return 0;
            }
        }
    }
    if ((voices < 2) || (samples > 192) ||
        ((requiredVoices != 0) && (voices < requiredVoices)) ||
        !psp_audio_me_env_command_touches(
            commands[commandCount - 1].words.w0,
            commands[commandCount - 1].words.w1,
            &state, destinations, samples)) {
        return 0;
    }
    if (voiceCount != NULL) {
        *voiceCount = voices;
    }
    if (sampleCount != NULL) {
        *sampleCount = samples;
    }
    return 1;
}

static void psp_audio_me_profile_env_runs(
    const Acmd* commands, s32 commandCount) {
    volatile PspAudioVmeEnvRunResult* result = PSP_AUDIO_VME_ENV_RUN_STATS;
    PspAudioMeEnvScanState state = { 0, 0, 0 };
    u32 destinations = 0;
    u32 samples = 0;
    u32 voices = 0;
    u32 segmentCommands = 0;
    s32 index;

    result->jobs++;
    for (index = 0; index < commandCount; index++) {
        u32 w0 = commands[index].words.w0;
        u32 w1 = commands[index].words.w1;
        u32 opcode = w0 >> 24;

        segmentCommands++;
        if (opcode == A_SAVEBUFF) {
            result->segments++;
            result->segmentCommands += segmentCommands;
            if (segmentCommands > result->maxSegmentCommands) {
                result->maxSegmentCommands = segmentCommands;
            }
            segmentCommands = 0;
        }

        if (opcode == A_SETBUFF) {
            if (((w0 >> 16) & 0xff) == 0) {
                state.input = w0 & 0xffff;
                state.output = w1 >> 16;
                state.bytes = w1 & 0xffff;
            }
            continue;
        }
        if (opcode != A_ENVMIXER) {
            if (voices && psp_audio_me_env_command_touches(
                    w0, w1, &state, destinations, samples)) {
                psp_audio_me_env_run_commit(result, voices, samples);
                switch (opcode) {
                    case A_SAVEBUFF:
                        result->saveBoundaries++;
                        break;
                    case A_ADDMIXER:
                        result->addBoundaries++;
                        break;
                    case A_MIXER:
                        result->mixBoundaries++;
                        break;
                    case A_CLEARBUFF:
                        result->clearBoundaries++;
                        break;
                    case A_DMEMMOVE:
                        result->moveBoundaries++;
                        break;
                    case A_RESAMPLE:
                    case A_RESAMPLE_ZOH:
                        result->resampleBoundaries++;
                        break;
                    default:
                        result->otherBoundaries++;
                        break;
                }
                result->destinationBreaks++;
                voices = 0;
            }
            continue;
        }

        result->envCommands++;
        if ((w0 & 0x1f) != 0) {
            result->flaggedCommands++;
            psp_audio_me_env_run_commit(result, voices, samples);
            voices = 0;
            continue;
        }

        if (voices && ((destinations != w1) ||
            (samples != ((((w0 >> 8) & 0xff) + 15) & ~15)))) {
            psp_audio_me_env_run_commit(result, voices, samples);
            result->destinationBreaks++;
            voices = 0;
        }
        destinations = w1;
        samples = (((w0 >> 8) & 0xff) + 15) & ~15;
        voices++;
    }
    psp_audio_me_env_run_commit(result, voices, samples);
    if (segmentCommands != 0) {
        result->segments++;
        result->segmentCommands += segmentCommands;
        if (segmentCommands > result->maxSegmentCommands) {
            result->maxSegmentCommands = segmentCommands;
        }
    }
}

#endif

static void psp_audio_me_prepare_mix(const Acmd* commands, s32 commandCount) {
    if (sMeInvalidateMixer) {
        psp_audio_me_invalidate_range_me(PspAudioMixer_GetStateAddress(), PspAudioMixer_GetStateSize());
        sMeInvalidateMixer = 0;
    }
#if defined(PSP_LOG_ENABLED) && PSP_LOG_ENABLED
    (void) commands;
    (void) commandCount;
    meLibDcacheWritebackInvalidateAll();
#else
    psp_audio_me_invalidate_inputs_me(commands, commandCount);
#endif
#if PSP_AUDIO_VME_BENCH
    psp_audio_me_profile_env_runs(commands, commandCount);
#endif
}

static void psp_audio_me_mix(const Acmd* commands, s32 commandCount, PspAudioEnvelope* envelope) {
    sMeResult = PspAudioMixer_ExecuteCommandListMe(commands, commandCount, envelope);
    if ((sMeResult == 0) && !PspAudioMixer_ValidateState()) {
        sMeResult = -3;
    }
#if defined(PSP_LOG_ENABLED) && PSP_LOG_ENABLED
    meLibDcacheWritebackInvalidateAll();
#else
    psp_audio_me_writeback_outputs_me(commands, commandCount);
#endif
}

#if !PSP_AUDIO_PROFILE && !PSP_AUDIO_VME
#include "src/psp/audio_envelope.h"
#endif

#if PSP_AUDIO_ME_MIST
enum {
    MIST_VME_UNCHECKED,
    MIST_VME_VERIFIED,
    MIST_VME_DISABLED,
};

#if !PSP_AUDIO_PROFILE
// keep dma destinations reserved after a vme fault
static PspAudioEnvelope sMistEnvelope __attribute__((aligned(64)));
#endif

extern int PspAudioMe_MistEntry(int index, void* job);

void PspAudioMe_MistRun(int index, void* job) {
    (void) index;

    if (job != NULL) {
        const Acmd* commands = (const Acmd*) (uintptr_t) sMeCommands;
        s32 commandCount = (s32) sMeCommandCount;
        PspAudioEnvelope* envelope = NULL;

#if !PSP_AUDIO_PROFILE
        u32 vmeState = sMistVme;
        if (vmeState != MIST_VME_DISABLED) {
            envelope = &sMistEnvelope;
            // begin with fresh scratch state even after a resume
            envelope->active = 0;
            envelope->count = 0;
            envelope->failure = 0;
            envelope->checked = vmeState == MIST_VME_VERIFIED && !sMeInvalidateMixer;
            if (sMeInvalidateMixer) {
                psp_audio_me_invalidate_range_me(&meCoreSystemTable, sizeof(meCoreSystemTable));
            }
        }
#endif
        psp_audio_me_prepare_mix(commands, commandCount);
        psp_audio_me_mix(commands, commandCount, envelope);
#if !PSP_AUDIO_PROFILE
        if (envelope) {
            if (envelope->active) {
                vmeLibDisable();
                envelope->active = 0;
            }
            if (envelope->failure) {
                sMistVme = MIST_VME_DISABLED;
            } else {
                sMistVme = envelope->checked ? MIST_VME_VERIFIED : MIST_VME_UNCHECKED;
            }
        }
#endif
    }
    __asm__ volatile("sync" ::: "memory");
    sMistCompleted = 1;
    __asm__ volatile("sync" ::: "memory");
}

static int psp_audio_mist_power_callback(int count, int flags, void* arg) {
    (void) count;
    (void) arg;

    if (flags & PSP_POWER_CB_RESUME_COMPLETE) {
        sMistResumeGeneration++;
        sMistSuspending = 0;
    } else if (flags & (PSP_POWER_CB_STANDBY | PSP_POWER_CB_SUSPENDING | PSP_POWER_CB_RESUMING)) {
        sMistSuspending = 1;
    }
    return 0;
}

void PspAudioMe_RegisterPowerCallback(void) {
    SceUID callback = sceKernelCreateCallback("sf64_mist_power", psp_audio_mist_power_callback, NULL);

    if (callback >= 0) {
        if (scePowerRegisterCallback(-1, callback) >= 0) {
            sMistPowerCallbackReady = 1;
        } else {
            sceKernelDeleteCallback(callback);
        }
    }
}

static int psp_audio_mist_status(void* arg) {
    (void) arg;

    // match the completion word written by the pinned mist library
    return hw(PSP_AUDIO_MIST_STATUS_ADDR);
}

static int psp_audio_mist_finished(void) {
    int status;

    if (sMistCompleted != 1) {
        return 0;
    }

    // firmware can replace the mist completion word before the scheduler polls
    status = meMistCall(psp_audio_mist_status, NULL);
    return status == PSP_AUDIO_MIST_FINISHED || status == PSP_AUDIO_MIST_FIRMWARE_IDLE;
}

static int psp_audio_mist_ready(void) {
    return !sMistExiting && !sMistSuspending && sMistValidatedResume == sMistResumeGeneration;
}

static int psp_audio_mist_lock(void) {
    if (sMistSuspending || scePowerLock(0) < 0) {
        return 0;
    }
    if (sMistSuspending) {
        scePowerUnlock(0);
        return 0;
    }
    sMistPowerLocked = 1;
    return 1;
}

static void psp_audio_mist_unlock(void) {
    if (sMistPowerLocked) {
        sMistPowerLocked = 0;
        scePowerUnlock(0);
    }
}

static int psp_audio_mist_lock_gate(void) {
    if (sceKernelWaitSema(sMistSubmitGate, 1, NULL) < 0) {
        return 0;
    }
    if (sMistExiting || !psp_audio_mist_lock()) {
        sceKernelSignalSema(sMistSubmitGate, 1);
        return 0;
    }
    return 1;
}

static int psp_audio_mist_begin_submit(void) {
    if (!psp_audio_mist_lock_gate()) {
        return 0;
    }
    if (!psp_audio_mist_ready()) {
        psp_audio_mist_unlock();
        sceKernelSignalSema(sMistSubmitGate, 1);
        return 0;
    }
    return 1;
}

void PspAudioMe_PrepareExit(void) {
    u32 start;

    if (sMistSubmitGate < 0 || sceKernelWaitSema(sMistSubmitGate, 1, NULL) < 0) {
        return;
    }
    sMistExiting = 1;
    sceKernelSignalSema(sMistSubmitGate, 1);

    start = sceKernelGetSystemTimeLow();
    while (sMeState == PSP_AUDIO_ME_RUN && !psp_audio_mist_finished()) {
        if ((sceKernelGetSystemTimeLow() - start) >= PSP_AUDIO_ME_TIMEOUT_US) {
            break;
        }
        sceKernelDelayThread(PSP_AUDIO_ME_POLL_US);
    }
}

static int psp_audio_mist_firmware_table(void* arg) {
    (void) arg;
    return meCoreGetTableIdFromWitnessWord();
}

static int psp_audio_mist_probe(void) {
    MistTrigger probe = { PSP_AUDIO_MIST_SYSCALL, NULL };
    u32 start;
    int result;

    sMistCompleted = 0;
    __asm__ volatile("sync" ::: "memory");
    result = meMistTrigger(&probe);
    if (result < 0) {
        return result;
    }

    start = sceKernelGetSystemTimeLow();
    for (;;) {
        if (sMistSuspending) {
            return -2;
        }
        if (psp_audio_mist_finished()) {
            return 0;
        }
        if ((sceKernelGetSystemTimeLow() - start) >= PSP_AUDIO_ME_TIMEOUT_US) {
            return -2;
        }
        sceKernelDelayThread(PSP_AUDIO_ME_POLL_US);
    }
}

static int psp_audio_mist_boot(void) {
    MistInjector injector = {
        PSP_AUDIO_MIST_SYSCALL, CACHED_KERNEL_MASK | (u32) (uintptr_t) PspAudioMe_MistEntry
    };
    u32 generation;
    int result;

    if (!sMistPowerCallbackReady) {
        return -1;
    }
    sMistSubmitGate = sceKernelCreateSema("sf64_mist_submit", 0, 1, 1, NULL);
    if (sMistSubmitGate < 0 || !psp_audio_mist_lock()) {
        return -1;
    }

    generation = sMistResumeGeneration;
    sceKernelDcacheWritebackAll();
    result = meMistInit();
    if (result >= 0) {
        sMistFirmwareTable = meMistCall(psp_audio_mist_firmware_table, NULL);
        if (sMistFirmwareTable == ME_CORE_T2_IMG_TABLE || sMistFirmwareTable == ME_CORE_IMG_TABLE) {
            sceKernelDcacheWritebackRange(&meCoreSystemTable, sizeof(meCoreSystemTable));
            meMistInjectSyscall(&injector);
            result = psp_audio_mist_probe();
            if (result >= 0) {
                sMistValidatedResume = generation;
            }
        } else {
            result = -1;
        }
    }
    psp_audio_mist_unlock();
    return result;
}

static int psp_audio_mist_resume(void) {
    u32 generation;
    int result;

    if (!psp_audio_mist_lock_gate()) {
        return 0;
    }

    // probe the retained entry without refreshing the firmware
    generation = sMistResumeGeneration;
    result = meMistCall(psp_audio_mist_firmware_table, NULL) == sMistFirmwareTable
                 ? psp_audio_mist_probe() : -1;
    if (result >= 0 && !sMistSuspending && generation == sMistResumeGeneration) {
        if (sMistVme == MIST_VME_VERIFIED) sMistVme = MIST_VME_UNCHECKED;
        sMeInvalidateMixer = 1;
        meLibSync();
        sMistValidatedResume = generation;
    }
    psp_audio_mist_unlock();
    sceKernelSignalSema(sMistSubmitGate, 1);
    return result;
}
#else
#if !PSP_AUDIO_PROFILE && !PSP_AUDIO_VME
static int psp_audio_me_init_envelope(PspAudioEnvelope* storage) {
    if (!envelope_mapper_ready()) return 0;

    meLibExceptionHandlerInit(0);
    vmeLibEnable();
    vmeLibConfigTransfer(0);
    envelope_contexts(storage->ctx, Length);
    return 1;
}
#endif

__attribute__((noinline, aligned(4))) void meLibOnProcess(void) {
    PspAudioEnvelope* envelope = NULL;
#if !PSP_AUDIO_PROFILE && !PSP_AUDIO_VME
    // Keep transfer destinations reserved for the worker lifetime even on timeout
    PspAudioEnvelope storage __attribute__((aligned(64)));
    storage.failure = 0;
    storage.count = 0;
#endif
    while (sMeState == PSP_AUDIO_ME_BOOTING) {
        meLibDelayPipeline();
    }
    if (sMeState != PSP_AUDIO_ME_RELEASE) psp_audio_me_exit(PSP_AUDIO_ME_HALTED);

    // Only a submitted job may touch the mixer
    sMeState = PSP_AUDIO_ME_IDLE;
    meLibSync();

    while (sMeState != PSP_AUDIO_ME_STOP) {
        if (sMeState == PSP_AUDIO_ME_RUN) {
            const Acmd* commands = (const Acmd*) (uintptr_t) sMeCommands;
            s32 commandCount = (s32) sMeCommandCount;

            psp_audio_me_prepare_mix(commands, commandCount);
#if !PSP_AUDIO_PROFILE && !PSP_AUDIO_VME
            if (storage.failure) {
                envelope = NULL;
            } else if (!envelope) {
                if (psp_audio_me_init_envelope(&storage)) envelope = &storage;
                else storage.failure = 1;
            }
#endif
            psp_audio_me_mix(commands, commandCount, envelope);
            meLibSync();
            sMeState = PSP_AUDIO_ME_IDLE;
            meLibSync();
            if (sMeCompletionEnabled) {
                meLibSendExternalSoftInterrupt();
            }
#if PSP_AUDIO_VME
        } else if (sMeState == PSP_AUDIO_ME_VME_SMOKE) {
            sMeResult = psp_audio_me_vme_smoke();
            sMeState = PSP_AUDIO_ME_IDLE;
            meLibSync();
            if (sMeCompletionEnabled) {
                meLibSendExternalSoftInterrupt();
            }
#endif
        } else {
            // Back off idle ME polls to reduce 111 MHz DDR bus contention
            u32 n = 64;
            __asm__ volatile(
                "1:\n\t"
                "addiu %0, %0, -1\n\t"
                "bnez %0, 1b\n\t"
                "nop\n\t"
                : "+r"(n)
                :
                : "memory"
            );
        }
    }

    psp_audio_me_exit(PSP_AUDIO_ME_HALTED);
}
#endif

static int psp_audio_me_retire(int error) {
    if (sWorker != ME_RETIRED) {
        sWorker = ME_RETIRED;
        sWorkerError = error;
    }
    return sWorkerError;
}

int PspAudioMe_Boot(void) {
    if (sWorker == ME_RETIRED) return sWorkerError;
    if (sWorker != ME_COLD) {
        if (sMeExit || sMeState == PSP_AUDIO_ME_STOP) return psp_audio_me_retire(-2);
        return sBootResult;
    }

    sMeCommands = 0;
    sMeCommandCount = 0;
    sMeResult = 0;
    sMeExit = 0;
    sMeCompletionEnabled = 0;
    sMeInvalidateMixer = 0;
    sMixerOnMe = 0;
#if PSP_AUDIO_ME_MIST
#if !PSP_AUDIO_PROFILE
    // keep the vme transfer targets below extended ram
    if ((uintptr_t) &sMistEnvelope + sizeof(sMistEnvelope) <= 0x0a000000u) {
        sMistVme = MIST_VME_UNCHECKED;
    } else
#endif
    {
        sMistVme = MIST_VME_DISABLED;
    }
#endif
#if PSP_AUDIO_VME
    sVmeState = PSP_AUDIO_VME_UNINITIALIZED;
    sVmeCheckpoint = 0;
    sVmeTimedOut = 0;
#if PSP_AUDIO_VME_VALIDATE
    sVmeMixCalls = 0;
    sVmeMixSamples = 0;
    sVmeMixMismatches = 0;
    sVmeMixFirstIndex = (u32) -1;
    sVmeMixInput = 0;
    sVmeMixOldOutput = 0;
    sVmeMixGain = 0;
    sVmeMixExpected = 0;
    sVmeMixActual = 0;
    sVmeFilterRuns = 0;
    sVmeFilterOutputs = 0;
    sVmeFilterMismatches = 0;
    sVmeFilterFirstCase = (u32) -1;
    sVmeFilterFirstIndex = (u32) -1;
    sVmeFilterExpected = 0;
    sVmeFilterActual = 0;
    sVmeResampleRuns = 0;
    sVmeResampleProducts = 0;
    sVmeResampleMismatches = 0;
    sVmeResampleFirstLane = (u32) -1;
    sVmeResampleFirstIndex = (u32) -1;
    sVmeResampleInput = 0;
    sVmeResampleCoefficient = 0;
    sVmeResampleExpected = 0;
    sVmeResampleActual = 0;
    sVmeResampleCommands = 0;
    sVmeResampleOutputs = 0;
    sVmeResamplePairMismatches = 0;
    sVmeResampleOutputMismatches = 0;
    sVmeResampleStateMismatches = 0;
    sVmeResampleSkipped = 0;
    sVmeResampleFirstOutputIndex = (u32) -1;
    sVmeResampleOutputExpected = 0;
    sVmeResampleOutputActual = 0;
    sVmeResampleFirstPairIndex = (u32) -1;
    sVmeResamplePair01Expected = 0;
    sVmeResamplePair01Actual = 0;
    sVmeResamplePair23Expected = 0;
    sVmeResamplePair23Actual = 0;
    sVmeResampleFirstStateIndex = (u32) -1;
    sVmeResampleStateExpected = 0;
    sVmeResampleStateActual = 0;
#endif
#endif
    sMeState = PSP_AUDIO_ME_BOOTING;
    meLibSync();

    sWorker = ME_STARTING;
#if PSP_AUDIO_ME_MIST
    sBootResult = psp_audio_mist_boot();
    if (sBootResult < 0) return psp_audio_me_retire(sBootResult);
    sMeState = PSP_AUDIO_ME_IDLE;
    meLibSync();
#else
    sBootResult = meLibDefaultInit();
    if (sBootResult != ME_CORE_T2_IMG_TABLE && sBootResult != ME_CORE_IMG_TABLE) {
        return psp_audio_me_retire(sBootResult < 0 ? sBootResult : -1);
    }
#endif
    return sBootResult;
}

int PspAudioMe_Init(void) {
#if !PSP_AUDIO_ME_MIST
    u32 start;
#endif
    int result = PspAudioMe_Boot();

    if (result < 0) return result;
    if (sWorker == ME_AVAILABLE) return 0;
#if !PSP_AUDIO_ME_MIST
    if (sMeState != PSP_AUDIO_ME_BOOTING) return psp_audio_me_retire(-1);

    psp_audio_me_enable_completion();
    sMeState = PSP_AUDIO_ME_RELEASE;
    meLibSync();
    start = sceKernelGetSystemTimeLow();
    while (sMeState == PSP_AUDIO_ME_RELEASE && !sMeExit) {
        if ((sceKernelGetSystemTimeLow() - start) >= PSP_AUDIO_ME_TIMEOUT_US) {
            sMeState = PSP_AUDIO_ME_STOP;
            meLibSync();
            return psp_audio_me_retire(-1);
        }
        sceKernelDelayThread(PSP_AUDIO_ME_POLL_US);
    }
    if (sMeExit || sMeState != PSP_AUDIO_ME_IDLE) return psp_audio_me_retire(-2);

#if PSP_AUDIO_VME
    psp_audio_me_drain_completion();
    sMeResult = 0;
    sMeState = PSP_AUDIO_ME_VME_SMOKE;
    meLibSync();
    start = sceKernelGetSystemTimeLow();
    while (!sMeExit && sMeState == PSP_AUDIO_ME_VME_SMOKE) {
        if ((sceKernelGetSystemTimeLow() - start) >= PSP_AUDIO_ME_TIMEOUT_US) {
            meLibEmitSoftwareInterrupt();
            sVmeTimedOut = 1;
            return psp_audio_me_retire(-4);
        }
        sceKernelDelayThread(PSP_AUDIO_ME_POLL_US);
    }
    if (sMeExit || sMeState != PSP_AUDIO_ME_IDLE) {
        sVmeTimedOut = 1;
        return psp_audio_me_retire(-4);
    }
#endif
#endif
    sWorker = ME_AVAILABLE;
    return 0;
}

int PspAudioMe_IsActive(void) {
    u32 state = sMeState;
#if PSP_AUDIO_ME_MIST
    if (!psp_audio_mist_ready()) return 0;
#endif
    return sWorker == ME_AVAILABLE && !sMeExit &&
           (state == PSP_AUDIO_ME_IDLE || state == PSP_AUDIO_ME_RUN);
}

static s32 psp_audio_me_is_running(void) {
    return !sMeExit && sMeState == PSP_AUDIO_ME_RUN;
}

static void psp_audio_me_wait(PspAudioProfileWaitReason reason) {
#if PSP_AUDIO_PROFILE
    u32 waitStart;
    s32 blocked;
#endif

#if !PSP_AUDIO_PROFILE
    (void) reason;
#endif

    if (!sPending
#if !PSP_AUDIO_ME_MIST
        || (sWorker == ME_RETIRED && psp_audio_me_is_running())
#endif
    ) {
        return;
    }

#if PSP_AUDIO_PROFILE
    blocked = psp_audio_me_is_running();
    waitStart = sceKernelGetSystemTimeLow();
#endif

#if PSP_AUDIO_ME_MIST
    for (;;) {
        if (sMistSuspending) {
            return;
        }
        if (psp_audio_mist_finished()) {
            break;
        }
        if ((sceKernelGetSystemTimeLow() - sPendingStart) >= PSP_AUDIO_ME_TIMEOUT_US) {
#if PSP_LOG_ENABLED
            if (sWorker == ME_AVAILABLE) {
                PspPlatform_LogLine("[psp-audio] MIST completion timed out");
            }
#endif
            sLastError = psp_audio_me_retire(-2);
            psp_audio_mist_unlock();
            // keep buffers reserved until the firmware confirms completion
            return;
        }
        sceKernelDelayThread(PSP_AUDIO_ME_POLL_US);
    }
    sMeState = PSP_AUDIO_ME_IDLE;
#else
    while (psp_audio_me_is_running()) {
        if (sCompletionReady) {
            u32 elapsed = sceKernelGetSystemTimeLow() - sPendingStart;
            SceUInt timeout;

            if (elapsed >= PSP_AUDIO_ME_TIMEOUT_US) {
                break;
            }
            timeout = PSP_AUDIO_ME_TIMEOUT_US - elapsed;
            sceKernelWaitSema(sCompletionSema, 1, &timeout);
            continue;
        }
        if ((sceKernelGetSystemTimeLow() - sPendingStart) >= PSP_AUDIO_ME_TIMEOUT_US) {
            break;
        }
        sceKernelDelayThread(PSP_AUDIO_ME_POLL_US);
    }

    if (psp_audio_me_is_running()) {
        u32 interruptStart;

#if PSP_AUDIO_VME_BENCH
        PspPlatform_ReportAudioVmeEnvRuns();
#endif
        psp_audio_me_retire(-2);
        meLibEmitSoftwareInterrupt();
        interruptStart = sceKernelGetSystemTimeLow();
        while (psp_audio_me_is_running() &&
               ((sceKernelGetSystemTimeLow() - interruptStart) < PSP_AUDIO_ME_INTERRUPT_TIMEOUT_US)) {
            if (sCompletionReady) {
                SceUInt timeout = PSP_AUDIO_ME_INTERRUPT_TIMEOUT_US;

                sceKernelWaitSema(sCompletionSema, 1, &timeout);
            } else {
                sceKernelDelayThread(PSP_AUDIO_ME_POLL_US);
            }
        }
    }

    // A fault can leave dirty mixer state even when the worker has stopped
    if (sMeState != PSP_AUDIO_ME_IDLE && sMeExit != PSP_AUDIO_ME_HALTED) {
        sLastError = psp_audio_me_retire(-2);
        return;
    }
#endif
    meLibSync();
    PspAudioProfile_RecordCompletion(sceKernelGetSystemTimeLow() - sPendingStart);
    psp_audio_me_invalidate_writes();
    if (!sMeExit && sWorker == ME_AVAILABLE) {
        sLastError = (s32) sMeResult;
    } else {
        sLastError = -2;
    }
    if (sLastError < 0) {
        psp_audio_me_retire(sLastError);
        psp_audio_me_invalidate_range_cpu(PspAudioMixer_GetStateAddress(), PspAudioMixer_GetStateSize());
        sMixerOnMe = 0;
    }
    sPending = 0;
#if PSP_AUDIO_ME_MIST
    psp_audio_mist_unlock();
#endif
#if PSP_AUDIO_PROFILE
    PspAudioProfile_RecordWait(reason, blocked,
                               sceKernelGetSystemTimeLow() - waitStart);
    PspAudioProfile_Report();
#endif
}

// The audio scheduler transfers mixer ownership after pending ME work completes
static int psp_audio_me_handover(int enabled, PspAudioProfileWaitReason reason) {
    psp_audio_me_wait(reason);
    if (sPending || psp_audio_me_is_running()) return 0;
#if PSP_AUDIO_VME
    if (!sMeExit && sMeState == PSP_AUDIO_ME_VME_SMOKE) return 0;
#endif
#if PSP_AUDIO_ME_MIST
    if (enabled && sWorker == ME_AVAILABLE && sMistValidatedResume != sMistResumeGeneration) {
        int result = psp_audio_mist_resume();

        if (result < 0) {
            psp_audio_me_retire(result);
#if PSP_LOG_ENABLED
            PspPlatform_LogLine("[psp-audio] MIST resume probe failed, using Allegrex");
#endif
        }
    }
    enabled = enabled && PspAudioMe_IsActive();
#else
    if (sWorker == ME_AVAILABLE && !PspAudioMe_IsActive()) psp_audio_me_retire(-2);
    if (sWorker != ME_AVAILABLE) enabled = 0;
#endif
    if (enabled && !sMixerOnMe) {
        psp_audio_me_writeback_range_cpu(PspAudioMixer_GetStateAddress(), PspAudioMixer_GetStateSize());
        sMeInvalidateMixer = 1;
        meLibSync();
        sMixerOnMe = 1;
    } else if (!enabled && sMixerOnMe) {
        psp_audio_me_invalidate_range_cpu(PspAudioMixer_GetStateAddress(), PspAudioMixer_GetStateSize());
        sMixerOnMe = 0;
    }
    return 1;
}

int PspAudioMe_SetAsync(int enabled) {
    return psp_audio_me_handover(enabled, PSP_AUDIO_PROFILE_WAIT_PUBLIC);
}

void PspAudioMe_Submit(const Acmd* commands, s32 commandCount) {
    if ((commands == NULL) || (commandCount <= 0)) {
        return;
    }

    if (!psp_audio_me_handover(1, PSP_AUDIO_PROFILE_WAIT_SUBMIT)) return;
#if PSP_AUDIO_ME_MIST
    if (sMixerOnMe && !psp_audio_mist_begin_submit()) {
        if (!psp_audio_me_handover(0, PSP_AUDIO_PROFILE_WAIT_SUBMIT)) return;
    }
#endif
    if (!sMixerOnMe) {
        PspAudioProfile_RecordFallback();
        sLastError = PspAudioMixer_ExecuteCommandList(commands, commandCount);
        if ((sLastError == 0) && !PspAudioMixer_ValidateState()) {
            sLastError = -3;
        }
        return;
    }

    psp_audio_me_collect_ranges(commands, commandCount);
    psp_audio_me_writeback_inputs();
#if PSP_AUDIO_ME_MIST
    sMistCompleted = 0;
#else
    psp_audio_me_drain_completion();
#endif
    sMeCommands = (u32) (uintptr_t) commands;
    sMeCommandCount = commandCount;
    sMeResult = 0;
    sPendingCommandCount = commandCount;
    sPendingStart = sceKernelGetSystemTimeLow();
    sPending = 1;
    meLibSync();
    sMeState = PSP_AUDIO_ME_RUN;
#if PSP_AUDIO_ME_MIST
    {
        MistTrigger trigger = { PSP_AUDIO_MIST_SYSCALL, (void*) commands };

        __asm__ volatile("sync" ::: "memory");
        if (meMistTrigger(&trigger) < 0) {
            psp_audio_me_retire(-2);
        }
        sceKernelSignalSema(sMistSubmitGate, 1);
    }
#else
    meLibSync();
#endif
}

int PspAudioMe_GetLastError(void) {
    return sLastError;
}

void PspAudioMe_GetVmeSmokeResult(PspAudioVmeSmokeResult* result) {
    if (result == NULL) {
        return;
    }
#if PSP_AUDIO_VME
    result->state = sVmeTimedOut ? PSP_AUDIO_VME_FAULT : (PspAudioVmeState) sVmeState;
    result->checkpoint = sVmeCheckpoint;
    result->runs = sVmeRuns;
    result->samples = sVmeSamples;
    result->mismatches = sVmeMismatches;
    result->firstIndex = (s32) sVmeFirstIndex;
    result->input = (s32) sVmeInput;
    result->factor = (s32) sVmeFactor;
    result->expected = (s32) sVmeExpected;
    result->actual = (s32) sVmeActual;
#else
    result->state = PSP_AUDIO_VME_DISABLED;
    result->checkpoint = 0;
    result->runs = 0;
    result->samples = 0;
    result->mismatches = 0;
    result->firstIndex = -1;
    result->input = 0;
    result->factor = 0;
    result->expected = 0;
    result->actual = 0;
#endif
}

void PspAudioMe_GetVmeMixResult(PspAudioVmeMixResult* result) {
    if (result == NULL) {
        return;
    }
#if PSP_AUDIO_VME_VALIDATE
    result->calls = sVmeMixCalls;
    result->samples = sVmeMixSamples;
    result->mismatches = sVmeMixMismatches;
    result->firstIndex = (s32) sVmeMixFirstIndex;
    result->input = (s32) sVmeMixInput;
    result->oldOutput = (s32) sVmeMixOldOutput;
    result->gain = (s32) sVmeMixGain;
    result->expected = (s32) sVmeMixExpected;
    result->actual = (s32) sVmeMixActual;
#else
    result->calls = 0;
    result->samples = 0;
    result->mismatches = 0;
    result->firstIndex = -1;
    result->input = 0;
    result->oldOutput = 0;
    result->gain = 0;
    result->expected = 0;
    result->actual = 0;
#endif
}

void PspAudioMe_GetVmeFilterResult(PspAudioVmeFilterResult* result) {
    if (result == NULL) {
        return;
    }
#if PSP_AUDIO_VME_VALIDATE
    result->runs = sVmeFilterRuns;
    result->outputs = sVmeFilterOutputs;
    result->mismatches = sVmeFilterMismatches;
    result->firstCase = (s32) sVmeFilterFirstCase;
    result->firstIndex = (s32) sVmeFilterFirstIndex;
    result->expected = (s32) sVmeFilterExpected;
    result->actual = (s32) sVmeFilterActual;
#else
    result->runs = 0;
    result->outputs = 0;
    result->mismatches = 0;
    result->firstCase = -1;
    result->firstIndex = -1;
    result->expected = 0;
    result->actual = 0;
#endif
}

void PspAudioMe_GetVmeAdpcmAuditResult(
    PspAudioVmeAdpcmAuditResult* result) {
    if (result == NULL) {
        return;
    }
#if PSP_AUDIO_VME_VALIDATE
    {
        volatile PspAudioVmeAdpcmAuditResult* source =
            PSP_AUDIO_VME_ADPCM_AUDIT_STATS;

        result->runs = source->runs;
        result->vectors = source->vectors;
        result->mismatches = source->mismatches;
        result->firstCase = source->firstCase;
        result->firstTerms = source->firstTerms;
        result->termRuns = source->termRuns;
        result->termMismatches = source->termMismatches;
        result->firstTermCount = source->firstTermCount;
        result->firstTermExpected = source->firstTermExpected;
        result->firstTermActual = source->firstTermActual;
        result->minAccumulator = source->minAccumulator;
        result->maxAccumulator = source->maxAccumulator;
        result->firstWideAccumulator = source->firstWideAccumulator;
        result->firstScalarAccumulator = source->firstScalarAccumulator;
        result->firstExpected = source->firstExpected;
        result->firstActualRaw = source->firstActualRaw;
        result->firstActual = source->firstActual;
        result->explicitRuns = source->explicitRuns;
        result->explicitMismatches = source->explicitMismatches;
        result->firstExplicitCase = source->firstExplicitCase;
        result->firstExplicitExpected = source->firstExplicitExpected;
        result->firstExplicitRaw = source->firstExplicitRaw;
        result->firstExplicitActual = source->firstExplicitActual;
    }
#else
    result->runs = 0;
    result->vectors = 0;
    result->mismatches = 0;
    result->firstCase = -1;
    result->firstTerms = 0;
    result->termRuns = 0;
    result->termMismatches = 0;
    result->firstTermCount = -1;
    result->firstTermExpected = 0;
    result->firstTermActual = 0;
    result->minAccumulator = 0;
    result->maxAccumulator = 0;
    result->firstWideAccumulator = 0;
    result->firstScalarAccumulator = 0;
    result->firstExpected = 0;
    result->firstActualRaw = 0;
    result->firstActual = 0;
    result->explicitRuns = 0;
    result->explicitMismatches = 0;
    result->firstExplicitCase = -1;
    result->firstExplicitExpected = 0;
    result->firstExplicitRaw = 0;
    result->firstExplicitActual = 0;
#endif
}

void PspAudioMe_GetVmeAdpcmHandoffResult(
    PspAudioVmeAdpcmHandoffResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
#if PSP_AUDIO_VME_BENCH
    {
        volatile u32* in =
            (volatile u32*) PSP_AUDIO_VME_ADPCM_HANDOFF_STATS;

        for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
            out[i] = in[i];
        }
    }
#else
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
#endif
}

void PspAudioMe_GetVmeResampleResult(PspAudioVmeResampleResult* result) {
    if (result == NULL) {
        return;
    }
#if PSP_AUDIO_VME_VALIDATE
    result->runs = sVmeResampleRuns;
    result->products = sVmeResampleProducts;
    result->mismatches = sVmeResampleMismatches;
    result->firstLane = (s32) sVmeResampleFirstLane;
    result->firstIndex = (s32) sVmeResampleFirstIndex;
    result->input = (s32) sVmeResampleInput;
    result->coefficient = (s32) sVmeResampleCoefficient;
    result->expected = (s32) sVmeResampleExpected;
    result->actual = (s32) sVmeResampleActual;
    result->commands = sVmeResampleCommands;
    result->outputs = sVmeResampleOutputs;
    result->pairMismatches = sVmeResamplePairMismatches;
    result->outputMismatches = sVmeResampleOutputMismatches;
    result->stateMismatches = sVmeResampleStateMismatches;
    result->skipped = sVmeResampleSkipped;
    result->firstOutputIndex = (s32) sVmeResampleFirstOutputIndex;
    result->outputExpected = (s32) sVmeResampleOutputExpected;
    result->outputActual = (s32) sVmeResampleOutputActual;
    result->firstPairIndex = (s32) sVmeResampleFirstPairIndex;
    result->pair01Expected = (s32) sVmeResamplePair01Expected;
    result->pair01Actual = (s32) sVmeResamplePair01Actual;
    result->pair23Expected = (s32) sVmeResamplePair23Expected;
    result->pair23Actual = (s32) sVmeResamplePair23Actual;
    result->firstStateIndex = (s32) sVmeResampleFirstStateIndex;
    result->stateExpected = (s32) sVmeResampleStateExpected;
    result->stateActual = (s32) sVmeResampleStateActual;
#else
    result->runs = 0;
    result->products = 0;
    result->mismatches = 0;
    result->firstLane = -1;
    result->firstIndex = -1;
    result->input = 0;
    result->coefficient = 0;
    result->expected = 0;
    result->actual = 0;
    result->commands = 0;
    result->outputs = 0;
    result->pairMismatches = 0;
    result->outputMismatches = 0;
    result->stateMismatches = 0;
    result->skipped = 0;
    result->firstOutputIndex = -1;
    result->outputExpected = 0;
    result->outputActual = 0;
    result->firstPairIndex = -1;
    result->pair01Expected = 0;
    result->pair01Actual = 0;
    result->pair23Expected = 0;
    result->pair23Actual = 0;
    result->firstStateIndex = -1;
    result->stateExpected = 0;
    result->stateActual = 0;
#endif
}

void PspAudioMe_RecordScalarMix(u32 samples, u32 ticks) {
#if PSP_AUDIO_VME_BENCH
    if ((sVmeBenchLastRow == NULL) ||
        (sVmeBenchLastRow->samples != samples)) {
        return;
    }
    sVmeBenchLastRow->scalarCalls++;
    sVmeBenchLastRow->scalarTicks +=
        ticks > sVmeBenchReadOverhead ? ticks - sVmeBenchReadOverhead : 0;
    sVmeBenchLastRow = NULL;
#else
    (void) samples;
    (void) ticks;
#endif
}

void PspAudioMe_GetVmeBenchRow(u32 index, PspAudioVmeBenchRow* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
#if PSP_AUDIO_VME_BENCH
    if (index < PSP_AUDIO_VME_BENCH_ROWS) {
        volatile u32* in = (volatile u32*) &PSP_AUDIO_VME_BENCH_STATS[index];

        for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
            out[i] = in[i];
        }
        return;
    }
#else
    (void) index;
#endif
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}

void PspAudioMe_GetVmeResampleBenchResult(
    PspAudioVmeResampleBenchResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
#if PSP_AUDIO_VME_BENCH
    {
        volatile u32* in =
            (volatile u32*) PSP_AUDIO_VME_RESAMPLE_BENCH_STATS;

        for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
            out[i] = in[i];
        }
    }
#else
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
#endif
}

void PspAudioMe_GetVmeResampleBatchBenchResult(
    PspAudioVmeResampleBenchResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
#if PSP_AUDIO_VME_BENCH
    {
        volatile u32* in =
            (volatile u32*) PSP_AUDIO_VME_RESAMPLE_BATCH_BENCH_STATS;

        for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
            out[i] = in[i];
        }
    }
#else
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
#endif
}

void PspAudioMe_GetVmeResampleDmacBenchResult(
    PspAudioVmeResampleBenchResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
#if PSP_AUDIO_VME_BENCH
    {
        volatile u32* in =
            (volatile u32*) PSP_AUDIO_VME_RESAMPLE_DMAC_BENCH_STATS;

        for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
            out[i] = in[i];
        }
    }
#else
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
#endif
}

void PspAudioMe_GetVmeEnvBenchResult(
    u32 index, PspAudioVmeEnvBenchResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
#if PSP_AUDIO_VME_BENCH
    if (index < PSP_AUDIO_VME_ENV_BENCH_CASES) {
        volatile u32* in =
            (volatile u32*) &PSP_AUDIO_VME_ENV_BENCH_STATS[index];

        for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
            out[i] = in[i];
        }
        return;
    }
#else
    (void) index;
#endif
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}

void PspAudioMe_GetVmeTransportBenchResult(
    u32 index, PspAudioVmeTransportBenchResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
#if PSP_AUDIO_VME_BENCH
    if (index < PSP_AUDIO_VME_TRANSPORT_BENCH_CASES) {
        volatile u32* in = (volatile u32*)
            &PSP_AUDIO_VME_TRANSPORT_BENCH_STATS[index];

        for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
            out[i] = in[i];
        }
        return;
    }
#else
    (void) index;
#endif
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}

void PspAudioMe_GetVmeEnvBoundaryBenchResult(
    PspAudioVmeEnvBoundaryBenchResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
#if PSP_AUDIO_VME_BENCH
    {
        volatile u32* in =
            (volatile u32*) PSP_AUDIO_VME_ENV_BOUNDARY_BENCH_STATS;

        for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
            out[i] = in[i];
        }
    }
#else
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
#endif
}

void PspAudioMe_GetVmeEnvPipelineResult(
    PspAudioVmeEnvPipelineResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
#if PSP_AUDIO_VME_BENCH
    {
        volatile u32* in =
            (volatile u32*) PSP_AUDIO_VME_ENV_PIPELINE_STATS;

        for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
            out[i] = in[i];
        }
    }
#else
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
#endif
}

void PspAudioMe_GetVmeEnvRampResult(PspAudioVmeEnvRampResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
#if PSP_AUDIO_VME_BENCH
    {
        volatile u32* in =
            (volatile u32*) PSP_AUDIO_VME_ENV_RAMP_STATS;

        for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
            out[i] = in[i];
        }
    }
#else
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
#endif
}

void PspAudioMe_GetVmeResidentTailResult(
    PspAudioVmeResidentTailResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
#if PSP_AUDIO_VME_BENCH
    {
        volatile u32* in =
            (volatile u32*) PSP_AUDIO_VME_RESIDENT_TAIL_STATS;

        for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
            out[i] = in[i];
        }
    }
#else
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
#endif
}

void PspAudioMe_GetVmeEnvRunResult(PspAudioVmeEnvRunResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
#if PSP_AUDIO_VME_BENCH
    {
        volatile u32* in = (volatile u32*) PSP_AUDIO_VME_ENV_RUN_STATS;

        for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
            out[i] = in[i];
        }
    }
#else
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
#endif
}


#else

static s32 sLastError;

int PspAudioMe_Boot(void) {
    return 0;
}

int PspAudioMe_Init(void) {
    return 0;
}

int PspAudioMe_SetAsync(int enabled) {
    (void) enabled;
    return 1;
}

void PspAudioMe_Submit(const Acmd* commands, s32 commandCount) {
#if PSP_AUDIO
    if ((commands == NULL) || (commandCount <= 0)) {
        return;
    }
    PspAudioProfile_RecordFallback();
    sLastError = PspAudioMixer_ExecuteCommandList(commands, commandCount);
    if ((sLastError == 0) && !PspAudioMixer_ValidateState()) {
        sLastError = -3;
    }
#else
    (void) commands;
    (void) commandCount;
#endif
}

int PspAudioMe_IsActive(void) {
    return 0;
}

int PspAudioMe_GetLastError(void) {
    return sLastError;
}

u32 PspAudioMe_BenchReadCount(void) {
    return 0;
}

int PspAudioMe_ValidateVmeMix(u16 count, s16 gain, const s16* input,
                              const s16* output) {
    (void) count;
    (void) gain;
    (void) input;
    (void) output;
    return 0;
}

int PspAudioMe_ValidateVmeResample(u32 count, const s16* inputs,
                                   const s16* coefficients,
                                   const s16* output,
                                   const s16* expectedState,
                                   const s16* actualState,
                                   u32 prepareTicks, u32 scalarTicks) {
    (void) count;
    (void) inputs;
    (void) coefficients;
    (void) output;
    (void) expectedState;
    (void) actualState;
    (void) prepareTicks;
    (void) scalarTicks;
    return 0;
}

void PspAudioMe_GetVmeSmokeResult(PspAudioVmeSmokeResult* result) {
    if (result == NULL) {
        return;
    }
    result->state = PSP_AUDIO_VME_DISABLED;
    result->checkpoint = 0;
    result->runs = 0;
    result->samples = 0;
    result->mismatches = 0;
    result->firstIndex = -1;
    result->input = 0;
    result->factor = 0;
    result->expected = 0;
    result->actual = 0;
}

void PspAudioMe_GetVmeMixResult(PspAudioVmeMixResult* result) {
    if (result == NULL) {
        return;
    }
    result->calls = 0;
    result->samples = 0;
    result->mismatches = 0;
    result->firstIndex = -1;
    result->input = 0;
    result->oldOutput = 0;
    result->gain = 0;
    result->expected = 0;
    result->actual = 0;
}

void PspAudioMe_GetVmeFilterResult(PspAudioVmeFilterResult* result) {
    if (result == NULL) {
        return;
    }
    result->runs = 0;
    result->outputs = 0;
    result->mismatches = 0;
    result->firstCase = -1;
    result->firstIndex = -1;
    result->expected = 0;
    result->actual = 0;
}

void PspAudioMe_GetVmeAdpcmAuditResult(
    PspAudioVmeAdpcmAuditResult* result) {
    if (result == NULL) {
        return;
    }
    result->runs = 0;
    result->vectors = 0;
    result->mismatches = 0;
    result->firstCase = -1;
    result->firstTerms = 0;
    result->termRuns = 0;
    result->termMismatches = 0;
    result->firstTermCount = -1;
    result->firstTermExpected = 0;
    result->firstTermActual = 0;
    result->minAccumulator = 0;
    result->maxAccumulator = 0;
    result->firstWideAccumulator = 0;
    result->firstScalarAccumulator = 0;
    result->firstExpected = 0;
    result->firstActualRaw = 0;
    result->firstActual = 0;
    result->explicitRuns = 0;
    result->explicitMismatches = 0;
    result->firstExplicitCase = -1;
    result->firstExplicitExpected = 0;
    result->firstExplicitRaw = 0;
    result->firstExplicitActual = 0;
}

void PspAudioMe_BenchmarkAdpcmHandoff(
    const s16* pcm, u32 samples, const s16* state, u32 decodeTicks) {
    (void) pcm;
    (void) samples;
    (void) state;
    (void) decodeTicks;
}

void PspAudioMe_GetVmeAdpcmHandoffResult(
    PspAudioVmeAdpcmHandoffResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}

void PspAudioMe_GetVmeResampleResult(PspAudioVmeResampleResult* result) {
    if (result == NULL) {
        return;
    }
    result->runs = 0;
    result->products = 0;
    result->mismatches = 0;
    result->firstLane = -1;
    result->firstIndex = -1;
    result->input = 0;
    result->coefficient = 0;
    result->expected = 0;
    result->actual = 0;
    result->commands = 0;
    result->outputs = 0;
    result->pairMismatches = 0;
    result->outputMismatches = 0;
    result->stateMismatches = 0;
    result->skipped = 0;
    result->firstOutputIndex = -1;
    result->outputExpected = 0;
    result->outputActual = 0;
    result->firstPairIndex = -1;
    result->pair01Expected = 0;
    result->pair01Actual = 0;
    result->pair23Expected = 0;
    result->pair23Actual = 0;
    result->firstStateIndex = -1;
    result->stateExpected = 0;
    result->stateActual = 0;
}

void PspAudioMe_RecordScalarMix(u32 samples, u32 ticks) {
    (void) samples;
    (void) ticks;
}

void PspAudioMe_GetVmeBenchRow(u32 index, PspAudioVmeBenchRow* result) {
    volatile u32* out;
    u32 i;

    (void) index;
    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}

void PspAudioMe_GetVmeResampleBenchResult(
    PspAudioVmeResampleBenchResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}

void PspAudioMe_GetVmeResampleBatchBenchResult(
    PspAudioVmeResampleBenchResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}

void PspAudioMe_GetVmeResampleDmacBenchResult(
    PspAudioVmeResampleBenchResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}

void PspAudioMe_GetVmeEnvBenchResult(
    u32 index, PspAudioVmeEnvBenchResult* result) {
    volatile u32* out;
    u32 i;

    (void) index;
    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}

void PspAudioMe_GetVmeTransportBenchResult(
    u32 index, PspAudioVmeTransportBenchResult* result) {
    volatile u32* out;
    u32 i;

    (void) index;
    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}

void PspAudioMe_GetVmeEnvBoundaryBenchResult(
    PspAudioVmeEnvBoundaryBenchResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}

void PspAudioMe_GetVmeEnvPipelineResult(
    PspAudioVmeEnvPipelineResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}

void PspAudioMe_GetVmeEnvRampResult(PspAudioVmeEnvRampResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}

void PspAudioMe_GetVmeResidentTailResult(
    PspAudioVmeResidentTailResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}

void PspAudioMe_GetVmeEnvRunResult(PspAudioVmeEnvRunResult* result) {
    volatile u32* out;
    u32 i;

    if (result == NULL) {
        return;
    }
    out = (volatile u32*) result;
    for (i = 0; i < sizeof(*result) / sizeof(u32); i++) {
        out[i] = 0;
    }
}


#endif
