#include "native_convert.h"

#ifndef TR_NATIVE_CONVERT_ENTRY
#define TR_NATIVE_CONVERT_ENTRY tr_native_i420
#endif

#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#if defined(__SSE2__) && !defined(TR_NATIVE_CONVERT_VEX)
#include <emmintrin.h>
#endif

#if defined(TR_NATIVE_CONVERT_VEX)
void tr_native_vex_row(const uint8_t *a, const uint8_t *b, uint8_t *ya, uint8_t *yb,
                        uint8_t *u, uint8_t *v, unsigned width);

static void clear_upper_state(void)
{
    /* Baseline-compiled wrapper; avoid the legacy compiler's AVX encoder. */
    __asm__ volatile(".byte 0xc5, 0xf8, 0x77" ::: "memory");
}
#endif

/* 14-bit BT.709 limited-range matrix; chroma is a centered 2x2 box average. */
static int signed_shift16(int value)
{
    return value >= 0 ? value / 65536 : -((-value + 65535) / 65536);
}

static void scalar_block(const uint8_t *a, const uint8_t *b,
                          uint8_t *ya, uint8_t *yb, uint8_t *u, uint8_t *v)
{
    unsigned x, row;
    int blue = 0, green = 0, red = 0;
    for (row = 0; row < 2; ++row)
        for (x = 0; x < 2; ++x) {
            const uint8_t *pixel = (row ? b : a) + x * 4;
            (row ? yb : ya)[x] = (uint8_t)(16 +
                ((1016 * pixel[0] + 10064 * pixel[1] + 2991 * pixel[2] + 8192) >> 14));
            blue += pixel[0];
            green += pixel[1];
            red += pixel[2];
        }
    *u = (uint8_t)(128 + signed_shift16(7196 * blue - 5547 * green - 1649 * red + 32768));
    *v = (uint8_t)(128 + signed_shift16(-660 * blue - 6536 * green + 7196 * red + 32768));
}

#if defined(__SSE2__) && !defined(TR_NATIVE_CONVERT_VEX)
static __m128i adjacent_pairs(__m128i a, __m128i b)
{
    a = _mm_add_epi32(a, _mm_shuffle_epi32(a, _MM_SHUFFLE(2, 3, 0, 1)));
    b = _mm_add_epi32(b, _mm_shuffle_epi32(b, _MM_SHUFFLE(2, 3, 0, 1)));
    a = _mm_shuffle_epi32(a, _MM_SHUFFLE(2, 0, 2, 0));
    b = _mm_shuffle_epi32(b, _MM_SHUFFLE(2, 0, 2, 0));
    return _mm_unpacklo_epi64(a, b);
}

static __m128i weighted4(__m128i pixels, __m128i weights)
{
    __m128i zero = _mm_setzero_si128();
    return adjacent_pairs(
        _mm_madd_epi16(_mm_unpacklo_epi8(pixels, zero), weights),
        _mm_madd_epi16(_mm_unpackhi_epi8(pixels, zero), weights));
}

static void luma8(__m128i a, __m128i b, __m128i weights, uint8_t *output)
{
    __m128i rounding = _mm_set1_epi32(8192), offset = _mm_set1_epi32(16);
    a = _mm_add_epi32(offset, _mm_srli_epi32(_mm_add_epi32(weighted4(a, weights), rounding), 14));
    b = _mm_add_epi32(offset, _mm_srli_epi32(_mm_add_epi32(weighted4(b, weights), rounding), 14));
    _mm_storel_epi64((__m128i *)output,
        _mm_packus_epi16(_mm_packs_epi32(a, b), _mm_setzero_si128()));
}

static __m128i chroma4(__m128i a, __m128i b, __m128i c, __m128i d, __m128i weights)
{
    __m128i first = adjacent_pairs(weighted4(a, weights), weighted4(b, weights));
    __m128i second = adjacent_pairs(weighted4(c, weights), weighted4(d, weights));
    return _mm_add_epi32(_mm_set1_epi32(128),
        _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(first, second),
                                     _mm_set1_epi32(32768)), 16));
}

static void simd8(const uint8_t *a, const uint8_t *b,
                   uint8_t *ya, uint8_t *yb, uint8_t *u, uint8_t *v)
{
    __m128i a0 = _mm_loadu_si128((const __m128i *)a);
    __m128i a1 = _mm_loadu_si128((const __m128i *)(a + 16));
    __m128i b0 = _mm_loadu_si128((const __m128i *)b);
    __m128i b1 = _mm_loadu_si128((const __m128i *)(b + 16));
    __m128i yw = _mm_set_epi16(0, 2991, 10064, 1016, 0, 2991, 10064, 1016);
    __m128i uw = _mm_set_epi16(0, -1649, -5547, 7196, 0, -1649, -5547, 7196);
    __m128i vw = _mm_set_epi16(0, 7196, -6536, -660, 0, 7196, -6536, -660);
    __m128i packed;
    uint32_t us, vs;
    luma8(a0, a1, yw, ya);
    luma8(b0, b1, yw, yb);
    packed = _mm_packus_epi16(_mm_packs_epi32(
        chroma4(a0, a1, b0, b1, uw), chroma4(a0, a1, b0, b1, vw)),
        _mm_setzero_si128());
    us = (uint32_t)_mm_cvtsi128_si32(packed);
    vs = (uint32_t)_mm_cvtsi128_si32(_mm_srli_si128(packed, 4));
    memcpy(u, &us, sizeof(us));
    memcpy(v, &vs, sizeof(vs));
}
#endif

int TR_NATIVE_CONVERT_ENTRY(const uint8_t *bgra, int input_stride, unsigned width,
                    unsigned height, uint8_t *planes[3], const int strides[3],
                    unsigned use_sse2)
{
    unsigned y, x;
    int64_t magnitude = input_stride;
#if defined(TR_NATIVE_CONVERT_VEX)
    /* Clear upper state inherited from a caller before any legacy-library call. */
    clear_upper_state();
#endif
    if (magnitude < 0) magnitude = -magnitude;
    if (!bgra || !planes || !strides || !width || !height || (width & 1) ||
        (height & 1) || width > INT_MAX / 4 || magnitude < (int64_t)width * 4 ||
        !planes[0] || !planes[1] || !planes[2] ||
        strides[0] < (int)width || strides[1] < (int)width / 2 ||
        strides[2] < (int)width / 2) {
        fprintf(stderr, "Invalid native BGRA/I420 geometry or strides\n");
#if defined(TR_NATIVE_CONVERT_VEX)
        clear_upper_state();
#endif
        return -1;
    }
#if !defined(__SSE2__)
    (void)use_sse2;
#endif
    for (y = 0; y < height; y += 2) {
        const uint8_t *a = bgra + (ptrdiff_t)y * input_stride;
        const uint8_t *b = a + input_stride;
        uint8_t *ya = planes[0] + (size_t)y * strides[0];
        uint8_t *yb = ya + strides[0];
        uint8_t *u = planes[1] + (size_t)(y / 2) * strides[1];
        uint8_t *v = planes[2] + (size_t)(y / 2) * strides[2];
        x = 0;
#if defined(TR_NATIVE_CONVERT_VEX)
        if (use_sse2 && width >= 8) {
            x = width & ~7U;
            tr_native_vex_row(a, b, ya, yb, u, v, x);
        }
#elif defined(__SSE2__)
        if (use_sse2)
            for (; x + 8 <= width; x += 8)
                simd8(a + x * 4, b + x * 4, ya + x, yb + x, u + x / 2, v + x / 2);
#endif
        for (; x < width; x += 2)
            scalar_block(a + x * 4, b + x * 4, ya + x, yb + x, u + x / 2, v + x / 2);
    }
#if defined(TR_NATIVE_CONVERT_VEX)
    clear_upper_state();
#endif
    return 0;
}
