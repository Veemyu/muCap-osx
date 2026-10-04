#ifndef TINYREC_DISPLAY_CLOCK_H
#define TINYREC_DISPLAY_CLOCK_H

#include <CoreVideo/CoreVideo.h>
#include <stdint.h>

typedef struct {
    CVDisplayLinkRef link;
    volatile int64_t output_ticks __attribute__((aligned(8)));
    unsigned rate_num, rate_den;
} tr_display_clock;

int tr_display_clock_open(tr_display_clock *clock, CGDirectDisplayID display);
int tr_display_clock_rate(CGDirectDisplayID display, unsigned *numerator,
                          unsigned *denominator);
int tr_display_clock_anchor(tr_display_clock *clock,
                             unsigned phase_us, uint64_t *anchor);
int tr_display_clock_next(tr_display_clock *clock, uint64_t minimum,
                           unsigned phase_us, uint64_t *deadline);
void tr_display_clock_close(tr_display_clock *clock);

#endif
