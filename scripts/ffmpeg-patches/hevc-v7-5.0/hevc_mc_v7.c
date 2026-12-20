/*
 * HEVC motion compensation, 10 bits, for processors with AVX and without AVX2 (the PS4's Jaguar cores)
 *
 * FFmpeg's SSE4 functions work on columns of 8 pixels: a block 64 wide is walked through eight times, and every walk
 * touches all of its rows again. These work row by row over the whole width, with three-operand instructions. The
 * results are FFmpeg's, bit for bit (tests/ffmpeg-hevc/mc_check.c compares every width, height, position and case).
 *
 * This file is part of V7 Player's FFmpeg build; LGPL-2.1-or-later, as FFmpeg.
 */
#include "config.h"
#include "libavutil/attributes.h"
#include "libavutil/cpu.h"
#include "libavutil/mem_internal.h"
#include "libavcodec/hevcdsp.h"
#include "libavcodec/x86/hevcdsp.h"

#if ARCH_X86_64 && (defined(__clang__) || AV_GCC_VERSION_AT_LEAST(4, 9))
#include <immintrin.h>

#define V7 __attribute__((target("avx")))
#define V7I static av_always_inline V7
#define STRIDE MAX_PB_SIZE

V7I __m128i load(const void *p) { return _mm_loadu_si128((const __m128i *) p); }
V7I void store(void *p, __m128i v) { _mm_storeu_si128((__m128i *) p, v); }
V7I __m128i clip10(__m128i v) { return _mm_min_epi16(_mm_max_epi16(v, _mm_setzero_si128()), _mm_set1_epi16(1023)); }

enum { PUT, UNI, BI };

/* a 14-bit prediction to where it goes: the intermediate block, or the picture (alone, or averaged with src2) */
V7I void out(int kind, uint8_t *dst, const int16_t *src2, int x, __m128i v)
{
    if (kind == PUT)
        store((int16_t *) dst + x, v);
    else if (kind == UNI)
        store((uint16_t *) dst + x, clip10(_mm_srai_epi16(_mm_adds_epi16(v, _mm_set1_epi16(8)), 4)));
    else
        store((uint16_t *) dst + x, clip10(_mm_srai_epi16(_mm_adds_epi16(_mm_adds_epi16(v, load(src2 + x)), _mm_set1_epi16(16)), 5)));
}

V7I void pel(int kind, uint8_t *dst, ptrdiff_t dststride, const uint8_t *src, ptrdiff_t srcstride, const int16_t *src2,
             int height, int W)
{
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < W; x += 8) {
            const __m128i v = load(src + 2 * x);
            if (kind == UNI)
                store(dst + 2 * x, v);
            else
                out(kind, dst, src2, x, _mm_slli_epi16(v, 4));
        }
        src += srcstride;
        dst += dststride;
        src2 += STRIDE;
    }
}

/* taps coefficients over p[0], p[step], ...: pairs through pmaddwd, >> shift */
V7I __m128i filter(const uint8_t *p, ptrdiff_t step, const __m128i *c, int taps, int shift)
{
    __m128i lo = _mm_setzero_si128(), hi = lo;
    for (int t = 0; t < taps; t += 2) {
        const __m128i a = load(p + t * step), b = load(p + (t + 1) * step);
        const __m128i l = _mm_madd_epi16(_mm_unpacklo_epi16(a, b), c[t / 2]), h = _mm_madd_epi16(_mm_unpackhi_epi16(a, b), c[t / 2]);
        lo = t ? _mm_add_epi32(lo, l) : l;
        hi = t ? _mm_add_epi32(hi, h) : h;
    }
    return _mm_packs_epi32(_mm_srai_epi32(lo, shift), _mm_srai_epi32(hi, shift));
}

V7I void coefficients(__m128i *c, int taps, int fraction)
{
    const int8_t *f = taps == 8 ? ff_hevc_qpel_filters[fraction - 1] : ff_hevc_epel_filters[fraction - 1];
    for (int t = 0; t < taps; t += 2)
        c[t / 2] = _mm_set1_epi32((f[t] & 0xffff) | (int) ((unsigned) f[t + 1] << 16));
}

V7I void one(int kind, int vertical, uint8_t *dst, ptrdiff_t dststride, const uint8_t *src, ptrdiff_t srcstride,
             const int16_t *src2, int height, int fraction, int taps, int W)
{
    __m128i c[4];
    const ptrdiff_t step = vertical ? srcstride : 2;
    coefficients(c, taps, fraction);
    src -= (taps / 2 - 1) * step;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < W; x += 8)
            out(kind, dst, src2, x, filter(src + 2 * x, step, c, taps, 2));
        src += srcstride;
        dst += dststride;
        src2 += STRIDE;
    }
}

V7I void both(int kind, uint8_t *dst, ptrdiff_t dststride, const uint8_t *src, ptrdiff_t srcstride, const int16_t *src2,
              int height, int mx, int my, int taps, int W)
{
    DECLARE_ALIGNED(32, int16_t, tmp)[(MAX_PB_SIZE + 7) * MAX_PB_SIZE];
    int16_t *t = tmp;
    __m128i ch[4], cv[4];
    coefficients(ch, taps, mx);
    coefficients(cv, taps, my);
    src -= (taps / 2 - 1) * srcstride + (taps / 2 - 1) * 2;
    for (int y = 0; y < height + taps - 1; y++) {
        for (int x = 0; x < W; x += 8)
            _mm_store_si128((__m128i *) (t + x), filter(src + 2 * x, 2, ch, taps, 2));
        src += srcstride;
        t += STRIDE;
    }
    t = tmp;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < W; x += 8)
            out(kind, dst, src2, x, filter((const uint8_t *) (t + x), 2 * STRIDE, cv, taps, 6));
        t += STRIDE;
        dst += dststride;
        src2 += STRIDE;
    }
}

#define PUT_ARGS int16_t *dst, uint8_t *src, ptrdiff_t srcstride, int height, intptr_t mx, intptr_t my, int width
#define UNI_ARGS uint8_t *dst, ptrdiff_t dststride, uint8_t *src, ptrdiff_t srcstride, int height, intptr_t mx, intptr_t my, int width
#define BI_ARGS uint8_t *dst, ptrdiff_t dststride, uint8_t *src, ptrdiff_t srcstride, int16_t *src2, int height, intptr_t mx, intptr_t my, int width

#define PEL(W)                                                                                                         \
static V7 void put_pel##W(PUT_ARGS) { pel(PUT, (uint8_t *) dst, 2 * STRIDE, src, srcstride, NULL, height, W); }         \
static V7 void uni_pel##W(UNI_ARGS) { pel(UNI, dst, dststride, src, srcstride, NULL, height, W); }                      \
static V7 void bi_pel##W(BI_ARGS) { pel(BI, dst, dststride, src, srcstride, src2, height, W); }

#define FILTERS(name, taps, W)                                                                                         \
static V7 void put_##name##_h##W(PUT_ARGS) { one(PUT, 0, (uint8_t *) dst, 2 * STRIDE, src, srcstride, NULL, height, mx, taps, W); } \
static V7 void put_##name##_v##W(PUT_ARGS) { one(PUT, 1, (uint8_t *) dst, 2 * STRIDE, src, srcstride, NULL, height, my, taps, W); } \
static V7 void put_##name##_hv##W(PUT_ARGS) { both(PUT, (uint8_t *) dst, 2 * STRIDE, src, srcstride, NULL, height, mx, my, taps, W); } \
static V7 void uni_##name##_h##W(UNI_ARGS) { one(UNI, 0, dst, dststride, src, srcstride, NULL, height, mx, taps, W); }  \
static V7 void uni_##name##_v##W(UNI_ARGS) { one(UNI, 1, dst, dststride, src, srcstride, NULL, height, my, taps, W); }  \
static V7 void uni_##name##_hv##W(UNI_ARGS) { both(UNI, dst, dststride, src, srcstride, NULL, height, mx, my, taps, W); } \
static V7 void bi_##name##_h##W(BI_ARGS) { one(BI, 0, dst, dststride, src, srcstride, src2, height, mx, taps, W); }     \
static V7 void bi_##name##_v##W(BI_ARGS) { one(BI, 1, dst, dststride, src, srcstride, src2, height, my, taps, W); }     \
static V7 void bi_##name##_hv##W(BI_ARGS) { both(BI, dst, dststride, src, srcstride, src2, height, mx, my, taps, W); }

PEL(16) PEL(24) PEL(32) PEL(48) PEL(64)
FILTERS(qpel, 8, 16) FILTERS(qpel, 8, 24) FILTERS(qpel, 8, 32) FILTERS(qpel, 8, 48) FILTERS(qpel, 8, 64)
FILTERS(epel, 4, 16) FILTERS(epel, 4, 24) FILTERS(epel, 4, 32)

/* index: FFmpeg's width classes (hevcdsp: 2 4 6 8 12 16 24 32 48 64 -> 0 .. 9) */
#define SET_PEL(table, i, W)                                                                                           \
    c->put_hevc_##table[i][0][0] = put_pel##W; c->put_hevc_##table##_uni[i][0][0] = uni_pel##W;                        \
    c->put_hevc_##table##_bi[i][0][0] = bi_pel##W;
#define SET(table, name, i, W)                                                                                         \
    c->put_hevc_##table[i][0][1] = put_##name##_h##W; c->put_hevc_##table##_uni[i][0][1] = uni_##name##_h##W;          \
    c->put_hevc_##table##_bi[i][0][1] = bi_##name##_h##W;                                                              \
    c->put_hevc_##table[i][1][0] = put_##name##_v##W; c->put_hevc_##table##_uni[i][1][0] = uni_##name##_v##W;          \
    c->put_hevc_##table##_bi[i][1][0] = bi_##name##_v##W;                                                              \
    c->put_hevc_##table[i][1][1] = put_##name##_hv##W; c->put_hevc_##table##_uni[i][1][1] = uni_##name##_hv##W;        \
    c->put_hevc_##table##_bi[i][1][1] = bi_##name##_hv##W;

av_cold void ff_hevc_mc_v7_init(HEVCDSPContext *c, int bit_depth, int cpu_flags)
{
    if (bit_depth != 10 || !(cpu_flags & AV_CPU_FLAG_AVX) || (cpu_flags & AV_CPU_FLAG_AVX2))
        return;
    SET_PEL(qpel, 5, 16) SET_PEL(qpel, 6, 24) SET_PEL(qpel, 7, 32) SET_PEL(qpel, 8, 48) SET_PEL(qpel, 9, 64)
    SET_PEL(epel, 5, 16) SET_PEL(epel, 6, 24) SET_PEL(epel, 7, 32)
#ifndef V7_PEL_ONLY
    SET(qpel, qpel, 5, 16) SET(qpel, qpel, 6, 24) SET(qpel, qpel, 7, 32) SET(qpel, qpel, 8, 48) SET(qpel, qpel, 9, 64)
    SET(epel, epel, 5, 16) SET(epel, epel, 6, 24) SET(epel, epel, 7, 32)
#endif
}
#else
av_cold void ff_hevc_mc_v7_init(HEVCDSPContext *c, int bit_depth, int cpu_flags) {}
#endif
