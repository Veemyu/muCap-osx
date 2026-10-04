#include "native_convert.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#if defined(TR_TEST_VEX_CONVERT)
#include <libavutil/cpu.h>
void tr_native_vex_dirty_upper(void);
int tr_native_vex_upper_is_zero(void);
#endif

int main(void)
{
    int (*vector_convert)(const uint8_t *, int, unsigned, unsigned,
                           uint8_t **, const int *, unsigned) = tr_native_i420;
#if defined(TR_TEST_VEX_CONVERT)
    if (!(av_get_cpu_flags() & AV_CPU_FLAG_AVX)) {
        puts("VEX converter tests: SKIPPED (CPU/OS AVX unavailable)");
        return 0;
    }
    vector_convert = tr_native_i420_vex;
#endif
    uint8_t source[8192], scalar[3][2048], vector[3][2048];
    uint8_t top_down[8192], oriented[3][2048];
    unsigned widths[] = {2, 4, 6, 8, 10, 14, 16, 18, 30, 32, 34, 48};
    unsigned i, x, y, reverse, plane;
    for (i = 0; i < sizeof(source); ++i)
        source[i] = (uint8_t)(i * 73 + i / 17);
    for (i = 0; i < sizeof(widths) / sizeof(widths[0]); ++i)
        for (reverse = 0; reverse < 2; ++reverse) {
            unsigned width = widths[i], height = 12, step = width * 4 + 7;
            int strides[3] = {(int)width + 13, (int)width / 2 + 7, (int)width / 2 + 9};
            uint8_t *s[3], *v[3];
            const uint8_t *input = source + 1 + (reverse ? (height - 1) * step : 0);
            memset(scalar, 0xA5, sizeof(scalar));
            memset(vector, 0xA5, sizeof(vector));
            for (plane = 0; plane < 3; ++plane) {
                s[plane] = scalar[plane] + 1;
                v[plane] = vector[plane] + 1;
            }
            assert(!tr_native_i420(input, reverse ? -(int)step : (int)step,
                                   width, height, s, strides, 0));
#if defined(TR_TEST_VEX_CONVERT)
            tr_native_vex_dirty_upper();
#endif
            assert(!vector_convert(input, reverse ? -(int)step : (int)step,
                                   width, height, v, strides, 1));
#if defined(TR_TEST_VEX_CONVERT)
            assert(tr_native_vex_upper_is_zero());
#endif
            if (memcmp(scalar, vector, sizeof(scalar))) {
                fprintf(stderr, "SIMD reference mismatch width=%u reverse=%u\n", width, reverse);
                for (plane = 0; plane < 3; ++plane)
                    for (x = 0; x < sizeof(scalar[plane]); ++x)
                        if (scalar[plane][x] != vector[plane][x]) {
                            fprintf(stderr, "plane=%u offset=%u expected=%u actual=%u\n",
                                    plane, x, scalar[plane][x], vector[plane][x]);
                            goto mismatch_reported;
                        }
            }
mismatch_reported:
            assert(!memcmp(scalar, vector, sizeof(scalar)));
            if (reverse) {
                uint8_t *output[3];
                memset(top_down, 0xA5, sizeof(top_down));
                memset(oriented, 0xA5, sizeof(oriented));
                for (y = 0; y < height; ++y)
                    memcpy(top_down + 1 + y * step,
                           source + 1 + (height - 1 - y) * step, width * 4);
                for (plane = 0; plane < 3; ++plane)
                    output[plane] = oriented[plane] + 1;
                assert(!vector_convert(top_down + 1, step, width, height,
                                       output, strides, 1));
                assert(!memcmp(scalar, oriented, sizeof(scalar)));
            }
            for (plane = 0; plane < 3; ++plane)
                for (y = 0; y < height / (plane ? 2 : 1); ++y)
                    for (x = 0; x < width / (plane ? 2 : 1); ++x) {
                        unsigned value = v[plane][y * strides[plane] + x];
                        assert(value >= 16 && value <= (plane ? 240 : 235));
                    }
        }
    {
        uint8_t pixels[16] = {0}, out[3][4] = {{0}};
        uint8_t *planes[3] = {out[0], out[1], out[2]};
        int strides[3] = {2, 1, 1};
        assert(!vector_convert(pixels, 8, 2, 2, planes, strides, 1));
        assert(out[0][0] == 16 && out[1][0] == 128 && out[2][0] == 128);
        memset(pixels, 255, sizeof(pixels));
        assert(!vector_convert(pixels, 8, 2, 2, planes, strides, 1));
        assert(out[0][0] == 235 && out[1][0] == 128 && out[2][0] == 128);
        pixels[0] = pixels[4] = pixels[8] = pixels[12] = 0;
        pixels[1] = pixels[5] = pixels[9] = pixels[13] = 0;
        assert(!vector_convert(pixels, 8, 2, 2, planes, strides, 1));
        assert(out[0][0] == 63 && out[1][0] == 102 && out[2][0] == 240);
    }
    puts("native BT.709 converter: scalar/selected SIMD, tails, padding, negative stride: OK");
    return 0;
}
