#ifndef TINYREC_NATIVE_CONVERT_H
#define TINYREC_NATIVE_CONVERT_H

#include <stdint.h>

int tr_native_i420(const uint8_t *bgra, int input_stride, unsigned width,
                    unsigned height, uint8_t *planes[3], const int strides[3],
                    unsigned use_sse2);

#if defined(TR_HAVE_VEX_CONVERT)
/* Caller must verify CPU and OS AVX support before entering this kernel. */
int tr_native_i420_vex(const uint8_t *bgra, int input_stride, unsigned width,
                        unsigned height, uint8_t *planes[3], const int strides[3],
                        unsigned use_sse2);
#endif

#endif
