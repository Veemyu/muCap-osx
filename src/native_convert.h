#ifndef TINYREC_NATIVE_CONVERT_H
#define TINYREC_NATIVE_CONVERT_H

#include <stdint.h>

int tr_native_i420(const uint8_t *bgra, int input_stride, unsigned width,
                    unsigned height, uint8_t *planes[3], const int strides[3],
                    unsigned use_sse2);

#endif
