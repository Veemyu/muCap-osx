#ifndef MUCAP_PACING_H
#define MUCAP_PACING_H

#include <stdint.h>

int tr_pacing_offset_ns(uint64_t frame, unsigned numerator, unsigned denominator,
                         uint64_t *offset);
int tr_pacing_next_ns(uint64_t anchor, uint64_t minimum, unsigned numerator,
                       unsigned denominator, uint64_t *next);

#endif
