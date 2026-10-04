#include "pacing.h"

#include <limits.h>
#include <stdio.h>

int tr_pacing_offset_ns(uint64_t frame, unsigned numerator, unsigned denominator,
                         uint64_t *offset)
{
    uint64_t whole, remainder, seconds, fraction;
    if (!numerator || !denominator || !offset) {
        fprintf(stderr, "Invalid rational pacing rate/output\n");
        return -1;
    }
    whole = frame / numerator;
    remainder = (frame % numerator) * (uint64_t)denominator;
    if (whole > UINT64_MAX / denominator) goto overflow;
    seconds = whole * denominator;
    if (seconds > UINT64_MAX - remainder / numerator) goto overflow;
    seconds += remainder / numerator;
    fraction = (remainder % numerator) * UINT64_C(1000000000) / numerator;
    if (seconds > (UINT64_MAX - fraction) / UINT64_C(1000000000)) goto overflow;
    *offset = seconds * UINT64_C(1000000000) + fraction;
    return 0;
overflow:
    fprintf(stderr, "Rational pacing offset overflow\n");
    return -1;
}

int tr_pacing_next_ns(uint64_t anchor, uint64_t minimum, unsigned numerator,
                       unsigned denominator, uint64_t *next)
{
    uint64_t gap, steps, offset, period_numerator;
    if (!numerator || !denominator || !next ||
        numerator > (uint64_t)denominator * UINT64_C(1000000000)) {
        fprintf(stderr, "Invalid rational pacing grid\n");
        return -1;
    }
    if (anchor >= minimum) {
        *next = anchor;
        return 0;
    }
    gap = minimum - anchor;
    if (gap > UINT64_MAX / numerator) {
        fprintf(stderr, "Pacing anchor too old to advance safely\n");
        return -1;
    }
    period_numerator = (uint64_t)denominator * UINT64_C(1000000000);
    steps = gap * numerator / period_numerator;
    if (tr_pacing_offset_ns(steps, numerator, denominator, &offset)) return -1;
    if (offset < gap) {
        if (steps == UINT64_MAX ||
            tr_pacing_offset_ns(steps + 1, numerator, denominator, &offset)) return -1;
    }
    if (offset > UINT64_MAX - anchor) {
        fprintf(stderr, "Pacing deadline overflow\n");
        return -1;
    }
    *next = anchor + offset;
    return 0;
}
