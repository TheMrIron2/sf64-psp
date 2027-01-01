/*
 * Portable scalar N64 audio ABI mixer adapted from HarbourMasters/Starship
 * commit 6202c44356fee70dd23e80a16933b211863d3e2d (CC0-1.0).
 */
#include "sys.h"

#include <macros.h>

#include "src/psp/audio_mixer.h"
#include "src/psp/audio_profile.h"
#include "src/psp/platform.h"
#if defined(TARGET_PSP) && PSP_AUDIO_VME_VALIDATE
#include "src/psp/audio_me.h"
#endif

static void* psp_audio_memset(void* dst, s32 value, size_t size) {
    u8* out = dst;

    while (size-- != 0) {
        *out++ = (u8) value;
    }
    return dst;
}

static void* psp_audio_memcpy(void* dst, const void* src, size_t size) {
    u8* out = dst;
    const u8* in = src;

    while (size-- != 0) {
        *out++ = *in++;
    }
    return dst;
}

static void* psp_audio_memmove(void* dst, const void* src, size_t size) {
    u8* out = dst;
    const u8* in = src;

    if (out < in) {
        while (size-- != 0) {
            *out++ = *in++;
        }
    } else if (out > in) {
        out += size;
        in += size;
        while (size-- != 0) {
            *--out = *--in;
        }
    }
    return dst;
}

#define memset psp_audio_memset
#define memcpy psp_audio_memcpy
#define memmove psp_audio_memmove

#ifndef __clang__
#pragma GCC optimize("unroll-loops")
#endif

#if defined(__SSE2__) || defined(__aarch64__)
#define SSE2_AVAILABLE
#endif

#if defined(__SSE2__)
#include <emmintrin.h>
#elif defined(__aarch64__)
#include "sse2neon.h"
#endif

#ifdef SSE2_AVAILABLE
typedef struct {
    __m128i lo, hi;
} m256i;

static m256i m256i_mul_epi16(__m128i a, __m128i b) {
    m256i res;
    res.lo = _mm_mullo_epi16(a, b);
    res.hi = _mm_mulhi_epi16(a, b);

    m256i ret;
    ret.lo = _mm_unpacklo_epi16(res.lo, res.hi);
    ret.hi = _mm_unpackhi_epi16(res.lo, res.hi);
    return ret;
}

static m256i m256i_add_m256i_epi32(m256i a, m256i b) {
    m256i res;
    res.lo = _mm_add_epi32(a.lo, b.lo);
    res.hi = _mm_add_epi32(a.hi, b.hi);
    return res;
}

static m256i m256i_add_m128i_epi32(m256i a, __m128i b) {
    m256i res;
    res.lo = _mm_add_epi32(a.lo, b);
    res.hi = _mm_add_epi32(a.hi, b);
    return res;
}

static m256i m256i_srai(m256i a, int b) {
    m256i res;
    res.lo = _mm_srai_epi32(a.lo, b);
    res.hi = _mm_srai_epi32(a.hi, b);
    return res;
}

static __m128i m256i_clamp_to_m128i(m256i a) {
    return _mm_packs_epi32(a.lo, a.hi);
}
#endif

#define ROUND_UP_64(v) (((v) + 63) & ~63)
#define ROUND_UP_32(v) (((v) + 31) & ~31)
#define ROUND_UP_16(v) (((v) + 15) & ~15)
#define ROUND_UP_8(v) (((v) + 7) & ~7)
#define ROUND_DOWN_16(v) ((v) & ~0xf)

#define DMEM_BUF_SIZE (0x1B90) // 7056 B
#define DMEM_GUARD_VALUE 0x41554449
#define BUF_U8(a) (rspa.buf + ((a) -0x450))
#define BUF_S16(a) (int16_t*) BUF_U8(a)

#define SAMPLE_RATE 32000 // Adjusted to match the actual sample rate of 32 kHz

typedef struct {
    uint16_t in;
    uint16_t out;
    uint16_t nbytes;

    uint16_t vol[6];
    uint16_t rate[6];
    uint16_t vol_wet;
    uint16_t rate_wet;

    ADPCM_STATE adpcm_loop_state;

    int16_t adpcm_table[8][2][8];

    uint16_t filter_count;
    int16_t filter[8];

    uint32_t guard_before;
    uint8_t buf[DMEM_BUF_SIZE];
    uint32_t guard_after;
    uint8_t cache_pad[20];
} PspAudioMixerState;

static PspAudioMixerState sRspaStorage __attribute__((aligned(64))) = {
    .guard_before = DMEM_GUARD_VALUE,
    .guard_after = DMEM_GUARD_VALUE,
};
static PspAudioMixerState* sRspa = &sRspaStorage;
static s32 sRspaIsolated;
#define rspa (*sRspa)

typedef char PspAudioMixerStateCacheCheck[(sizeof(rspa) % 64) == 0 ? 1 : -1];

void* PspAudioMixer_GetStateAddress(void) {
    return &sRspaStorage;
}

u32 PspAudioMixer_GetStateSize(void) {
    return sizeof(rspa);
}

s32 PspAudioMixer_ValidateState(void) {
    s32 valid = (rspa.guard_before == DMEM_GUARD_VALUE) && (rspa.guard_after == DMEM_GUARD_VALUE);

#if PSP_LOG_ENABLED
    if (!valid) {
        PspPlatform_LogValue("audio mixer guard before", rspa.guard_before);
        PspPlatform_LogValue("audio mixer guard after", rspa.guard_after);
    }
#endif
    rspa.guard_before = DMEM_GUARD_VALUE;
    rspa.guard_after = DMEM_GUARD_VALUE;
    return valid;
}

static int16_t resample_table[64][4] = {
    { 0x0c39, 0x66ad, 0x0d46, 0xffdf }, { 0x0b39, 0x6696, 0x0e5f, 0xffd8 }, { 0x0a44, 0x6669, 0x0f83, 0xffd0 },
    { 0x095a, 0x6626, 0x10b4, 0xffc8 }, { 0x087d, 0x65cd, 0x11f0, 0xffbf }, { 0x07ab, 0x655e, 0x1338, 0xffb6 },
    { 0x06e4, 0x64d9, 0x148c, 0xffac }, { 0x0628, 0x643f, 0x15eb, 0xffa1 }, { 0x0577, 0x638f, 0x1756, 0xff96 },
    { 0x04d1, 0x62cb, 0x18cb, 0xff8a }, { 0x0435, 0x61f3, 0x1a4c, 0xff7e }, { 0x03a4, 0x6106, 0x1bd7, 0xff71 },
    { 0x031c, 0x6007, 0x1d6c, 0xff64 }, { 0x029f, 0x5ef5, 0x1f0b, 0xff56 }, { 0x022a, 0x5dd0, 0x20b3, 0xff48 },
    { 0x01be, 0x5c9a, 0x2264, 0xff3a }, { 0x015b, 0x5b53, 0x241e, 0xff2c }, { 0x0101, 0x59fc, 0x25e0, 0xff1e },
    { 0x00ae, 0x5896, 0x27a9, 0xff10 }, { 0x0063, 0x5720, 0x297a, 0xff02 }, { 0x001f, 0x559d, 0x2b50, 0xfef4 },
    { 0xffe2, 0x540d, 0x2d2c, 0xfee8 }, { 0xffac, 0x5270, 0x2f0d, 0xfedb }, { 0xff7c, 0x50c7, 0x30f3, 0xfed0 },
    { 0xff53, 0x4f14, 0x32dc, 0xfec6 }, { 0xff2e, 0x4d57, 0x34c8, 0xfebd }, { 0xff0f, 0x4b91, 0x36b6, 0xfeb6 },
    { 0xfef5, 0x49c2, 0x38a5, 0xfeb0 }, { 0xfedf, 0x47ed, 0x3a95, 0xfeac }, { 0xfece, 0x4611, 0x3c85, 0xfeab },
    { 0xfec0, 0x4430, 0x3e74, 0xfeac }, { 0xfeb6, 0x424a, 0x4060, 0xfeaf }, { 0xfeaf, 0x4060, 0x424a, 0xfeb6 },
    { 0xfeac, 0x3e74, 0x4430, 0xfec0 }, { 0xfeab, 0x3c85, 0x4611, 0xfece }, { 0xfeac, 0x3a95, 0x47ed, 0xfedf },
    { 0xfeb0, 0x38a5, 0x49c2, 0xfef5 }, { 0xfeb6, 0x36b6, 0x4b91, 0xff0f }, { 0xfebd, 0x34c8, 0x4d57, 0xff2e },
    { 0xfec6, 0x32dc, 0x4f14, 0xff53 }, { 0xfed0, 0x30f3, 0x50c7, 0xff7c }, { 0xfedb, 0x2f0d, 0x5270, 0xffac },
    { 0xfee8, 0x2d2c, 0x540d, 0xffe2 }, { 0xfef4, 0x2b50, 0x559d, 0x001f }, { 0xff02, 0x297a, 0x5720, 0x0063 },
    { 0xff10, 0x27a9, 0x5896, 0x00ae }, { 0xff1e, 0x25e0, 0x59fc, 0x0101 }, { 0xff2c, 0x241e, 0x5b53, 0x015b },
    { 0xff3a, 0x2264, 0x5c9a, 0x01be }, { 0xff48, 0x20b3, 0x5dd0, 0x022a }, { 0xff56, 0x1f0b, 0x5ef5, 0x029f },
    { 0xff64, 0x1d6c, 0x6007, 0x031c }, { 0xff71, 0x1bd7, 0x6106, 0x03a4 }, { 0xff7e, 0x1a4c, 0x61f3, 0x0435 },
    { 0xff8a, 0x18cb, 0x62cb, 0x04d1 }, { 0xff96, 0x1756, 0x638f, 0x0577 }, { 0xffa1, 0x15eb, 0x643f, 0x0628 },
    { 0xffac, 0x148c, 0x64d9, 0x06e4 }, { 0xffb6, 0x1338, 0x655e, 0x07ab }, { 0xffbf, 0x11f0, 0x65cd, 0x087d },
    { 0xffc8, 0x10b4, 0x6626, 0x095a }, { 0xffd0, 0x0f83, 0x6669, 0x0a44 }, { 0xffd8, 0x0e5f, 0x6696, 0x0b39 },
    { 0xffdf, 0x0d46, 0x66ad, 0x0c39 }
};

static inline int16_t clamp16(int32_t v) {
    if (v < -0x8000) {
        return -0x8000;
    } else if (v > 0x7fff) {
        return 0x7fff;
    }
    return (int16_t) v;
}

static inline int32_t clamp32(int64_t v) {
    if (v < -0x7fffffff - 1) {
        return -0x7fffffff - 1;
    } else if (v > 0x7fffffff) {
        return 0x7fffffff;
    }
    return (int32_t) v;
}

#if PSP_LOG_ENABLED
typedef struct {
    u32 calls;
    s32 loggedSignal;
} PspAudioSignalProbe;

static u32 psp_audio_sample_peak(const int16_t* samples, s32 count) {
    u32 peak = 0;
    s32 i;

    for (i = 0; i < count; i++) {
        s32 sample = samples[i];
        u32 magnitude = sample < 0 ? (u32) -sample : (u32) sample;

        if (magnitude > peak) {
            peak = magnitude;
        }
    }
    return peak;
}

u32 PspAudioMixer_GetPeak(u16 addr, s32 samples) {
    return psp_audio_sample_peak(BUF_S16(addr), samples);
}

static void psp_audio_probe_signal(PspAudioSignalProbe* probe, const char* firstLabel, const char* signalLabel,
                                   const int16_t* samples, s32 count) {
    u32 peak = psp_audio_sample_peak(samples, count);

    probe->calls++;
    if (probe->calls == 1) {
        PspPlatform_LogValue(firstLabel, peak);
    }
    if (!probe->loggedSignal && (peak != 0)) {
        probe->loggedSignal = true;
        PspPlatform_LogValue(signalLabel, peak);
        PspPlatform_LogValue("audio signal probe calls", probe->calls);
    }
}
#endif

void aClearBufferImpl(uint16_t addr, int nbytes) {
    nbytes = ROUND_UP_16(nbytes);
    memset(BUF_U8(addr), 0, nbytes);
}

void aLoadBufferImpl(const void* source_addr, uint16_t dest_addr, uint16_t nbytes) {
#if defined(TARGET_PSP)
    if (!(((uintptr_t)source_addr | dest_addr) & 3)) {
        const u32* in = source_addr;
        u32* out = (u32*)BUF_U8(dest_addr);
        unsigned i;
        for (i = 0; i < (nbytes >> 4); ++i) {
            out[0] = in[0];
            out[1] = in[1];
            out[2] = in[2];
            out[3] = in[3];
            in += 4;
            out += 4;
        }
        return;
    }
#endif
#if __SANITIZE_ADDRESS__
    for (size_t i = 0; i < ROUND_DOWN_16(nbytes); i++) {
        BUF_U8(dest_addr)[i] = ((const unsigned char*) source_addr)[i];
    }
#else
    memcpy(BUF_U8(dest_addr), source_addr, ROUND_DOWN_16(nbytes));
#endif
}

void aSaveBufferImpl(uint16_t source_addr, int16_t* dest_addr, uint16_t nbytes) {
    // printf("source_addr: %x\n dest_addr; %x\n nbytes: %d\n", source_addr, dest_addr, nbytes);
    // if (nbytes > 704) {nbytes = 704;}
    memcpy(dest_addr, BUF_S16(source_addr), ROUND_DOWN_16(nbytes));
}

void aLoadADPCMImpl(int num_entries_times_16, const int16_t* book_source_addr) {
    s32 i;
    s32 count = num_entries_times_16 / sizeof(int16_t);
    int16_t* out = &rspa.adpcm_table[0][0][0];

    for (i = 0; i < count; i++) {
        out[i] = __builtin_bswap16(book_source_addr[i]);
    }
}

void aSetBufferImpl(uint8_t flags, uint16_t in, uint16_t out, uint16_t nbytes) {
    (void) flags;
    rspa.in = in;
    rspa.out = out;
    rspa.nbytes = nbytes;
}

void aInterleaveImpl(uint16_t left, uint16_t right, uint16_t center, uint16_t lfe, uint16_t surround_left,
                     uint16_t surround_right, uint16_t num_channels) {
#if PSP_LOG_ENABLED
    static PspAudioSignalProbe sInterleaveProbe;
#endif
    if (rspa.nbytes == 0) {
        return;
    }

    int count = rspa.nbytes / sizeof(int16_t);

    int16_t* l = BUF_S16(left);
    int16_t* r = BUF_S16(right);
    int16_t* d = BUF_S16(rspa.out);

    if (num_channels == 2) {
        for (int i = 0; i < count; i++) {
            *d++ = *l++;
            *d++ = *r++;
        }
    } else {
        int16_t* c = BUF_S16(center);
        int16_t* lf = BUF_S16(lfe);
        int16_t* sl = BUF_S16(surround_left);
        int16_t* sr = BUF_S16(surround_right);

        for (int i = 0; i < count; i++) {
            *d++ = *l++;
            *d++ = *r++;
            *d++ = *c++;
            *d++ = *lf++;
            *d++ = *sl++;
            *d++ = *sr++;
        }
    }
#if PSP_LOG_ENABLED
    psp_audio_probe_signal(&sInterleaveProbe, "audio first interleave peak", "audio interleave signal peak",
                           BUF_S16(rspa.out), count * num_channels);
#endif
}

void aDMEMMoveImpl(uint16_t in_addr, uint16_t out_addr, int nbytes) {
    nbytes = ROUND_UP_16(nbytes);
    memmove(BUF_U8(out_addr), BUF_U8(in_addr), nbytes);
}

void aSetLoopImpl(ADPCM_STATE* adpcm_loop_state) {
    s32 i;

    for (i = 0; i < 16; i++) {
        rspa.adpcm_loop_state[i] = __builtin_bswap16((*adpcm_loop_state)[i]);
    }
}

#ifndef SSE2_AVAILABLE

// Keep the low word in LO across the predictor sum
static inline int32_t adpcm_madd(int32_t sum, int16_t coefficient, int16_t sample) {
#if defined(TARGET_PSP) && defined(__mips__)
    __asm__("madd %1, %2" : "+l"(sum) : "r"((int32_t) coefficient), "r"((int32_t) sample) : "hi");
    return sum;
#else
    return (int32_t) ((uint32_t) sum + (uint32_t) (coefficient * sample));
#endif
}

// The sixteen preceding samples supply history even for a zero frame call
static inline int16_t* adpcm_frames(const uint8_t* in, int16_t* out, int nbytes, uint8_t flags,
                                    int16_t table[][2][8]) {
    while (nbytes > 0) {
        int shift = *in >> 4;          // should be in 0..12 or 0..14
        int table_index = *in++ & 0xf; // should be in 0..7
        int16_t(*tbl)[8] = table[table_index];
        int i;

        for (i = 0; i < 2; i++) {
            int16_t ins[8];
            int16_t prev1 = out[-1];
            int16_t prev2 = out[-2];
            int j, k;
            if (flags & 4) {
                for (j = 0; j < 2; j++) {
                    ins[j * 4] = (((*in >> 6) << 30) >> 30) << shift;
                    ins[j * 4 + 1] = ((((*in >> 4) & 0x3) << 30) >> 30) << shift;
                    ins[j * 4 + 2] = ((((*in >> 2) & 0x3) << 30) >> 30) << shift;
                    ins[j * 4 + 3] = (((*in++ & 0x3) << 30) >> 30) << shift;
                }
            } else {
                for (j = 0; j < 4; j++) {
                    int byte = *in++;
                    ins[j * 2] = (((byte >> 4) ^ 8) - 8) * (1 << shift);
                    ins[j * 2 + 1] = (((byte & 15) ^ 8) - 8) * (1 << shift);
                }
            }
#if defined(TARGET_PSP)
#pragma GCC unroll 8
#endif
            for (j = 0; j < 8; j++) {
                int32_t acc = ins[j] * 2048;
                acc = adpcm_madd(acc, tbl[0][j], prev2);
                acc = adpcm_madd(acc, tbl[1][j], prev1);
#if defined(TARGET_PSP)
#pragma GCC unroll 8
#endif
                for (k = 0; k < j; k++) {
                    acc = adpcm_madd(acc, tbl[1][j - k - 1], ins[k]);
                }
                acc >>= 11;
                *out++ = clamp16(acc);
            }
        }
        nbytes -= 16 * sizeof(int16_t);
    }
    return out;
}

// Prepare directly into the resident pool without borrowing the live mixer
void PspAudioMixer_Predecode(s16* dst, const u8* src, unsigned frames, const s16* book, unsigned bookBytes) {
    s16 table[8][2][8];
    unsigned i;
    for (i = 0; i < bookBytes / 2; ++i) table[i / 16][i / 8 % 2][i % 8] = __builtin_bswap16(book[i]);
    memset(dst, 0, 32);
    adpcm_frames(src, dst + 16, frames * 32, 0, table);
}

void aADPCMdecImpl(uint8_t flags, ADPCM_STATE state) {
#if PSP_LOG_ENABLED
    static s32 sLoggedAdpcmDecode;
    static PspAudioSignalProbe sAdpcmProbe;
#endif
    uint8_t* in = BUF_U8(rspa.in);
    int16_t* out = BUF_S16(rspa.out);
    int nbytes = ROUND_UP_32(rspa.nbytes);
#if PSP_LOG_ENABLED
    if (!sLoggedAdpcmDecode) {
        sLoggedAdpcmDecode = true;
        PspPlatform_LogValue("audio first ADPCM decode bytes", nbytes);
        PspPlatform_LogValue("audio first ADPCM header", *in);
    }
#endif
    if (flags & A_INIT) {
        memset(out, 0, 16 * sizeof(int16_t));
    } else if (flags & A_LOOP) {
        memcpy(out, rspa.adpcm_loop_state, 16 * sizeof(int16_t));
    } else {
        memcpy(out, state, 16 * sizeof(int16_t));
    }
    out += 16;

    out = adpcm_frames(in, out, nbytes, flags, rspa.adpcm_table);
    memcpy(state, out - 16, 16 * sizeof(int16_t));
#if PSP_LOG_ENABLED
    psp_audio_probe_signal(&sAdpcmProbe, "audio first ADPCM peak", "audio ADPCM signal peak",
                           BUF_S16(rspa.out) + 16, ROUND_UP_32(rspa.nbytes) / sizeof(int16_t));
#endif
}

#else

static uint16_t lower_4bit[] = {
    0xf,
    0xf,
    0xf,
    0xf,
};

static uint16_t lower_2bit[] = {
    0x3,
    0x3,
};

void aADPCMdecImpl(uint8_t flags, ADPCM_STATE state) {
    uint8_t* in = BUF_U8(rspa.in);
    int16_t* out = BUF_S16(rspa.out);
    int nbytes = ROUND_UP_32(rspa.nbytes);
    if (flags & A_INIT) {
        memset(out, 0, 16 * sizeof(int16_t));
    } else if (flags & A_LOOP) {
        memcpy(out, rspa.adpcm_loop_state, 16 * sizeof(int16_t));
    } else {
        memcpy(out, state, 16 * sizeof(int16_t));
    }
    out += 16;

    __m128i mask_4bit = _mm_loadl_epi64((__m128i*) lower_4bit);
    __m128i mask_2bit = _mm_loadl_epi64((__m128i*) lower_2bit);

    while (nbytes > 0) {
        int shift = *in >> 4; // should be in 0..12 or 0..14
        __m128i shift_vec = _mm_set1_epi16(shift);
        int table_index = *in++ & 0xf; // should be in 0..7
        int16_t(*tbl)[8] = rspa.adpcm_table[table_index];

        for (int i = 0; i < 2; i++) {
            int16_t ins[8];
            int16_t prev1 = out[-1];
            int16_t prev2 = out[-2];
            __m128i prev1_vec = _mm_set1_epi16(prev1);
            __m128i prev2_vec = _mm_set1_epi16(prev2);

            __m128i ins_vec;
            if (flags & 4) {
                ins_vec = _mm_loadu_si16((__m128i*) in);
                ins_vec = _mm_unpacklo_epi8(ins_vec, _mm_setzero_si128());
                __m128i in_vec_up2bit = _mm_srli_epi16(ins_vec, 6);
                __m128i in_vec_uplower2bit = _mm_and_si128(_mm_srli_epi16(ins_vec, 4), mask_2bit);
                __m128i in_vec_lowerup2bit = _mm_and_si128(_mm_srli_epi16(ins_vec, 2), mask_2bit);
                __m128i in_vec_lower2bit = _mm_and_si128(ins_vec, mask_2bit);
                __m128i in_vec_up = _mm_unpacklo_epi16(in_vec_up2bit, in_vec_uplower2bit);
                in_vec_up = _mm_shuffle_epi32(in_vec_up, _MM_SHUFFLE(3, 1, 2, 0));
                __m128i in_vec_low = _mm_unpacklo_epi16(in_vec_lower2bit, in_vec_lowerup2bit);
                in_vec_low = _mm_shuffle_epi32(in_vec_low, _MM_SHUFFLE(3, 1, 2, 0));
                ins_vec = _mm_unpacklo_epi32(in_vec_up, in_vec_low);
                ins_vec = _mm_slli_epi16(ins_vec, 14);
                ins_vec = _mm_srai_epi16(ins_vec, 14);
                ins_vec = _mm_slli_epi16(ins_vec, shift);

                in += 2;
            } else {
                ins_vec = _mm_loadu_si32((__m128i*) in);
                ins_vec = _mm_unpacklo_epi8(ins_vec, _mm_setzero_si128());
                __m128i in_vec_up4bit = _mm_srli_epi16(ins_vec, 4);
                __m128i in_vec_lower4bit = _mm_and_si128(ins_vec, mask_4bit);
                ins_vec = _mm_unpacklo_epi16(in_vec_up4bit, in_vec_lower4bit);
                ins_vec = _mm_slli_epi16(ins_vec, 12);
                ins_vec = _mm_srai_epi16(ins_vec, 12);
                ins_vec = _mm_slli_epi16(ins_vec, shift);

                in += 4;
            }
            _mm_storeu_si128((__m128i*) ins, ins_vec);

            for (int j = 0; j < 2; j++) {
                __m128i tbl0_vec = _mm_loadu_si64((__m128i*) (tbl[0] + (j * 4)));
                __m128i tbl1_vec = _mm_loadu_si64((__m128i*) (tbl[1] + (j * 4)));

                m256i res;
                res.lo = _mm_mullo_epi16(tbl0_vec, prev2_vec);
                res.hi = _mm_mulhi_epi16(tbl0_vec, prev2_vec);

                tbl0_vec = _mm_unpacklo_epi16(res.lo, res.hi);

                res.lo = _mm_mullo_epi16(tbl1_vec, prev1_vec);
                res.hi = _mm_mulhi_epi16(tbl1_vec, prev1_vec);

                tbl1_vec = _mm_unpacklo_epi16(res.lo, res.hi);
                __m128i acc_vec = _mm_add_epi32(tbl0_vec, tbl1_vec);

                __m128i shift_ins = _mm_srai_epi32(j ? _mm_unpackhi_epi16(_mm_setzero_si128(), ins_vec)
                                                     : _mm_unpacklo_epi16(_mm_setzero_si128(), ins_vec),
                                                   5);
                acc_vec = _mm_add_epi32(acc_vec, shift_ins);

                tbl1_vec = _mm_loadu_si128((__m128i*) tbl[1]);
                if (j == 0) {
                    tbl1_vec = _mm_slli_si128(tbl1_vec, (1 - 0) * 8 + 2);
                } else {
                    tbl1_vec = _mm_slli_si128(tbl1_vec, (1 - 1) * 8 + 2);
                }
                for (int k = 0; k < ((j + 1) * 4); k++) {
                    __m128i ins_vec2 = _mm_set1_epi16(ins[k]);
                    res.lo = _mm_mullo_epi16(tbl1_vec, ins_vec2);
                    res.hi = _mm_mulhi_epi16(tbl1_vec, ins_vec2);

                    __m128i mult = _mm_unpackhi_epi16(res.lo, res.hi);
                    acc_vec = _mm_add_epi32(acc_vec, mult);
                    tbl1_vec = _mm_slli_si128(tbl1_vec, 2);
                }

                acc_vec = _mm_srai_epi32(acc_vec, 11);
                acc_vec = _mm_packs_epi32(acc_vec, _mm_setzero_si128());
                _mm_storeu_si64((__m128*) out, acc_vec);
                out += 4;
            }
        }
        nbytes -= 16 * sizeof(int16_t);
    }
    memcpy(state, out - 16, 16 * sizeof(int16_t));
}

#endif

#ifndef SSE2_AVAILABLE

#if defined(TARGET_PSP) && PSP_AUDIO_VME_VALIDATE
#define PSP_AUDIO_VME_RESAMPLE_SAMPLE_MASK 255

static s16 sVmeResampleInputs[4][PSP_AUDIO_VME_RESAMPLE_MAX_SAMPLES]
    __attribute__((aligned(64)));
static s16 sVmeResampleCoefficients[4][PSP_AUDIO_VME_RESAMPLE_MAX_SAMPLES]
    __attribute__((aligned(64)));
static u32 sVmeResampleSequence;

static void psp_audio_prepare_vme_resample(int16_t* in_initial,
                                           int16_t* in, u32 accumulator,
                                           u16 pitch, u32 count,
                                           int16_t* expectedState) {
    int16_t* stateIn;
    u32 index;
    s32 stateOffset;
    s32 tap;

    for (index = 0; index < count; index++) {
        int16_t* coefficients =
            resample_table[accumulator * 64 >> 16];

        for (tap = 0; tap < 4; tap++) {
            sVmeResampleInputs[tap][index] = in[tap];
            sVmeResampleCoefficients[tap][index] = coefficients[tap];
        }
        accumulator += pitch << 1;
        in += accumulator >> 16;
        accumulator &= 0xffff;
    }

    expectedState[4] = (int16_t) accumulator;
    memcpy(expectedState, in, 4 * sizeof(int16_t));
    stateOffset = (in - in_initial + 4) & 7;
    stateIn = in - stateOffset;
    if (stateOffset != 0) {
        stateOffset = -8 - stateOffset;
    }
    expectedState[5] = stateOffset;
    memcpy(expectedState + 8, stateIn, 8 * sizeof(int16_t));
}
#endif

void aResampleImpl(uint8_t flags, uint16_t pitch, RESAMPLE_STATE state) {
#if PSP_LOG_ENABLED
    static PspAudioSignalProbe sResampleProbe;
#endif
    int16_t* initial = BUF_S16(rspa.in);
    int16_t* base = initial - 4;
    int16_t* out = BUF_S16(rspa.out);
    int count = ROUND_UP_16(rspa.nbytes) / 2;
    uint32_t position = 0;
    const uint32_t step = (uint32_t) pitch << 1;
    int i;
#if defined(TARGET_PSP) && PSP_AUDIO_VME_VALIDATE
    int16_t* out_initial = out;
    int16_t expectedState[16];
    u32 vmeCount = count;
    s32 sampleVme =
        !sRspaIsolated && (sVmeResampleSequence++ & PSP_AUDIO_VME_RESAMPLE_SAMPLE_MASK) == 0;
    s32 validateVme = sampleVme &&
                      (vmeCount <= PSP_AUDIO_VME_RESAMPLE_MAX_SAMPLES);
    u32 prepareTicks = 0;
    u32 scalarTicks = 0;
#if PSP_AUDIO_VME_BENCH
    u32 timingStart;
#endif

    memcpy(expectedState, state, sizeof(expectedState));
#endif

    if (flags & A_INIT) {
        for (i = 0; i < 4; ++i) {
            base[i] = 0;
        }
    } else {
        if (flags & 2) {
            for (i = 0; i < 8; ++i) {
                initial[i - 8] = state[i + 8];
            }
            // The saved byte displacement rounds down to a halfword
            base -= state[5] >> 1;
        }
        for (i = 0; i < 4; ++i) {
            base[i] = state[i];
        }
        position = (uint16_t) state[4];
    }

#if defined(TARGET_PSP) && PSP_AUDIO_VME_VALIDATE
    if (validateVme && !sRspaIsolated) {
#if PSP_AUDIO_VME_BENCH
        timingStart = PspAudioMe_BenchReadCount();
#endif
        psp_audio_prepare_vme_resample(initial, base, position,
                                       pitch, vmeCount, expectedState);
#if PSP_AUDIO_VME_BENCH
        prepareTicks = PspAudioMe_BenchReadCount() - timingStart;
#endif
    }
#if PSP_AUDIO_VME_BENCH
    if (sampleVme && !sRspaIsolated) {
        timingStart = PspAudioMe_BenchReadCount();
    }
#endif
#endif

    // A zero length command still emits the first block
    if (!count) {
        count = 8;
    }
#if defined(TARGET_PSP) && defined(__mips__)
    const int16_t* src = base;
    const int16_t* row = resample_table[position >> 10];
    int16_t* end = out + count;
    int32_t x, y, z, t, u, v, w, a;
    // Byte offsets select bits 10 through 15 for the row and 16 through 30 for the source
    // Keep four independent instructions between mult and mflo
    __asm__ volatile(
        ".set push\n"
        ".set noreorder\n"
        "1:\n"
        "lh %[x],0(%[src])\n"
        "lh %[y],0(%[row])\n"
        "lh %[z],2(%[src])\n"
        "mult %[x],%[y]\n"
        "lh %[t],2(%[row])\n"
        "lh %[u],4(%[src])\n"
        "lh %[v],4(%[row])\n"
        "lh %[w],6(%[src])\n"
        "mflo %[a]\n"
        "mult %[z],%[t]\n"
        "lh %[x],6(%[row])\n"
        "addiu %[a],%[a],16384\n"
        "sra %[a],%[a],15\n"
        "addu %[pos],%[pos],%[step]\n"
        "mflo %[y]\n"
        "mult %[u],%[v]\n"
        "addiu %[y],%[y],16384\n"
        "sra %[y],%[y],15\n"
        "addu %[a],%[a],%[y]\n"
        "srl %[row],%[pos],7\n"
        "mflo %[y]\n"
        "mult %[w],%[x]\n"
        "andi %[row],%[row],504\n"
        "addiu %[y],%[y],16384\n"
        "sra %[y],%[y],15\n"
        "addu %[a],%[a],%[y]\n"
        "mflo %[y]\n"
        "srl %[src],%[pos],15\n"
        "andi %[src],%[src],65534\n"
        "addiu %[y],%[y],16384\n"
        "sra %[y],%[y],15\n"
        "addu %[a],%[a],%[y]\n"
        "max %[a],%[a],%[low]\n"
        "min %[a],%[a],%[high]\n"
        "addu %[row],%[row],%[lut]\n"
        "addu %[src],%[src],%[base]\n"
        "addiu %[out],%[out],2\n"
        "bne %[out],%[end],1b\n"
        "sh %[a],-2(%[out])\n"
        ".set pop\n"
        : [src] "+&r"(src), [row] "+&r"(row), [out] "+&r"(out), [pos] "+&r"(position),
          [x] "=&r"(x), [y] "=&r"(y), [z] "=&r"(z), [t] "=&r"(t),
          [u] "=&r"(u), [v] "=&r"(v), [w] "=&r"(w), [a] "=&r"(a)
        : [base] "r"(base), [lut] "r"(resample_table), [end] "r"(end),
          [step] "r"(step), [low] "r"(-32768), [high] "r"(32767)
        : "hi", "lo", "memory");
#else
    // Each store can feed the next source window
    do {
        const int16_t* in = base + (position >> 16);
        const int16_t* tbl = resample_table[(position >> 10) & 63];
        int32_t sample = ((in[0] * tbl[0] + 0x4000) >> 15) + ((in[1] * tbl[1] + 0x4000) >> 15) +
                         ((in[2] * tbl[2] + 0x4000) >> 15) + ((in[3] * tbl[3] + 0x4000) >> 15);
        *out++ = clamp16(sample);
        position += step;
    } while (--count > 0);
#endif

    base += position >> 16;
    state[4] = (int16_t) position;
    for (i = 0; i < 4; ++i) {
        state[i] = base[i];
    }
    int offset = (base - initial + 4) & 7;
    state[5] = offset ? -8 - offset : 0;
    for (i = 0; i < 8; ++i) {
        state[i + 8] = base[i - offset];
    }
#if defined(TARGET_PSP) && PSP_AUDIO_VME_VALIDATE
#if PSP_AUDIO_VME_BENCH
    if (sampleVme && !sRspaIsolated) {
        scalarTicks = PspAudioMe_BenchReadCount() - timingStart;
    }
#endif
    if (sampleVme && !sRspaIsolated) {
        PspAudioMe_ValidateVmeResample(
            vmeCount, validateVme ? &sVmeResampleInputs[0][0] : NULL,
            validateVme ? &sVmeResampleCoefficients[0][0] : NULL,
            out_initial, expectedState, state, prepareTicks, scalarTicks);
    }
#endif
#if PSP_LOG_ENABLED
    psp_audio_probe_signal(&sResampleProbe, "audio first resample peak", "audio resample signal peak",
                           BUF_S16(rspa.out), ROUND_UP_16(rspa.nbytes) / sizeof(int16_t));
#endif
}

#else

static const ALIGN_ASSET(16) int32_t x4000[4] = {
    0x4000,
    0x4000,
    0x4000,
    0x4000,
};

static void mm128_transpose(__m128i* r0, __m128i* r1, __m128i* r2, __m128i* r3) {
    __m128 tmp0, tmp1, tmp2, tmp3;
    __m128 row0, row1, row2, row3;

    row0 = _mm_castsi128_ps(*r0);
    row1 = _mm_castsi128_ps(*r1);
    row2 = _mm_castsi128_ps(*r2);
    row3 = _mm_castsi128_ps(*r3);

    tmp0 = _mm_shuffle_ps(row0, row1, _MM_SHUFFLE(2, 0, 2, 0)); // 0 2 4 6
    tmp1 = _mm_shuffle_ps(row0, row1, _MM_SHUFFLE(3, 1, 3, 1)); // 1 3 5 7
    tmp2 = _mm_shuffle_ps(row2, row3, _MM_SHUFFLE(2, 0, 2, 0)); // 8 a c e
    tmp3 = _mm_shuffle_ps(row2, row3, _MM_SHUFFLE(3, 1, 3, 1)); // 9 b d f

    row0 = _mm_shuffle_ps(tmp0, tmp2, _MM_SHUFFLE(2, 0, 2, 0)); // 0 4 8 c
    row1 = _mm_shuffle_ps(tmp1, tmp3, _MM_SHUFFLE(2, 0, 2, 0)); // 1 5 9 d
    row2 = _mm_shuffle_ps(tmp0, tmp2, _MM_SHUFFLE(3, 1, 3, 1)); // 2 6 a e
    row3 = _mm_shuffle_ps(tmp1, tmp3, _MM_SHUFFLE(3, 1, 3, 1)); // 3 7 b f

    *r0 = _mm_castps_si128(row0);
    *r1 = _mm_castps_si128(row1);
    *r2 = _mm_castps_si128(row2);
    *r3 = _mm_castps_si128(row3);
}

static __m128i move_two_4x16(int16_t* a, int16_t* b) {
    return _mm_set_epi64(_mm_movepi64_pi64(_mm_loadl_epi64((__m128i*) a)),
                         _mm_movepi64_pi64(_mm_loadl_epi64((__m128i*) b)));
}

void aResampleImpl(uint8_t flags, uint16_t pitch, RESAMPLE_STATE state) {
    int16_t tmp[32];
    int16_t* in_initial = BUF_S16(rspa.in);
    int16_t* in = in_initial;
    int16_t* out = BUF_S16(rspa.out);
    int nbytes = ROUND_UP_16(rspa.nbytes);
    uint32_t pitch_accumulator;
    int i;

    if (flags & A_INIT) {
        memset(tmp, 0, 5 * sizeof(int16_t));
    } else {
        memcpy(tmp, state, 16 * sizeof(int16_t));
    }
    if (flags & 2) {
        memcpy(in - 8, tmp + 8, 8 * sizeof(int16_t));
        in -= tmp[5] / sizeof(int16_t);
    }
    in -= 4;
    pitch_accumulator = (uint16_t) tmp[4];
    memcpy(in, tmp, 4 * sizeof(int16_t));

    __m128i x4000Vec = _mm_load_si128((__m128i*) x4000);

    do {
        for (i = 0; i < 2; i++) {
            int16_t* tbl0 = resample_table[pitch_accumulator * 64 >> 16];

            int16_t* in0 = in;

            pitch_accumulator += (pitch << 1);
            in += pitch_accumulator >> 16;
            pitch_accumulator %= 0x10000;

            int16_t* tbl1 = resample_table[pitch_accumulator * 64 >> 16];

            int16_t* in1 = in;

            pitch_accumulator += (pitch << 1);
            in += pitch_accumulator >> 16;
            pitch_accumulator %= 0x10000;

            int16_t* tbl2 = resample_table[pitch_accumulator * 64 >> 16];

            int16_t* in2 = in;

            pitch_accumulator += (pitch << 1);
            in += pitch_accumulator >> 16;
            pitch_accumulator %= 0x10000;

            int16_t* tbl3 = resample_table[pitch_accumulator * 64 >> 16];

            int16_t* in3 = in;

            pitch_accumulator += (pitch << 1);
            in += pitch_accumulator >> 16;
            pitch_accumulator %= 0x10000;

            __m128i vec_in0 = move_two_4x16(in1, in0);

            __m128i vec_tbl0 = move_two_4x16(tbl1, tbl0);

            __m128i vec_in1 = move_two_4x16(in3, in2);

            __m128i vec_tbl1 = move_two_4x16(tbl3, tbl2);

            // we multiply in by tbl

            m256i res;
            res.lo = _mm_mullo_epi16(vec_in0, vec_tbl0);
            res.hi = _mm_mulhi_epi16(vec_in0, vec_tbl0);

            __m128i out0_vec = _mm_unpacklo_epi16(res.lo, res.hi);
            __m128i out1_vec = _mm_unpackhi_epi16(res.lo, res.hi);

            res.lo = _mm_mullo_epi16(vec_in1, vec_tbl1);
            res.hi = _mm_mulhi_epi16(vec_in1, vec_tbl1);

            __m128i out2_vec = _mm_unpacklo_epi16(res.lo, res.hi);
            __m128i out3_vec = _mm_unpackhi_epi16(res.lo, res.hi);

            // transpose to more easily make a sum at the end

            mm128_transpose(&out0_vec, &out1_vec, &out2_vec, &out3_vec);

            // add 0x4000

            out0_vec = _mm_add_epi32(out0_vec, x4000Vec);
            out1_vec = _mm_add_epi32(out1_vec, x4000Vec);
            out2_vec = _mm_add_epi32(out2_vec, x4000Vec);
            out3_vec = _mm_add_epi32(out3_vec, x4000Vec);

            // shift by 15

            out0_vec = _mm_srai_epi32(out0_vec, 15);
            out1_vec = _mm_srai_epi32(out1_vec, 15);
            out2_vec = _mm_srai_epi32(out2_vec, 15);
            out3_vec = _mm_srai_epi32(out3_vec, 15);

            // sum all to make sample
            __m128i sample_vec = _mm_add_epi32(_mm_add_epi32(_mm_add_epi32(out0_vec, out1_vec), out2_vec), out3_vec);

            // at the end we do this below but four time
            // sample = ((in[0] * tbl[0] + 0x4000) >> 15) + ((in[1] * tbl[1] + 0x4000) >> 15) +
            //          ((in[2] * tbl[2] + 0x4000) >> 15) + ((in[3] * tbl[3] + 0x4000) >> 15);
            sample_vec = _mm_packs_epi32(sample_vec, _mm_setzero_si128());
            _mm_storeu_si64(out, sample_vec);

            out += 4;
        }
        nbytes -= 8 * sizeof(int16_t);
    } while (nbytes > 0);

    state[4] = (int16_t) pitch_accumulator;
    memcpy(state, in, 4 * sizeof(int16_t));
    i = (in - in_initial + 4) & 7;
    in -= i;
    if (i != 0) {
        i = -8 - i;
    }
    state[5] = i;
    memcpy(state + 8, in, 8 * sizeof(int16_t));
}

#endif

void aEnvSetup1Impl(uint8_t initial_vol_wet, uint16_t rate_wet, uint16_t rate_left, uint16_t rate_right,
                    uint16_t rate_center, uint16_t rate_lfe, uint16_t rate_rear_left, uint16_t rate_rear_right) {
#if PSP_LOG_ENABLED
    static s32 sLoggedEnvelopeRates;

    if (!sLoggedEnvelopeRates && ((rate_left != 0) || (rate_right != 0))) {
        sLoggedEnvelopeRates = true;
        PspPlatform_LogValue("audio first envelope left rate", rate_left);
        PspPlatform_LogValue("audio first envelope right rate", rate_right);
    }
#endif
    rspa.vol_wet = (uint16_t) (initial_vol_wet << 8);
    rspa.rate_wet = rate_wet;
    rspa.rate[0] = rate_left;
    rspa.rate[1] = rate_right;
    rspa.rate[2] = rate_center;
    rspa.rate[3] = rate_lfe;
    rspa.rate[4] = rate_rear_left;
    rspa.rate[5] = rate_rear_right;
}

void aEnvSetup2Impl(uint16_t initial_vol_left, uint16_t initial_vol_right, int16_t initial_vol_center,
                    int16_t initial_vol_lfe, int16_t initial_vol_rear_left, int16_t initial_vol_rear_right) {
#if PSP_LOG_ENABLED
    static s32 sLoggedEnvelopeVolumes;

    if (!sLoggedEnvelopeVolumes && ((initial_vol_left != 0) || (initial_vol_right != 0))) {
        sLoggedEnvelopeVolumes = true;
        PspPlatform_LogValue("audio first nonzero left vol", initial_vol_left);
        PspPlatform_LogValue("audio first nonzero right vol", initial_vol_right);
    }
#endif
    rspa.vol[0] = initial_vol_left;
    rspa.vol[1] = initial_vol_right;
    rspa.vol[2] = initial_vol_center;
    rspa.vol[3] = initial_vol_lfe;
    rspa.vol[4] = initial_vol_rear_left;
    rspa.vol[5] = initial_vol_rear_right;
}

void aEnvMixerImpl(uint16_t in_addr, uint16_t n_samples, bool swap_reverb, bool x0, bool x1, bool x2, bool x3,
                   uint32_t destinations, uint32_t num_channels, uint32_t cutoff_freq_lfe) {
#if PSP_LOG_ENABLED
    static s32 sLoggedEnvelopeMix;
    static s32 sLoggedEnvelopeSignalContext;
    static PspAudioSignalProbe sEnvelopeInputProbe;
    static PspAudioSignalProbe sEnvelopeOutputProbe;
    u32 envelopeInputPeak;

    if (!sLoggedEnvelopeMix) {
        sLoggedEnvelopeMix = true;
        PspPlatform_LogValue("audio first envelope samples", n_samples);
        PspPlatform_LogValue("audio first envelope left vol", rspa.vol[0]);
        PspPlatform_LogValue("audio first envelope right vol", rspa.vol[1]);
        PspPlatform_LogValue("audio first envelope destinations", destinations);
    }
    envelopeInputPeak = psp_audio_sample_peak(BUF_S16(in_addr), ROUND_UP_16(n_samples));
    if (!sLoggedEnvelopeSignalContext && (envelopeInputPeak != 0)) {
        sLoggedEnvelopeSignalContext = true;
        PspPlatform_LogValue("audio signal envelope left vol", rspa.vol[0]);
        PspPlatform_LogValue("audio signal envelope right vol", rspa.vol[1]);
        PspPlatform_LogValue("audio signal envelope left rate", rspa.rate[0]);
        PspPlatform_LogValue("audio signal envelope right rate", rspa.rate[1]);
        PspPlatform_LogValue("audio signal envelope destinations", destinations);
        PspPlatform_LogValue("audio signal envelope flags", ((u32) swap_reverb << 4) | ((u32) x0 << 3) |
                                                                  ((u32) x1 << 2) | ((u32) x2 << 1) | x3);
    }
    psp_audio_probe_signal(&sEnvelopeInputProbe, "audio first envelope input peak", "audio envelope input signal peak",
                           BUF_S16(in_addr), ROUND_UP_16(n_samples));
#endif
    // Note: max number of samples is 192 (192 * 2 = 384 bytes = 0x180)
    int max_num_samples = 192;

    int16_t* in = BUF_S16(in_addr);
    int n = ROUND_UP_16(n_samples);
    if (n > max_num_samples) {
        n = max_num_samples;
    }

    uint16_t rate_wet = rspa.rate_wet;
    uint16_t vol_wet = rspa.vol_wet;

    int16_t* dry[6];
    int16_t* wet[6];
    dry[0] = BUF_S16(((destinations >> 24) & 0xFF) << 4);
    dry[1] = BUF_S16(((destinations >> 16) & 0xFF) << 4);
    wet[0] = BUF_S16(((destinations >> 8) & 0xFF) << 4);
    wet[1] = BUF_S16((destinations & 0xFF) << 4);

    uint16_t vols[6] = { rspa.vol[0], rspa.vol[1], rspa.vol[2], rspa.vol[3], rspa.vol[4], rspa.vol[5] };
    int swapped[2] = { swap_reverb ? 1 : 0, swap_reverb ? 0 : 1 };

    PspAudioProfile_RecordEnvMixer(
        in_addr, n, ((u32) swap_reverb << 4) | ((u32) x0 << 3) |
                        ((u32) x1 << 2) | ((u32) x2 << 1) | x3,
        destinations, num_channels, rspa.vol[0], rspa.vol[1], rspa.vol_wet,
        rspa.rate[0], rspa.rate[1], rspa.rate_wet);

    if (num_channels == 6) {
        // Calculate the filter coefficient
        float RC = 1.f / (2 * M_PI * cutoff_freq_lfe);
        float dt = 1.f / SAMPLE_RATE;
        float alpha = dt / (RC + dt);

        // Low-pass filter state for the subwoofer channel
        static float prev_lfe_sample = 0.0f;

        for (int i = 0; i < n / 8; i++) {
            for (int k = 0; k < 8; k++) {
                int16_t samples[6] = { 0 };

                samples[0] = *in;
                samples[1] = *in;
                samples[2] = *in;
                samples[3] = *in; // LFE channel
                samples[4] = *in;
                samples[5] = *in;
                in++;

                // Apply volume
                for (int j = 0; j < 6; j++) {
                    samples[j] = samples[j] * vols[j] >> 16;
                }

                // Apply low-pass filter to the LFE channel (index 3)
                float lfe_sample = samples[3];
                lfe_sample = alpha * lfe_sample + (1.0f - alpha) * prev_lfe_sample;
                prev_lfe_sample = lfe_sample;
                samples[3] = (int16_t) lfe_sample;

                // Mix dry and wet signals
                for (int j = 0; j < 6; j++) {
                    *dry[j] = clamp16(*dry[j] + samples[j]);
                    dry[j]++;

                    if (j < 2) {
                        // Apply reverb only to the front stereo channels wet
                        // They will be mixed with the rear channels later
                        *wet[j] = clamp16(*wet[j] + (samples[swapped[j]] * vol_wet >> 16));
                        wet[j]++;
                    }
                }
            }

            for (int j = 0; j < 6; j++) {
                vols[j] += rspa.rate[j];
            }
            vol_wet += rate_wet;
        }
    } else {
        for (int i = 0; i < n / 8; i++) {
            for (int k = 0; k < 8; k++) {
                int16_t samples[2] = { 0 };
                int16_t wet_samples[2];

                samples[0] = *in;
                samples[1] = *in;
                in++;

                // Apply volume
                for (int j = 0; j < 2; j++) {
                    samples[j] = samples[j] * vols[j] >> 16;
                }
                samples[0] ^= x2 ? -1 : 0;
                samples[1] ^= x3 ? -1 : 0;
                wet_samples[0] = samples[0] * vol_wet >> 16;
                wet_samples[1] = samples[1] * vol_wet >> 16;
                wet_samples[0] ^= x0 ? -4 : 0;
                wet_samples[1] ^= x1 ? -2 : 0;

                // Mix dry and wet signals
                for (int j = 0; j < 2; j++) {
                    *dry[j] = clamp16(*dry[j] + samples[j]);
                    dry[j]++;

                    // Apply reverb
                    *wet[j] = clamp16(*wet[j] + wet_samples[swapped[j]]);
                    wet[j]++;
                }
            }

            for (int j = 0; j < 2; j++) {
                vols[j] += rspa.rate[j];
            }
            vol_wet += rate_wet;
        }
    }
#if PSP_LOG_ENABLED
    if (sLoggedEnvelopeSignalContext == true) {
        PspPlatform_LogValue("audio signal envelope dry left",
                             psp_audio_sample_peak(BUF_S16(((destinations >> 24) & 0xFF) << 4), n));
        PspPlatform_LogValue("audio signal envelope dry right",
                             psp_audio_sample_peak(BUF_S16(((destinations >> 16) & 0xFF) << 4), n));
        sLoggedEnvelopeSignalContext = 2;
    }
    psp_audio_probe_signal(&sEnvelopeOutputProbe, "audio first envelope output peak",
                           "audio envelope output signal peak",
                           BUF_S16(((destinations >> 24) & 0xFF) << 4), n);
#endif
}

#ifndef SSE2_AVAILABLE

void aMixImpl(uint16_t count, int16_t gain, uint16_t in_addr, uint16_t out_addr) {
    int nbytes = ROUND_UP_32(ROUND_DOWN_16(count << 4));
#if defined(TARGET_PSP) && PSP_AUDIO_VME_BENCH
    int samples = nbytes / sizeof(int16_t);
    u32 scalarStart;
#endif
    int16_t* in = BUF_S16(in_addr);
    int16_t* out = BUF_S16(out_addr);
    int i;
    int32_t sample;

#if defined(TARGET_PSP) && PSP_AUDIO_VME_VALIDATE
    if (!sRspaIsolated) {
        PspAudioMe_ValidateVmeMix(count, gain, in, out);
    }
#endif
#if defined(TARGET_PSP) && PSP_AUDIO_VME_BENCH
    scalarStart = sRspaIsolated ? 0 : PspAudioMe_BenchReadCount();
#endif

    if (gain == -0x8000) {
        while (nbytes > 0) {
            for (i = 0; i < 16; i++) {
                sample = *out - *in++;
                *out++ = clamp16(sample);
            }
            nbytes -= 16 * sizeof(int16_t);
        }
    }

    while (nbytes > 0) {
        for (i = 0; i < 16; i++) {
            sample = ((*out * 0x7fff + *in++ * gain) + 0x4000) >> 15;
            *out++ = clamp16(sample);
        }

        nbytes -= 16 * sizeof(int16_t);
    }
#if defined(TARGET_PSP) && PSP_AUDIO_VME_BENCH
    if (!sRspaIsolated) {
        PspAudioMe_RecordScalarMix(
            samples, PspAudioMe_BenchReadCount() - scalarStart);
    }
#endif
}

#else

static const ALIGN_ASSET(16) int16_t x7fff[8] = {
    0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF,
};

void aMixImpl(uint16_t count, int16_t gain, uint16_t in_addr, uint16_t out_addr) {
    int nbytes = ROUND_UP_32(ROUND_DOWN_16(count << 4));
    int16_t* in = BUF_S16(in_addr);
    int16_t* out = BUF_S16(out_addr);
    int i;
    int32_t sample;

    if (gain == -0x8000) {
        while (nbytes > 0) {
            for (unsigned int i = 0; i < 2; i++) {
                __m128i outVec = _mm_loadu_si128((__m128i*) out);
                __m128i inVec = _mm_loadu_si128((__m128i*) in);
                __m128i subsVec = _mm_subs_epi16(outVec, inVec);
                _mm_storeu_si128((__m128i*) out, subsVec);
                nbytes -= 8 * sizeof(int16_t);
                in += 8;
                out += 8;
            }
        }
    }

    __m128i x7fffVec = _mm_load_si128((__m128i*) x7fff);
    __m128i x4000Vec = _mm_load_si128((__m128i*) x4000);
    __m128i gainVec = _mm_set1_epi16(gain);

    while (nbytes > 0) {
        for (i = 0; i < 2; i++) {
            // Load input and output data into vectors
            __m128i outVec = _mm_loadu_si128((__m128i*) out);
            __m128i inVec = _mm_loadu_si128((__m128i*) in);
            // Multiply `out` by `0x7FFF` producing 32 bit results, and store the upper and lower bits in each vector.
            // Equivalent to `out[0..8] * 0x7FFF`
            m256i outx7fff = m256i_mul_epi16(outVec, x7fffVec);
            // Same as above but for in and gain. Equivalent to `in[0..8] * gain`
            m256i inxGain = m256i_mul_epi16(inVec, gainVec);
            in += 8;

            // Now we have 4 32 bit elements.  Continue the calculaton per the reference implementation.
            // We already did out + 0x7fff and in * gain.
            // *out * 0x7fff + *in++ * gain is the final result of these two calculations.
            m256i addVec = m256i_add_m256i_epi32(outx7fff, inxGain);
            // Add 0x4000
            addVec = m256i_add_m128i_epi32(addVec, x4000Vec);
            // Shift over by 15
            m256i shiftedVec = m256i_srai(addVec, 15);
            // Convert each 32 bit element to 16 bit with saturation (clamp) and store in `outVec`
            outVec = m256i_clamp_to_m128i(shiftedVec);
            // Write the final vector back to memory
            // The final calculation is ((out[0..8] * 0x7fff + in[0..8] * gain) + 0x4000) >> 15;
            _mm_storeu_si128((__m128i*) out, outVec);
            out += 8;
        }

        nbytes -= 16 * sizeof(int16_t);
    }
}

#endif

void aS8DecImpl(uint8_t flags, ADPCM_STATE state) {
    uint8_t* in = BUF_U8(rspa.in);
    int16_t* out = BUF_S16(rspa.out);
    int nbytes = ROUND_UP_32(rspa.nbytes);
#if PSP_LOG_ENABLED
    static s32 sLoggedS8Decode;
    uint8_t* inputStart = in;
    int16_t* outputStart = out + 16;
    int outputSamples = nbytes / (s32) sizeof(int16_t);
#endif
    if (flags & A_INIT) {
        memset(out, 0, 16 * sizeof(int16_t));
    } else if (flags & A_LOOP) {
        memcpy(out, rspa.adpcm_loop_state, 16 * sizeof(int16_t));
    } else {
        memcpy(out, state, 16 * sizeof(int16_t));
    }
    out += 16;

    while (nbytes > 0) {
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);
        *out++ = (int16_t) (*in++ << 8);

        nbytes -= 16 * sizeof(int16_t);
    }

    memcpy(state, out - 16, 16 * sizeof(int16_t));
#if PSP_LOG_ENABLED
    if (!sLoggedS8Decode) {
        sLoggedS8Decode = true;
        PspPlatform_LogValue("audio first S8 decode bytes", nbytes);
        PspPlatform_LogValue("audio first S8 input", *inputStart);
        PspPlatform_LogValue("audio first S8 peak", psp_audio_sample_peak(outputStart, outputSamples));
    }
#endif
}

void aAddMixerImpl(uint16_t count, uint16_t in_addr, uint16_t out_addr) {
    int16_t* in = BUF_S16(in_addr);
    int16_t* out = BUF_S16(out_addr);
    int nbytes = ROUND_UP_64(ROUND_DOWN_16(count));

    do {
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;
        *out = clamp16(*out + *in++);
        out++;

        nbytes -= 16 * sizeof(int16_t);
    } while (nbytes > 0);
}

void aDuplicateImpl(uint16_t count, uint16_t in_addr, uint16_t out_addr) {
    uint8_t* in = BUF_U8(in_addr);
    uint8_t* out = BUF_U8(out_addr);

    uint8_t tmp[128];
    memcpy(tmp, in, 128);
    while (count-- != 0) {
        memcpy(out, tmp, 128);
        out += 128;
    }
}

void aDMEMMove2Impl(uint8_t t, uint16_t in_addr, uint16_t out_addr, uint16_t count) {
    uint8_t* in = BUF_U8(in_addr);
    uint8_t* out = BUF_U8(out_addr);
    int nbytes = ROUND_UP_32(count);

    do {
        memmove(out, in, nbytes);
        in += nbytes;
        out += nbytes;
    } while (t-- > 0);
}

void aResampleZohImpl(uint16_t pitch, uint16_t start_fract) {
    int16_t* in = BUF_S16(rspa.in);
    int16_t* out = BUF_S16(rspa.out);
    int nbytes = ROUND_UP_8(rspa.nbytes);
    uint32_t pos = start_fract;
    uint32_t pitch_add = pitch << 2;

    do {
        *out++ = in[pos >> 17];
        pos += pitch_add;
        *out++ = in[pos >> 17];
        pos += pitch_add;
        *out++ = in[pos >> 17];
        pos += pitch_add;
        *out++ = in[pos >> 17];
        pos += pitch_add;

        nbytes -= 4 * sizeof(int16_t);
    } while (nbytes > 0);
}

void aInterlImpl(uint16_t in_addr, uint16_t out_addr, uint16_t n_samples) {
    int16_t* in = BUF_S16(in_addr);
    int16_t* out = BUF_S16(out_addr);
    int n = ROUND_UP_8(n_samples);

    do {
        *out++ = *in++;
        in++;
        *out++ = *in++;
        in++;
        *out++ = *in++;
        in++;
        *out++ = *in++;
        in++;
        *out++ = *in++;
        in++;
        *out++ = *in++;
        in++;
        *out++ = *in++;
        in++;
        *out++ = *in++;
        in++;

        n -= 8;
    } while (n > 0);
}

void aFilterImpl(uint8_t flags, uint16_t count_or_buf, int16_t* state_or_filter) {
    if (flags > A_INIT) {
        rspa.filter_count = ROUND_UP_16(count_or_buf);
        memcpy(rspa.filter, state_or_filter, sizeof(rspa.filter));
    } else {
        int16_t tmp[16], tmp2[8];
        int count = rspa.filter_count;
        int16_t* buf = BUF_S16(count_or_buf);

        if (flags == A_INIT) {
#ifndef __clang__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmemset-elt-size"
#endif
            memset(tmp, 0, 8 * sizeof(int16_t));
#ifndef __clang__
#pragma GCC diagnostic pop
#endif
            memset(tmp2, 0, 8 * sizeof(int16_t));
        } else {
            memcpy(tmp, state_or_filter, 8 * sizeof(int16_t));
            memcpy(tmp2, state_or_filter + 8, 8 * sizeof(int16_t));
        }

        for (int i = 0; i < 8; i++) {
            rspa.filter[i] = (tmp2[i] + rspa.filter[i]) / 2;
        }

        do {
            memcpy(tmp + 8, buf, 8 * sizeof(int16_t));
            for (int i = 0; i < 8; i++) {
                int64_t sample = 0x4000; // round term
                for (int j = 0; j < 8; j++) {
                    sample += tmp[i + j] * rspa.filter[7 - j];
                }
                buf[i] = clamp16((int32_t) (sample >> 15));
            }
            memcpy(tmp, tmp + 8, 8 * sizeof(int16_t));

            buf += 8;
            count -= 8 * sizeof(int16_t);
        } while (count > 0);

        memcpy(state_or_filter, tmp, 8 * sizeof(int16_t));
        memcpy(state_or_filter + 8, rspa.filter, 8 * sizeof(int16_t));
    }
}

void aHiLoGainImpl(uint8_t g, uint16_t count, uint16_t addr) {
    int16_t* samples = BUF_S16(addr);
    int nbytes = ROUND_UP_32(count);

    do {
        *samples = clamp16((*samples * g) >> 4);
        samples++;
        *samples = clamp16((*samples * g) >> 4);
        samples++;
        *samples = clamp16((*samples * g) >> 4);
        samples++;
        *samples = clamp16((*samples * g) >> 4);
        samples++;
        *samples = clamp16((*samples * g) >> 4);
        samples++;
        *samples = clamp16((*samples * g) >> 4);
        samples++;
        *samples = clamp16((*samples * g) >> 4);
        samples++;
        *samples = clamp16((*samples * g) >> 4);
        samples++;

        nbytes -= 8;
    } while (nbytes > 0);
}

void aUnkCmd3Impl(uint16_t a, uint16_t b, uint16_t c) {
    (void) a;
    (void) b;
    (void) c;
}

void aUnkCmd19Impl(uint8_t f, uint16_t count, uint16_t out_addr, uint16_t in_addr) {
    int nbytes = ROUND_UP_64(count);
    int16_t* in = BUF_S16(in_addr + f);
    int16_t* out = BUF_S16(out_addr);
    int16_t tbl[32];

    memcpy(tbl, in, 32 * sizeof(int16_t));
    do {
        for (int i = 0; i < 32; i++) {
            out[i] = clamp16(out[i] * tbl[i]);
        }
        out += 32;
        nbytes -= 32 * sizeof(int16_t);
    } while (nbytes > 0);
}

#if PSP_AUDIO_PROFILE
static u32 psp_audio_profile_command_work(u32 w0, u32 w1) {
    u32 opcode = w0 >> 24;

    switch (opcode) {
        case A_ADPCM:
        case A_S8DEC:
            return ROUND_UP_32(rspa.nbytes);
        case A_CLEARBUFF:
            return ROUND_UP_16(w1);
        case A_ADDMIXER:
            return ROUND_UP_64(ROUND_DOWN_16(((w0 >> 16) & 0xFF) << 4)) /
                   sizeof(int16_t);
        case A_RESAMPLE:
            return ROUND_UP_16(rspa.nbytes) / sizeof(int16_t);
        case A_RESAMPLE_ZOH:
            return ROUND_UP_8(rspa.nbytes) / sizeof(int16_t);
        case A_FILTER:
            return (((w0 >> 16) & 0xFF) > A_INIT) ? 0 :
                   rspa.filter_count / sizeof(int16_t);
        case A_DUPLICATE:
            return ((w0 >> 16) & 0xFF) * 128;
        case A_DMEMMOVE:
            return ROUND_UP_16(w1 & 0xFFFF);
        case A_LOADADPCM:
            return w0 & 0xFFFFFF;
        case A_MIXER:
            return ROUND_UP_32(ROUND_DOWN_16(((w0 >> 16) & 0xFF) << 4)) /
                   sizeof(int16_t);
        case A_INTERLEAVE:
            return rspa.nbytes / sizeof(int16_t);
        case A_INTERL:
            return ROUND_UP_8(w0 & 0xFFFF);
        case A_ENVMIXER: {
            u32 samples = ROUND_UP_16((w0 >> 8) & 0xFF);

            return samples < 192 ? samples : 192;
        }
        case A_LOADBUFF:
        case A_SAVEBUFF:
            return ROUND_DOWN_16(((w0 >> 16) & 0xFF) << 4);
        case A_HILOGAIN:
            return ROUND_UP_32(w0 & 0xFFFF) / sizeof(int16_t);
        case A_UNK19:
            return ROUND_UP_64(w0 & 0xFFFF) / sizeof(int16_t);
        default:
            return 0;
    }
}
#endif

#if PSP_AUDIO_PROFILE
static s32 psp_audio_mixer_execute_command_list(const Acmd* commands,
                                                s32 commandCount, s32 profile) {
#else
static s32 psp_audio_mixer_execute_command_list(const Acmd* commands,
                                                s32 commandCount, PspAudioEnvelope* env) {
#endif
    s32 i;
    s32 segmentStart;
    s32 segmentEnd;
#if defined(TARGET_PSP) && PSP_AUDIO_VME
    s32 captureSegment;
    u32 captureScalarStart;
#endif
#if !PSP_AUDIO_PROFILE
    (void) env;
#endif
#if PSP_AUDIO_PROFILE
    s32 result = 0;

    if (profile) {
        PspAudioProfile_MeBeginJob(commandCount);
    }
#endif

    for (segmentStart = 0; segmentStart < commandCount; segmentStart = segmentEnd) {
        segmentEnd = segmentStart;
        do {
            segmentEnd++;
        } while ((segmentEnd < commandCount) &&
                 ((commands[segmentEnd - 1].words.w0 >> 24) != A_SAVEBUFF));

#if defined(TARGET_PSP) && PSP_AUDIO_VME
        captureSegment = !sRspaIsolated ? PspAudioMe_BeginEnvCapture(
            commands + segmentStart, segmentEnd - segmentStart) : 0;
#endif
        for (i = segmentStart; i < segmentEnd; i++) {
            u32 w0 = commands[i].words.w0;
            u32 w1 = commands[i].words.w1;
            u32 opcode = w0 >> 24;

#if PSP_AUDIO_PROFILE
        if (profile) {
            PspAudioProfile_MeBeginCommand(
                w0, w1, psp_audio_profile_command_work(w0, w1));
        }
#endif

        switch (opcode) {
            case A_SPNOOP:
                break;
            case A_ADPCM:
#if defined(TARGET_PSP) && PSP_VME
                {
                    s16* output = BUF_S16(rspa.out);
                    u32 samples = ROUND_UP_32(rspa.nbytes) /
                                  sizeof(s16) + 16;
                    u32 start;

                    if (sRspaIsolated) {
                        aADPCMdecImpl((w0 >> 16) & 0xFF, (s16*) w1);
                        break;
                    }
                    start = PspAudioMe_BenchReadCount();
                    aADPCMdecImpl((w0 >> 16) & 0xFF, (s16*) w1);
                    PspAudioMe_BenchmarkAdpcmHandoff(
                        output, samples, (const s16*) w1,
                        PspAudioMe_BenchReadCount() - start);
                }
#else
                aADPCMdecImpl((w0 >> 16) & 0xFF, (s16*) w1);
#endif
                break;
            case A_CLEARBUFF:
                aClearBufferImpl(w0 & 0xFFFF, w1);
                break;
            case A_UNK3:
                aUnkCmd3Impl(w1 >> 16, w1 & 0xFFFF, w0 & 0xFFFF);
                break;
            case A_ADDMIXER:
                aAddMixerImpl(((w0 >> 16) & 0xFF) << 4, w1 >> 16, w1 & 0xFFFF);
                break;
            case A_RESAMPLE:
                aResampleImpl((w0 >> 16) & 0xFF, w0 & 0xFFFF, (s16*) w1);
                break;
            case A_RESAMPLE_ZOH:
                aResampleZohImpl(w0 & 0xFFFF, w1 & 0xFFFF);
                break;
            case A_FILTER:
                aFilterImpl((w0 >> 16) & 0xFF, w0 & 0xFFFF, (s16*) w1);
                break;
            case A_SETBUFF:
                aSetBufferImpl((w0 >> 16) & 0xFF, w0 & 0xFFFF, w1 >> 16, w1 & 0xFFFF);
                break;
            case A_DUPLICATE:
                aDuplicateImpl((w0 >> 16) & 0xFF, w0 & 0xFFFF, w1 >> 16);
                break;
            case A_DMEMMOVE:
                aDMEMMoveImpl(w0 & 0xFFFF, w1 >> 16, w1 & 0xFFFF);
                break;
            case A_LOADADPCM:
                aLoadADPCMImpl(w0 & 0xFFFFFF, (const s16*) w1);
                break;
            case A_MIXER:
                aMixImpl((w0 >> 16) & 0xFF, (s16) w0, w1 >> 16, w1 & 0xFFFF);
                break;
            case A_INTERLEAVE:
                aInterleaveImpl(w1 >> 16, w1 & 0xFFFF, 0, 0, 0, 0, 2);
                break;
            case A_SETLOOP:
                aSetLoopImpl((ADPCM_STATE*) w1);
                break;
            case A_INTERL:
                aInterlImpl(w1 >> 16, w1 & 0xFFFF, w0 & 0xFFFF);
                break;
            case A_ENVSETUP1:
                aEnvSetup1Impl((w0 >> 16) & 0xFF, w0 & 0xFFFF, w1 >> 16, w1 & 0xFFFF, 0, 0, 0, 0);
                break;
            case A_ENVMIXER:
#if defined(TARGET_PSP) && PSP_AUDIO && PSP_AUDIO_ME_ENABLED && !PSP_AUDIO_ME_MIST && !PSP_AUDIO_PROFILE && !PSP_AUDIO_VME
                if (env && PspAudioEnvelope_Mix(env, commands, i, segmentEnd, BUF_S16(0x450), BUF_S16(0x990),
                                                rspa.vol, rspa.rate, rspa.vol_wet, rspa.rate_wet)) break;
#endif
#if defined(TARGET_PSP) && PSP_AUDIO_VME
                if (captureSegment) {
                    PspAudioMe_CaptureEnvVoice(
                        BUF_S16(((w0 >> 16) & 0xff) << 4),
                        (((w0 >> 8) & 0xff) + 15) & ~15,
                        rspa.vol, rspa.rate, rspa.vol_wet, rspa.rate_wet,
                        BUF_S16(((w1 >> 24) & 0xff) << 4),
                        BUF_S16(((w1 >> 16) & 0xff) << 4),
                        BUF_S16(((w1 >> 8) & 0xff) << 4),
                        BUF_S16((w1 & 0xff) << 4));
                    captureScalarStart = PspAudioMe_BenchReadCount();
                }
#endif
#if defined(TARGET_PSP) && PSP_AUDIO_VME
                if (captureSegment != 2) {
#endif
                    aEnvMixerImpl(((w0 >> 16) & 0xFF) << 4, (w0 >> 8) & 0xFF, (w0 >> 4) & 1,
                                  (w0 >> 3) & 1, (w0 >> 2) & 1, (w0 >> 1) & 1, w0 & 1, w1, 2, 0);
#if defined(TARGET_PSP) && PSP_AUDIO_VME
                }
                if (captureSegment == 1) {
                    PspAudioMe_RecordEnvCaptureScalar(
                        PspAudioMe_BenchReadCount() - captureScalarStart);
                }
#endif
                break;
            case A_LOADBUFF:
                aLoadBufferImpl((const void*) w1, w0 & 0xFFFF, ((w0 >> 16) & 0xFF) << 4);
                break;
            case A_SAVEBUFF:
#if defined(TARGET_PSP) && PSP_AUDIO_VME
                if (captureSegment && (i == segmentEnd - 1)) {
                    PspAudioMe_EndEnvCapture();
                    captureSegment = 0;
                }
#endif
                aSaveBufferImpl(w0 & 0xFFFF, (s16*) w1, ((w0 >> 16) & 0xFF) << 4);
                break;
            case A_ENVSETUP2:
                aEnvSetup2Impl(w1 >> 16, w1 & 0xFFFF, 0, 0, 0, 0);
                break;
            case A_S8DEC:
                aS8DecImpl((w0 >> 16) & 0xFF, (s16*) w1);
                break;
            case A_HILOGAIN:
                aHiLoGainImpl((w0 >> 16) & 0xFF, w0 & 0xFFFF, w1 >> 16);
                break;
            case A_UNK19:
                aUnkCmd19Impl((w0 >> 16) & 0xFF, w0 & 0xFFFF, w1 >> 16, w1 & 0xFFFF);
                break;
            default:
#if PSP_AUDIO_PROFILE
                result = -1;
                break;
#else
                return -1;
#endif
        }
#if PSP_AUDIO_PROFILE
        if (profile) {
            PspAudioProfile_MeEndCommand(opcode);
        }
        if (result != 0) {
            break;
        }
#endif
        }
#if PSP_AUDIO_PROFILE
        if (result != 0) {
            break;
        }
#endif
    }
#if PSP_AUDIO_PROFILE
    if (profile) {
        PspAudioProfile_MeEndJob();
    }
    return result;
#else
    return 0;
#endif
}

s32 PspAudioMixer_ExecuteCommandList(const Acmd* commands, s32 commandCount) {
#if defined(TARGET_PSP) && PSP_AUDIO_VME
    // Keep diagnostic VME calls off Allegrex during Sync and fallback
    return PspAudioMixer_ExecuteCommandListState(&sRspaStorage, commands, commandCount);
#elif PSP_AUDIO_PROFILE
    return psp_audio_mixer_execute_command_list(commands, commandCount, false);
#else
    return psp_audio_mixer_execute_command_list(commands, commandCount, NULL);
#endif
}

s32 PspAudioMixer_ExecuteCommandListMe(const Acmd* commands, s32 commandCount, PspAudioEnvelope* env) {
#if PSP_AUDIO_PROFILE
    return psp_audio_mixer_execute_command_list(commands, commandCount, true);
#else
    return psp_audio_mixer_execute_command_list(commands, commandCount, env);
#endif
}

s32 PspAudioMixer_ExecuteCommandListState(
    void* state, const Acmd* commands, s32 commandCount) {
    PspAudioMixerState* previous = sRspa;
    s32 previousIsolated = sRspaIsolated;
    s32 result;

    if (state == NULL) {
        return -1;
    }
    sRspa = state;
    sRspaIsolated = 1;
#if PSP_AUDIO_PROFILE
    result = psp_audio_mixer_execute_command_list(
        commands, commandCount, false);
#else
    result = psp_audio_mixer_execute_command_list(commands, commandCount, NULL);
#endif
    sRspa = previous;
    sRspaIsolated = previousIsolated;
    return result;
}
